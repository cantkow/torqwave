cmake_minimum_required(VERSION 3.22)
project(TorqCore VERSION 0.1.0 LANGUAGES CXX)

# TorqCore: 100% from-scratch, zero-third-party clean-room C++20 runtime for Torqwave.
# Strictly isolated from JUCE: no JUCE headers, definitions, or targets may enter this directory.

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/TorqCoreBinaryData.cmake")

add_library(TorqCore STATIC
    src/data/WireFormat.cpp
    src/data/Xml.cpp
    src/data/Json.cpp
    src/data/Deflate.cpp
    src/audio/Fft.cpp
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

if(MSVC)
    target_compile_options(TorqCore PRIVATE /W4 /permissive-)
else()
    target_compile_options(TorqCore PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wno-sign-conversion)
endif()

option(TORQCORE_BUILD_TESTS "Build standalone zero-JUCE TorqCore test suite" ON)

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
