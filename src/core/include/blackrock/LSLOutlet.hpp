#pragma once
/**
 * @file LSLOutlet.hpp
 * @brief LSL stream outlet for Blackrock Cerebus devices
 */

#include "Device.hpp"
#include <lsl_cpp.h>
#include <memory>
#include <string>
#include <vector>

namespace blackrock {

class LSLOutlet {
public:
    explicit LSLOutlet(const DeviceInfo& info);
    ~LSLOutlet();

    LSLOutlet(const LSLOutlet&) = delete;
    LSLOutlet& operator=(const LSLOutlet&) = delete;
    LSLOutlet(LSLOutlet&&) noexcept = default;
    LSLOutlet& operator=(LSLOutlet&&) noexcept = default;

    void pushChunk(const std::vector<float>& data, double timestamp);
    void pushChunk(const std::vector<int16_t>& data, double timestamp);

    std::string getStreamName() const;
    bool hasConsumers() const;

private:
    std::unique_ptr<lsl::stream_outlet> outlet_;
    DeviceInfo info_;
};

} // namespace blackrock
