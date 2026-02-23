#include "blackrock/Config.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#else
#include <unistd.h>
#include <pwd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#else
#include <linux/limits.h>
#endif
#endif

namespace blackrock {

namespace {

std::string trim(const std::string& str) {
    auto start = std::find_if_not(str.begin(), str.end(),
        [](unsigned char c) { return std::isspace(c); });
    auto end = std::find_if_not(str.rbegin(), str.rend(),
        [](unsigned char c) { return std::isspace(c); }).base();
    return (start < end) ? std::string(start, end) : std::string();
}

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
        [](unsigned char c) { return std::tolower(c); });
    return s;
}

std::filesystem::path getExecutablePath() {
#ifdef _WIN32
    char buffer[MAX_PATH];
    GetModuleFileNameA(nullptr, buffer, MAX_PATH);
    return std::filesystem::path(buffer).parent_path();
#elif defined(__APPLE__)
    char buffer[PATH_MAX];
    uint32_t size = sizeof(buffer);
    if (_NSGetExecutablePath(buffer, &size) == 0) {
        return std::filesystem::path(buffer).parent_path();
    }
    return {};
#else
    char buffer[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (len != -1) {
        buffer[len] = '\0';
        return std::filesystem::path(buffer).parent_path();
    }
    return {};
#endif
}

std::filesystem::path getConfigDirectory() {
#ifdef _WIN32
    char buffer[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, buffer))) {
        return std::filesystem::path(buffer);
    }
    return {};
#elif defined(__APPLE__)
    const char* home = getenv("HOME");
    if (home) {
        return std::filesystem::path(home) / "Library" / "Preferences";
    }
    return {};
#else
    const char* xdg_config = getenv("XDG_CONFIG_HOME");
    if (xdg_config && *xdg_config) {
        return std::filesystem::path(xdg_config);
    }
    const char* home = getenv("HOME");
    if (home) {
        return std::filesystem::path(home) / ".config";
    }
    return {};
#endif
}

} // anonymous namespace

cbdev::DeviceType deviceTypeFromString(const std::string& str) {
    std::string s = toLower(str);
    if (s == "hub1") return cbdev::DeviceType::HUB1;
    if (s == "hub2") return cbdev::DeviceType::HUB2;
    if (s == "hub3") return cbdev::DeviceType::HUB3;
    if (s == "nsp") return cbdev::DeviceType::NSP;
    if (s == "legacy_nsp") return cbdev::DeviceType::LEGACY_NSP;
    if (s == "nplay") return cbdev::DeviceType::NPLAY;
    if (s == "custom") return cbdev::DeviceType::CUSTOM;
    return cbdev::DeviceType::HUB1;
}

std::string deviceTypeToString(cbdev::DeviceType type) {
    switch (type) {
    case cbdev::DeviceType::HUB1: return "hub1";
    case cbdev::DeviceType::HUB2: return "hub2";
    case cbdev::DeviceType::HUB3: return "hub3";
    case cbdev::DeviceType::NSP: return "nsp";
    case cbdev::DeviceType::LEGACY_NSP: return "legacy_nsp";
    case cbdev::DeviceType::NPLAY: return "nplay";
    case cbdev::DeviceType::CUSTOM: return "custom";
    default: return "hub1";
    }
}

std::string deviceTypeDisplayName(cbdev::DeviceType type) {
    switch (type) {
    case cbdev::DeviceType::HUB1: return "Hub1";
    case cbdev::DeviceType::HUB2: return "Hub2";
    case cbdev::DeviceType::HUB3: return "Hub3";
    case cbdev::DeviceType::NSP: return "NSP";
    case cbdev::DeviceType::LEGACY_NSP: return "LegacyNSP";
    case cbdev::DeviceType::NPLAY: return "nPlay";
    case cbdev::DeviceType::CUSTOM: return "Custom";
    default: return "Hub1";
    }
}

DeviceConfig appConfigToDeviceConfig(const AppConfig& app) {
    DeviceConfig dc;
    dc.device_type = deviceTypeFromString(app.device_type);
    dc.custom_address = app.custom_address;
    dc.custom_port = app.custom_port;
    dc.ccf_file = app.ccf_file;
    dc.sample_group = app.sample_group;
    dc.stream_name = app.stream_name.empty()
        ? "Blackrock-" + deviceTypeDisplayName(dc.device_type)
        : app.stream_name;
    dc.stream_type = app.stream_type;
    dc.scaled = app.scaled;
    dc.heartbeat = app.heartbeat;
    return dc;
}

std::optional<AppConfig> ConfigManager::load(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file.is_open()) return std::nullopt;

    AppConfig config;
    std::string line;
    std::string current_section;

    while (std::getline(file, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        if (line.front() == '[' && line.back() == ']') {
            current_section = line.substr(1, line.size() - 2);
            continue;
        }

        auto eq_pos = line.find('=');
        if (eq_pos != std::string::npos) {
            std::string key = trim(line.substr(0, eq_pos));
            std::string value = trim(line.substr(eq_pos + 1));

            if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
                value = value.substr(1, value.size() - 2);
            }

            if (key == "name" || key == "stream_name") {
                config.stream_name = value;
            } else if (key == "type" || key == "stream_type") {
                config.stream_type = value;
            } else if (key == "device_type") {
                config.device_type = value;
            } else if (key == "custom_address" || key == "address") {
                config.custom_address = value;
            } else if (key == "custom_port" || key == "port") {
                config.custom_port = static_cast<uint16_t>(std::stoi(value));
            } else if (key == "ccf_file" || key == "ccf") {
                config.ccf_file = value;
            } else if (key == "sample_group" || key == "group") {
                config.sample_group = std::stoi(value);
            } else if (key == "scaled") {
                std::string v = toLower(value);
                config.scaled = (v == "true" || v == "1" || v == "yes");
            } else if (key == "heartbeat") {
                std::string v = toLower(value);
                config.heartbeat = (v == "true" || v == "1" || v == "yes");
            }
        }
    }

    return config;
}

bool ConfigManager::save(const AppConfig& config, const std::filesystem::path& path) {
    std::ofstream file(path);
    if (!file.is_open()) return false;

    file << "# BlackrockOutlet Configuration\n";
    file << "[Stream]\n";
    file << "name=" << config.stream_name << "\n";
    file << "type=" << config.stream_type << "\n";
    file << "sample_group=" << config.sample_group << "\n";
    file << "scaled=" << (config.scaled ? "true" : "false") << "\n";
    file << "heartbeat=" << (config.heartbeat ? "true" : "false") << "\n";
    file << "\n";
    file << "[Device]\n";
    file << "device_type=" << config.device_type << "\n";
    file << "custom_address=" << config.custom_address << "\n";
    file << "custom_port=" << config.custom_port << "\n";
    file << "ccf_file=" << config.ccf_file << "\n";

    return file.good();
}

std::filesystem::path ConfigManager::findConfigFile(
    const std::string& filename,
    const std::optional<std::filesystem::path>& hint
) {
    if (hint && std::filesystem::exists(*hint)) {
        return *hint;
    }

    std::vector<std::filesystem::path> search_paths;
    search_paths.push_back(std::filesystem::current_path());

    auto exe_path = getExecutablePath();
    if (!exe_path.empty()) search_paths.push_back(exe_path);

    auto config_dir = getConfigDirectory();
    if (!config_dir.empty()) search_paths.push_back(config_dir);

    for (const auto& dir : search_paths) {
        auto full_path = dir / filename;
        if (std::filesystem::exists(full_path)) return full_path;
    }

    return {};
}

} // namespace blackrock
