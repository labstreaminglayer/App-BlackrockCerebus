#include "blackrock/StreamThread.hpp"

#include <lsl_cpp.h>

#include <optional>

namespace blackrock {

StreamThread::StreamThread(
    std::unique_ptr<IDevice> device,
    StatusCallback callback
)
    : device_(std::move(device))
    , statusCallback_(std::move(callback))
{
}

StreamThread::~StreamThread() {
    stop();
}

bool StreamThread::start() {
    if (running_) return false;

    if (!device_) {
        if (statusCallback_) statusCallback_("No device configured", true);
        return false;
    }

    if (!device_->connect()) {
        if (statusCallback_) {
            std::string msg = "Failed to connect to device";
            auto err = device_->lastError();
            if (!err.empty()) msg += ": " + err;
            statusCallback_(msg, true);
        }
        return false;
    }

    shutdown_ = false;
    running_ = true;
    thread_ = std::make_unique<std::thread>(&StreamThread::threadFunction, this);

    if (statusCallback_) statusCallback_("Streaming started", false);
    return true;
}

void StreamThread::stop() {
    if (!running_) return;

    shutdown_ = true;

    if (thread_ && thread_->joinable()) {
        thread_->join();
    }
    thread_.reset();

    if (device_) device_->disconnect();

    running_ = false;

    if (statusCallback_) statusCallback_("Streaming stopped", false);
}

bool StreamThread::isRunning() const {
    return running_;
}

DeviceInfo StreamThread::getDeviceInfo() const {
    if (device_) return device_->getInfo();
    return {};
}

void StreamThread::threadFunction() {
    try {
        auto info = device_->getInfo();

        // Create data outlet only if there are channels to stream
        std::optional<LSLOutlet> data_outlet;
        if (info.channel_count > 0) {
            data_outlet.emplace(info);
            if (statusCallback_) {
                statusCallback_("LSL outlet created: " + info.name +
                    " (" + std::to_string(info.channel_count) + " ch @ " +
                    std::to_string(static_cast<int>(info.sample_rate)) + " Hz)", false);
            }
        }

        // Optional heartbeat outlet
        std::unique_ptr<lsl::stream_outlet> heartbeat_outlet;
        if (info.heartbeat) {
            lsl::stream_info hb_info(
                info.name + "_heartbeat", "Heartbeat",
                1, lsl::IRREGULAR_RATE, lsl::cf_int64,
                info.source_id + "_heartbeat");
            hb_info.desc().append_child_value("manufacturer", "Blackrock Neurotech");
            heartbeat_outlet = std::make_unique<lsl::stream_outlet>(hb_info);
            if (statusCallback_) {
                statusCallback_("Heartbeat outlet created: " + info.name + "_heartbeat", false);
            }
        }

        // Nothing to stream at all
        if (!data_outlet && !heartbeat_outlet) {
            if (statusCallback_) {
                statusCallback_("Nothing to stream: no data channels and heartbeat disabled", true);
            }
            running_ = false;
            return;
        }

        if (data_outlet) {
            // Data + optional heartbeat loop (existing behavior)
            uint64_t sample_count = 0;
            auto last_report_time = std::chrono::steady_clock::now();

            std::vector<int16_t> raw_buffer;
            std::vector<float> scaled_buffer;
            double timestamp = 0.0;

            while (!shutdown_) {
                if (!device_->getData(raw_buffer, timestamp)) {
                    if (!shutdown_ && statusCallback_) {
                        statusCallback_("Device acquisition error", true);
                    }
                    break;
                }

                if (info.scaled) {
                    scaled_buffer.resize(raw_buffer.size());
                    for (size_t i = 0; i < raw_buffer.size(); ++i) {
                        size_t ch_idx = i % info.channel_count;
                        if (ch_idx < info.channel_scaling.size()) {
                            scaled_buffer[i] = info.channel_scaling[ch_idx].toAnalog(raw_buffer[i]);
                        } else {
                            scaled_buffer[i] = static_cast<float>(raw_buffer[i]);
                        }
                    }
                    data_outlet->pushChunk(scaled_buffer, timestamp);
                } else {
                    data_outlet->pushChunk(raw_buffer, timestamp);
                }

                // Drain heartbeats
                if (heartbeat_outlet) {
                    auto heartbeats = device_->getHeartbeats();
                    for (const auto& hb : heartbeats) {
                        int64_t sample = static_cast<int64_t>(hb.device_timestamp_ns);
                        heartbeat_outlet->push_sample(&sample, hb.lsl_timestamp);
                    }
                }

                // Rate monitoring
                ++sample_count;
                auto now = std::chrono::steady_clock::now();
                double elapsed = std::chrono::duration<double>(now - last_report_time).count();
                if (elapsed >= 1.0) {
                    double rate = static_cast<double>(sample_count) / elapsed;
                    if (statusCallback_) {
                        statusCallback_("Effective rate: " +
                            std::to_string(static_cast<int>(rate + 0.5)) + " smp/s", false);
                    }
                    sample_count = 0;
                    last_report_time = now;
                }
            }
        } else {
            // Heartbeat-only loop
            while (!shutdown_) {
                auto heartbeats = device_->getHeartbeats();
                for (const auto& hb : heartbeats) {
                    int64_t sample = static_cast<int64_t>(hb.device_timestamp_ns);
                    heartbeat_outlet->push_sample(&sample, hb.lsl_timestamp);
                }
                if (heartbeats.empty()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
            }
        }

    } catch (const std::exception& e) {
        if (statusCallback_) {
            statusCallback_(std::string("Streaming error: ") + e.what(), true);
        }
    }

    running_ = false;
}

} // namespace blackrock
