cmake_minimum_required(VERSION 3.22)
project(TorqCore VERSION 0.1.0 LANGUAGES CXX)

# TorqCore: 100% from-scratch, zero-third-party clean-room C++20 runtime for Torqwave.
# Strictly isolated from JUCE: no JUCE headers, definitions, or targets may enter this directory.

# Host build tool for torqcore_add_binary_data() (replaces juceaide's binary data generator).
set(TORQCORE_EMBED_EXE "" CACHE FILEPATH "Prebuilt host torqcore_embed executable for cross-compiling (e.g. iOS)")
if(NOT TORQCORE_EMBED_EXE AND NOT TARGET torqcore_embed)
    add_executable(torqcore_embed tools/torqcore_embed.cpp)
    target_compile_features(torqcore_embed PRIVATE cxx_std_20)
    if(MSVC)
        target_compile_options(torqcore_embed PRIVATE /W4 /permissive-)
    else()
        target_compile_options(torqcore_embed PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/TorqCoreBinaryData.cmake")

set(TORQCORE_PLATFORM_SOURCES)
if(IOS)
    list(APPEND TORQCORE_PLATFORM_SOURCES
        src/core/HttpMac.mm
        src/core/IpcPosix.cpp
        src/video/VideoPlayerMac.mm
        src/audio/codecs/OsAudioFormatMac.mm
        src/audio/hal/AudioSessionHalIos.mm
        src/audio/hal/CoreMidiHal.mm
        src/plugins/AuHostIos.mm
        src/gui/UIKitPeer.mm
        src/framework/TorqFrameworkIos.mm
    )
elseif(APPLE)
    list(APPEND TORQCORE_PLATFORM_SOURCES
        src/core/HttpMac.mm
        src/core/IpcPosix.cpp
        src/video/VideoPlayerMac.mm
        src/audio/codecs/OsAudioFormatMac.mm
        src/audio/hal/CoreAudioHal.mm
        src/audio/hal/CoreMidiHal.mm
        src/plugins/AuHostMac.mm
        src/gui/CocoaPeer.mm
        src/framework/TorqFrameworkMac.mm
    )
elseif(WIN32)
    list(APPEND TORQCORE_PLATFORM_SOURCES
        src/core/HttpWin.cpp
        src/core/IpcWin.cpp
        src/audio/hal/WasapiHal.cpp
        src/gui/Win32Peer.cpp
    )
else()
    list(APPEND TORQCORE_PLATFORM_SOURCES
        src/core/HttpLinux.cpp
        src/core/IpcPosix.cpp
        src/audio/hal/AlsaHal.cpp
        src/gui/X11Peer.cpp
    )
endif()

add_library(TorqCore STATIC
    src/core/CoreTypes.cpp
    src/core/Events.cpp
    src/core/Socket.cpp
    src/data/WireFormat.cpp
    src/data/Xml.cpp
    src/data/Json.cpp
    src/data/Deflate.cpp
    src/data/ImageCodec.cpp
    src/data/JpegCodec.cpp
    src/audio/Fft.cpp
    src/audio/AudioFormats.cpp
    src/audio/AudioDeviceManager.cpp
    src/audio/AudioGraph.cpp
    src/audio/codecs/WavCodec.cpp
    src/audio/codecs/AiffCodec.cpp
    src/audio/codecs/FlacCodec.cpp
    src/audio/codecs/OggVorbisDecoder.cpp
    src/audio/Midi.cpp
    src/graphics/Rasterizer.cpp
    src/graphics/TrueType.cpp
    src/gui/Component.cpp
    src/gui/Widgets.cpp
    src/plugins/TurtleParser.cpp
    src/plugins/Lv2Host.cpp
    src/plugins/Vst3Host.cpp
    src/plugins/Vst2Host.cpp
    src/framework/TorqFramework.cpp
    ${TORQCORE_PLATFORM_SOURCES}
)

add_library(TorqCore::Core ALIAS TorqCore)

target_include_directories(TorqCore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(TorqCore PUBLIC cxx_std_20)
set_target_properties(TorqCore PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

if(IOS)
    target_link_libraries(TorqCore PRIVATE
        "-framework Accelerate"
        "-framework Foundation"
        "-framework AudioToolbox"
        "-framework CoreAudio"
        "-framework CoreAudioKit"
        "-framework CoreMIDI"
        "-framework CoreFoundation"
        "-framework AVFoundation"
        "-framework CoreMedia"
        "-framework CoreGraphics"
        "-framework CoreText"
        "-framework QuartzCore"
        "-framework Metal"
        "-framework UIKit"
        "-framework UniformTypeIdentifiers"
    )
    set_source_files_properties(
        src/core/HttpMac.mm
        src/video/VideoPlayerMac.mm
        src/audio/codecs/OsAudioFormatMac.mm
        src/audio/hal/AudioSessionHalIos.mm
        src/audio/hal/CoreMidiHal.mm
        src/plugins/AuHostIos.mm
        src/gui/UIKitPeer.mm
        src/framework/TorqFrameworkIos.mm
        PROPERTIES
            LANGUAGE CXX
            COMPILE_FLAGS "-x objective-c++ -fobjc-arc"
    )
elseif(APPLE)
    target_link_libraries(TorqCore PRIVATE
        "-framework Accelerate"
        "-framework Foundation"
        "-framework AudioToolbox"
        "-framework CoreAudio"
        "-framework CoreMIDI"
        "-framework CoreFoundation"
        "-framework AVFoundation"
        "-framework CoreMedia"
        "-framework QuartzCore"
        "-framework Cocoa"
        "-framework UniformTypeIdentifiers"
    )
    set_source_files_properties(
        src/core/HttpMac.mm
        src/video/VideoPlayerMac.mm
        src/audio/codecs/OsAudioFormatMac.mm
        src/audio/hal/CoreAudioHal.mm
        src/audio/hal/CoreMidiHal.mm
        src/plugins/AuHostMac.mm
        src/gui/CocoaPeer.mm
        src/framework/TorqFrameworkMac.mm
        PROPERTIES
            LANGUAGE CXX
            COMPILE_FLAGS "-x objective-c++ -fobjc-arc"
    )
elseif(WIN32)
    target_link_libraries(TorqCore PRIVATE winhttp winmm ws2_32 ole32 user32 gdi32 shell32 comdlg32)
else()
    target_link_libraries(TorqCore PRIVATE ${CMAKE_DL_LIBS} asound X11 pthread)
endif()

if(MSVC)
    target_compile_options(TorqCore PRIVATE /W4 /permissive-)
else()
    target_compile_options(TorqCore PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wno-sign-conversion)
endif()

if(IOS)
    set(_torqcore_tests_default OFF)
else()
    set(_torqcore_tests_default ON)
endif()
option(TORQCORE_BUILD_TESTS "Build standalone zero-JUCE TorqCore test suite" ${_torqcore_tests_default})

if(TORQCORE_BUILD_TESTS)
    torqcore_add_binary_data(TorqCoreTestAssets
        NAMESPACE TorqCoreAssets
        HEADER_NAME TorqCoreAssets.h
        SOURCES ARCHITECTURE.md
    )

    add_executable(TorqCoreTests
        tests/TorqCoreTests.cpp
    )
    target_link_libraries(TorqCoreTests PRIVATE TorqCore TorqCoreTestAssets)
    target_compile_features(TorqCoreTests PRIVATE cxx_std_20)
    target_compile_definitions(TorqCoreTests PRIVATE
        TORQCORE_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/.."
    )
    if(MSVC)
        target_compile_options(TorqCoreTests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(TorqCoreTests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()
