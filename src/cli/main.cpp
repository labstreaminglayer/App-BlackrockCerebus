/**
 * @file main.cpp
 * @brief CLI entry point for BlackrockOutlet
 */

#include <blackrock/Config.hpp>
#include <blackrock/Device.hpp>
#include <blackrock/StreamThread.hpp>

#include <atomic>
#include <csignal>
#include <iostream>
#include <string>

namespace {

std::atomic<bool> g_shutdown{false};

void signalHandler(int /*signum*/) {
    std::cout << "\nShutdown requested..." << std::endl;
    g_shutdown = true;
}

void printUsage(const char* program_name) {
    std::cout << "Usage: " << program_name << " [options]\n"
              << "\n"
              << "Options:\n"
              << "  -h, --help             Show this help message\n"
              << "  -c, --config FILE      Load configuration from FILE\n"
              << "  -n, --name NAME        Stream name (default: auto-generated from device type)\n"
              << "  -d, --device TYPE      Device type: hub1|hub2|hub3|nsp|legacy_nsp|nplay|custom\n"
              << "  -a, --address ADDR     Device address (for custom type)\n"
              << "  -p, --port PORT        Device port (for custom type)\n"
              << "  --ccf FILE             CCF configuration file to send to device\n"
              << "  -g, --group N          Sample group: 1-6, none, or 0=auto-detect\n"
              << "  --scaled               Stream scaled float32 instead of raw int16\n"
              << "  --heartbeat            Stream device heartbeat timestamps\n"
              << "\n"
              << "Sample groups:\n"
              << "  1 = 500 Hz    2 = 1 kHz    3 = 2 kHz\n"
              << "  4 = 10 kHz   5 = 30 kHz   6 = 30 kHz (raw)\n"
              << "  none = heartbeat only (no data stream)\n"
              << "\n"
              << "Example:\n"
              << "  " << program_name << " -d nplay -g 5\n"
              << std::endl;
}

void statusCallback(const std::string& message, bool is_error) {
    if (is_error) {
        std::cerr << "[ERROR] " << message << std::endl;
    } else {
        std::cout << "[INFO] " << message << std::endl;
    }
}

} // anonymous namespace

int main(int argc, char* argv[]) {
    blackrock::AppConfig config;
    std::string config_file;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return 0;
        } else if ((arg == "-c" || arg == "--config") && i + 1 < argc) {
            config_file = argv[++i];
        } else if ((arg == "-n" || arg == "--name") && i + 1 < argc) {
            config.stream_name = argv[++i];
        } else if ((arg == "-d" || arg == "--device") && i + 1 < argc) {
            config.device_type = argv[++i];
        } else if ((arg == "-a" || arg == "--address") && i + 1 < argc) {
            config.custom_address = argv[++i];
        } else if ((arg == "-p" || arg == "--port") && i + 1 < argc) {
            config.custom_port = static_cast<uint16_t>(std::stoi(argv[++i]));
        } else if (arg == "--ccf" && i + 1 < argc) {
            config.ccf_file = argv[++i];
        } else if ((arg == "-g" || arg == "--group") && i + 1 < argc) {
            std::string val = argv[++i];
            config.sample_group = (val == "none") ? -1 : std::stoi(val);
        } else if (arg == "--scaled") {
            config.scaled = true;
        } else if (arg == "--heartbeat") {
            config.heartbeat = true;
        } else {
            std::cerr << "Unknown option: " << arg << std::endl;
            printUsage(argv[0]);
            return 1;
        }
    }

    // Load config file if specified (CLI args override file values)
    if (!config_file.empty()) {
        auto loaded = blackrock::ConfigManager::load(config_file);
        if (loaded) {
            config = *loaded;

            // Re-apply CLI args over file config
            for (int i = 1; i < argc; ++i) {
                std::string arg = argv[i];
                if ((arg == "-c" || arg == "--config") && i + 1 < argc) { ++i; continue; }
                if ((arg == "-n" || arg == "--name") && i + 1 < argc) { config.stream_name = argv[++i]; }
                else if ((arg == "-d" || arg == "--device") && i + 1 < argc) { config.device_type = argv[++i]; }
                else if ((arg == "-a" || arg == "--address") && i + 1 < argc) { config.custom_address = argv[++i]; }
                else if ((arg == "-p" || arg == "--port") && i + 1 < argc) { config.custom_port = static_cast<uint16_t>(std::stoi(argv[++i])); }
                else if (arg == "--ccf" && i + 1 < argc) { config.ccf_file = argv[++i]; }
                else if ((arg == "-g" || arg == "--group") && i + 1 < argc) { std::string val = argv[++i]; config.sample_group = (val == "none") ? -1 : std::stoi(val); }
                else if (arg == "--scaled") { config.scaled = true; }
                else if (arg == "--heartbeat") { config.heartbeat = true; }
            }
            std::cout << "Loaded configuration from: " << config_file << std::endl;
        } else {
            std::cerr << "Failed to load config file: " << config_file << std::endl;
            return 1;
        }
    }

    std::signal(SIGINT, signalHandler);
    std::signal(SIGTERM, signalHandler);

    auto device_config = blackrock::appConfigToDeviceConfig(config);

    std::cout << "BlackrockOutlet CLI" << std::endl;
    std::cout << "Stream: " << device_config.stream_name << " (" << device_config.stream_type << ")" << std::endl;
    std::cout << "Device: " << config.device_type << std::endl;
    std::cout << "Sample group: ";
    if (config.sample_group < 0) {
        std::cout << "none (heartbeat only)";
    } else if (config.sample_group > 0) {
        std::cout << config.sample_group;
    } else {
        std::cout << "auto-detect";
    }
    std::cout << ", Format: " << (config.scaled ? "scaled (float32)" : "raw (int16)");
    if (config.heartbeat) std::cout << ", Heartbeat: enabled";
    std::cout << std::endl;
    std::cout << "Press Ctrl+C to stop..." << std::endl;
    auto device = std::make_unique<blackrock::CerebusDevice>(device_config);

    blackrock::StreamThread stream(std::move(device), statusCallback);

    if (!stream.start()) {
        std::cerr << "Failed to start streaming" << std::endl;
        return 1;
    }

    while (!g_shutdown && stream.isRunning()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    stream.stop();

    std::cout << "Shutdown complete." << std::endl;
    return 0;
}
