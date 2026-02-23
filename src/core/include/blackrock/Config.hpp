#pragma once
/**
 * @file Config.hpp
 * @brief Configuration management for BlackrockOutlet
 */

#include "Device.hpp"
#include <filesystem>
#include <optional>
#include <string>

namespace blackrock {

std::string deviceTypeDisplayName(cbdev::DeviceType type);

struct AppConfig {
    std::string stream_name;
    std::string stream_type = "ECEPhys";
    std::string device_type = "hub1";
    std::string custom_address;
    uint16_t custom_port = 0;
    std::string ccf_file;
    int sample_group = 0; // 0=auto, 1-6=specific group, -1=none (heartbeat only)
    bool scaled = false;
    bool heartbeat = false;
};

cbdev::DeviceType deviceTypeFromString(const std::string& str);
std::string deviceTypeToString(cbdev::DeviceType type);

DeviceConfig appConfigToDeviceConfig(const AppConfig& app);

class ConfigManager {
public:
    static std::optional<AppConfig> load(const std::filesystem::path& path);
    static bool save(const AppConfig& config, const std::filesystem::path& path);
    static std::filesystem::path findConfigFile(
        const std::string& filename,
        const std::optional<std::filesystem::path>& hint = std::nullopt
    );
};

} // namespace blackrock
