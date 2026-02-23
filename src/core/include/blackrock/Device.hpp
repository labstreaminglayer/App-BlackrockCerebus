#pragma once
/**
 * @file Device.hpp
 * @brief Blackrock Cerebus/Neuroport device interface for LSL streaming
 */

#include <cbdev/connection.h>
#include <cbdev/device_session.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace blackrock {

struct Heartbeat {
    uint64_t device_timestamp_ns = 0;
    double lsl_timestamp = 0.0;
};

struct ChannelScaling {
    int16_t digmin = -32768;
    int16_t digmax = 32767;
    int32_t anamin = -8192;
    int32_t anamax = 8192;
    std::string unit = "uV";

    float toAnalog(int16_t raw) const {
        if (digmax == digmin) return 0.0f;
        return static_cast<float>(anamin) +
               (static_cast<float>(raw) - static_cast<float>(digmin)) *
                   (static_cast<float>(anamax) - static_cast<float>(anamin)) /
                   (static_cast<float>(digmax) - static_cast<float>(digmin));
    }
};

struct DeviceInfo {
    std::string name;
    std::string type = "ECEPhys";
    int channel_count = 0;
    double sample_rate = 0.0;
    std::string source_id;
    bool scaled = false;
    bool heartbeat = false;
    std::vector<std::string> channel_labels;
    std::vector<ChannelScaling> channel_scaling;
};

struct DeviceConfig {
    cbdev::DeviceType device_type = cbdev::DeviceType::HUB1;
    std::string custom_address;
    uint16_t custom_port = 0;

    std::string ccf_file;
    int sample_group = 0; // 0=auto (first active), 1-6=specific group

    std::string stream_name = "BlackrockOutlet";
    std::string stream_type = "ECEPhys";
    bool scaled = false;
    bool heartbeat = false;
};

class IDevice {
public:
    virtual ~IDevice() = default;
    virtual bool connect() = 0;
    virtual void disconnect() = 0;
    virtual bool isConnected() const = 0;
    virtual DeviceInfo getInfo() const = 0;
    virtual bool getData(std::vector<int16_t>& buffer, double& timestamp) = 0;
    virtual std::vector<Heartbeat> getHeartbeats() = 0;
    virtual std::string lastError() const = 0;
};

class CerebusDevice : public IDevice {
public:
    explicit CerebusDevice(const DeviceConfig& config);
    ~CerebusDevice() override;

    bool connect() override;
    void disconnect() override;
    bool isConnected() const override;
    DeviceInfo getInfo() const override;
    bool getData(std::vector<int16_t>& buffer, double& timestamp) override;
    std::vector<Heartbeat> getHeartbeats() override;
    std::string lastError() const override;

private:
    struct TimestampedChunk {
        std::vector<int16_t> samples;
        double timestamp;
    };

    void onPacket(const cbPKT_GENERIC& pkt);
    bool applyConfiguration();
    bool queryChannelInfo();
    double deviceTimeToLsl(uint64_t device_time_ns) const;

    DeviceConfig config_;
    DeviceInfo info_;
    std::string last_error_;
    std::unique_ptr<cbdev::IDeviceSession> session_;
    cbdev::CallbackHandle callback_handle_ = 0;
    std::atomic<bool> connected_{false};

    uint32_t target_group_ = 0;
    std::vector<uint32_t> active_channel_ids_;

    std::mutex queue_mutex_;
    std::condition_variable queue_cv_;
    std::deque<TimestampedChunk> sample_queue_;
    static constexpr size_t MAX_QUEUE_SIZE = 1000;

    std::deque<Heartbeat> heartbeat_queue_;
    static constexpr size_t MAX_HEARTBEAT_QUEUE_SIZE = 200;
};

} // namespace blackrock
