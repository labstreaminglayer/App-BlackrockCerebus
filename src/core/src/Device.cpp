#include "blackrock/Device.hpp"
#include "blackrock/Config.hpp"

#include <cbdev/device_factory.h>
#include <cbproto/cbproto.h>
#include <CCFUtils.h>
#include <ccfutils/ccf_config.h>
#include <lsl_cpp.h>
#include <xxhash.h>

#include <algorithm>
#include <cinttypes>
#include <cstring>

namespace blackrock {

namespace {

double groupToHz(uint32_t group) {
    switch (group) {
    case 1: return 500.0;
    case 2: return 1000.0;
    case 3: return 2000.0;
    case 4: return 10000.0;
    case 5: return 30000.0;
    case 6: return 30000.0;
    default: return 0.0;
    }
}

} // anonymous namespace

CerebusDevice::CerebusDevice(const DeviceConfig& config)
    : config_(config)
{
}

CerebusDevice::~CerebusDevice() {
    disconnect();
}

bool CerebusDevice::connect() {
    if (connected_) return true;
    last_error_.clear();

    // Build connection params
    cbdev::ConnectionParams params;
    if (config_.device_type == cbdev::DeviceType::CUSTOM) {
        params = cbdev::ConnectionParams::custom(
            config_.custom_address, "0.0.0.0",
            config_.custom_port, config_.custom_port);
    } else {
        params = cbdev::ConnectionParams::forDevice(config_.device_type);
    }

    // Create session
    auto result = cbdev::createDeviceSession(params, cbdev::ProtocolVersion::UNKNOWN);
    if (result.isError()) {
        last_error_ = "Failed to create device session: " + result.error();
        return false;
    }
    session_ = std::move(result.value());

    // Start receive thread
    auto thread_result = session_->startReceiveThread();
    if (thread_result.isError()) {
        last_error_ = "Failed to start receive thread: " + thread_result.error();
        session_.reset();
        return false;
    }

    // Handshake - bring device to RUNNING state
    auto handshake = session_->performHandshakeSync(std::chrono::milliseconds(5000));
    if (handshake.isError()) {
        last_error_ = "Handshake failed: " + handshake.error();
        session_->stopReceiveThread();
        session_.reset();
        return false;
    }

    // Apply configuration (CCF or use-existing)
    if (!applyConfiguration()) {
        session_->stopReceiveThread();
        session_.reset();
        return false;
    }

    // Query channel info from device
    if (!queryChannelInfo()) {
        session_->stopReceiveThread();
        session_.reset();
        return false;
    }

    // Register receive callback for group data packets
    callback_handle_ = session_->registerReceiveCallback(
        [this](const cbPKT_GENERIC& pkt) { onPacket(pkt); });

    connected_ = true;
    return true;
}

std::string CerebusDevice::lastError() const {
    return last_error_;
}

void CerebusDevice::disconnect() {
    if (!session_) return;

    connected_ = false;

    // Wake up any blocked getData() call
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        queue_cv_.notify_all();
    }

    if (callback_handle_) {
        session_->unregisterCallback(callback_handle_);
        callback_handle_ = 0;
    }

    session_->stopReceiveThread();
    session_.reset();

    std::lock_guard<std::mutex> lock(queue_mutex_);
    sample_queue_.clear();
    heartbeat_queue_.clear();
    active_channel_ids_.clear();
}

bool CerebusDevice::isConnected() const {
    return connected_;
}

DeviceInfo CerebusDevice::getInfo() const {
    return info_;
}

bool CerebusDevice::getData(std::vector<int16_t>& buffer, double& timestamp) {
    std::unique_lock<std::mutex> lock(queue_mutex_);
    queue_cv_.wait(lock, [this] {
        return !sample_queue_.empty() || !connected_;
    });

    if (!connected_ && sample_queue_.empty()) return false;

    auto& chunk = sample_queue_.front();
    buffer = std::move(chunk.samples);
    timestamp = chunk.timestamp;
    sample_queue_.pop_front();
    return true;
}

