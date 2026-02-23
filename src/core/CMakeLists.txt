# Core library - Qt-independent, shared between CLI and GUI
add_library(blackrock_core STATIC
    src/Device.cpp
    src/LSLOutlet.cpp
    src/Config.cpp
    src/StreamThread.cpp
)

target_include_directories(blackrock_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(blackrock_core
    PUBLIC
        LSL::lsl
        Threads::Threads
        cbdev
        ccfutils
    PRIVATE
        xxHash::xxhash
)

add_library(BlackrockOutlet::core ALIAS blackrock_core)