std::vector<Heartbeat> CerebusDevice::getHeartbeats() {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    std::vector<Heartbeat> out(heartbeat_queue_.begin(), heartbeat_queue_.end());
    heartbeat_queue_.clear();
    return out;
}

void CerebusDevice::onPacket(const cbPKT_GENERIC& pkt) {
    uint16_t chid = pkt.cbpkt_header.chid;

    // Heartbeat packets: chid has high bit set, type==0x00
    if (config_.heartbeat && (chid & 0x8000) && pkt.cbpkt_header.type == 0x00) {
        Heartbeat hb;
        hb.device_timestamp_ns = pkt.cbpkt_header.time;
        hb.lsl_timestamp = deviceTimeToLsl(pkt.cbpkt_header.time);
        std::lock_guard<std::mutex> lock(queue_mutex_);
        if (heartbeat_queue_.size() < MAX_HEARTBEAT_QUEUE_SIZE) {
            heartbeat_queue_.push_back(hb);
        }
        return;
    }

    // Filter for group data packets: chid==0, type matches our target group
    if (chid != 0) return;
    uint32_t group = pkt.cbpkt_header.type;
    if (group != target_group_) return;

    // Number of int16 samples = dlen * 2
    size_t num_samples = static_cast<size_t>(pkt.cbpkt_header.dlen) * 2;
    if (num_samples == 0) return;

    // Limit to active channel count
    size_t n = std::min(num_samples, static_cast<size_t>(info_.channel_count));

    TimestampedChunk chunk;
    chunk.samples.assign(pkt.data_u16, pkt.data_u16 + n);
    chunk.timestamp = deviceTimeToLsl(pkt.cbpkt_header.time);

    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        if (sample_queue_.size() < MAX_QUEUE_SIZE) {
            sample_queue_.push_back(std::move(chunk));
        }
        queue_cv_.notify_one();
    }
}

bool CerebusDevice::applyConfiguration() {
    // Optionally upload a CCF file to the device
    if (!config_.ccf_file.empty()) {
        cbCCF ccf_data;
        std::memset(&ccf_data, 0, sizeof(ccf_data));
        CCFUtils ccf_loader(false, &ccf_data);
        auto ccf_result = ccf_loader.ReadCCF(config_.ccf_file.c_str());
        if (ccf_result < 0) {
            last_error_ = "Failed to read CCF file: " + config_.ccf_file;
            return false;
        }

        auto packets = ccf::buildConfigPackets(ccf_data);
        auto send_result = session_->sendPackets(packets);
        if (send_result.isError()) {
            last_error_ = "Failed to send CCF config to device: " + send_result.error();
            return false;
        }

        // Re-request configuration after applying CCF
        auto req = session_->requestConfigurationSync(std::chrono::milliseconds(5000));
        if (req.isError()) {
            last_error_ = "Failed to request config after CCF upload: " + req.error();
            return false;
        }
        return true;
    }

    // No CCF: just request existing device configuration
    auto req = session_->requestConfigurationSync(std::chrono::milliseconds(5000));
    if (req.isError()) {
        last_error_ = "Failed to request device configuration: " + req.error();
        return false;
    }
    return true;
}

bool CerebusDevice::queryChannelInfo() {
    // Helper: check if a channel belongs to a given group.
    // Groups 1-5 use smpgroup; group 6 uses the cbAINP_RAWSTREAM flag.
    auto channelInGroup = [](const cbPKT_CHANINFO* ci, uint32_t group) -> bool {
        if (group == 6) {
            return (ci->ainpopts & cbAINP_RAWSTREAM) != 0;
        }
        return ci->smpgroup == group;
    };

    // Heartbeat-only mode: no data stream
    if (config_.sample_group < 0) {
        target_group_ = 0;
        active_channel_ids_.clear();
    } else {
        // Determine target group: user-specified or auto-detect first active
        if (config_.sample_group >= 1 && config_.sample_group <= 6) {
            target_group_ = static_cast<uint32_t>(config_.sample_group);
        } else {
            // Auto-detect: find the first active group by scanning channels
            target_group_ = 0;
            for (uint32_t ch = 1; ch <= cbMAXCHANS; ++ch) {
                const auto* ci = session_->getChanInfo(ch);
                if (!ci) continue;
                // Check groups 1-5 via smpgroup
                if (ci->smpgroup > 0 && ci->smpgroup <= 5) {
                    target_group_ = ci->smpgroup;
                    break;
                }
                // Check group 6 via raw stream flag
                if ((ci->ainpopts & cbAINP_RAWSTREAM) != 0) {
                    target_group_ = 6;
                    break;
                }
            }
            if (target_group_ == 0) {
                last_error_ = "No active sample group found on device";
                return false;
            }
        }

        // Collect channels belonging to our target group
        active_channel_ids_.clear();
        for (uint32_t ch = 1; ch <= cbMAXCHANS; ++ch) {
            const auto* ci = session_->getChanInfo(ch);
            if (!ci) continue;
            if (channelInGroup(ci, target_group_)) {
                active_channel_ids_.push_back(ch);
            }
        }

        if (active_channel_ids_.empty()) {
            last_error_ = "No channels found in sample group " + std::to_string(target_group_);
            return false;
        }
    }

    // Build DeviceInfo
    info_.name = config_.stream_name;
    info_.type = config_.stream_type;
    info_.channel_count = static_cast<int>(active_channel_ids_.size());
    info_.sample_rate = info_.channel_count > 0 ? groupToHz(target_group_) : 0.0;
    info_.scaled = config_.scaled;
    info_.heartbeat = config_.heartbeat;
    info_.channel_labels.clear();
    info_.channel_scaling.clear();

    for (uint32_t ch_id : active_channel_ids_) {
        const auto* ci = session_->getChanInfo(ch_id);
        if (ci) {
            info_.channel_labels.emplace_back(ci->label);

            ChannelScaling sc;
            sc.digmin = ci->physcalin.digmin;
            sc.digmax = ci->physcalin.digmax;
            sc.anamin = ci->physcalin.anamin;
            sc.anamax = ci->physcalin.anamax;
            sc.unit = ci->physcalin.anaunit;
            info_.channel_scaling.push_back(sc);
        } else {
            info_.channel_labels.push_back("Ch" + std::to_string(ch_id));
            info_.channel_scaling.emplace_back();
        }
    }

    // Build source_id as xxHash of stream-identity-critical fields
    {
        XXH64_state_t* state = XXH64_createState();
        XXH64_reset(state, 0);

        std::string dev_str = blackrock::deviceTypeToString(config_.device_type);
        XXH64_update(state, dev_str.data(), dev_str.size());

        XXH64_update(state, &target_group_, sizeof(target_group_));

        uint8_t scaled_flag = config_.scaled ? 1 : 0;
        XXH64_update(state, &scaled_flag, sizeof(scaled_flag));

        int ch_count = info_.channel_count;
        XXH64_update(state, &ch_count, sizeof(ch_count));

        for (const auto& label : info_.channel_labels) {
            XXH64_update(state, label.data(), label.size());
        }

        XXH64_hash_t hash = XXH64_digest(state);
        XXH64_freeState(state);

        char buf[17];
        std::snprintf(buf, sizeof(buf), "%016" PRIX64, static_cast<uint64_t>(hash));
        info_.source_id = buf;
    }

    return true;
}

double CerebusDevice::deviceTimeToLsl(uint64_t device_time_ns) const {
    auto local_tp = session_->toLocalTime(device_time_ns);
    if (local_tp) {
        auto ns = local_tp->time_since_epoch();
        return std::chrono::duration<double>(ns).count();
    }
    // Fallback to current LSL time
    return lsl::local_clock();
}

} // namespace blackrock
