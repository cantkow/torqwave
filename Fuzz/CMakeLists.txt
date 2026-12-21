# Opt-in fuzzing harness for TorqCore and Torqwave binary/text parsers.
# Enabled via -DTORQWAVE_BUILD_FUZZERS=ON (e.g. via Scripts/fuzz.sh).

set(TORQWAVE_FUZZ_ENGINE "auto" CACHE STRING "Fuzzing engine: auto, libfuzzer, or standalone")
set_property(CACHE TORQWAVE_FUZZ_ENGINE PROPERTY STRINGS auto libfuzzer standalone)

set(_fuzz_use_libfuzzer OFF)
if(TORQWAVE_FUZZ_ENGINE STREQUAL "libfuzzer")
    set(_fuzz_use_libfuzzer ON)
elseif(TORQWAVE_FUZZ_ENGINE STREQUAL "auto")
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
        set(_fuzz_use_libfuzzer ON)
    endif()
endif()

if(_fuzz_use_libfuzzer)
    message(STATUS "Torqwave Fuzzing: LLVM libFuzzer + ASan + UBSan")
    set(_fuzz_compile_flags -fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer -g)
    set(_fuzz_link_flags    -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer)
    set(_fuzz_driver_src)
else()
    message(STATUS "Torqwave Fuzzing: Coverage-guided standalone driver (trace-pc-guard) + ASan + UBSan")
    set(_fuzz_compile_flags -fsanitize=address,undefined -fsanitize-coverage=trace-pc-guard -fno-omit-frame-pointer -g)
    set(_fuzz_link_flags    -fsanitize=address,undefined -fno-omit-frame-pointer)
    set(_fuzz_driver_src "${CMAKE_CURRENT_SOURCE_DIR}/StandaloneFuzzMain.cpp")
    set_source_files_properties("${_fuzz_driver_src}" PROPERTIES
        COMPILE_OPTIONS "-fno-sanitize-coverage=trace-pc-guard")
endif()

# Instrument TorqCore and TorqwaveLib with ASan + UBSan + coverage edges
# so instrumentation covers all parser internals.
target_compile_options(TorqCore PRIVATE ${_fuzz_compile_flags})
target_compile_options(TorqwaveLib PRIVATE ${_fuzz_compile_flags})

function(torqwave_add_fuzzer target_name source_file)
    add_executable(${target_name} "${CMAKE_CURRENT_SOURCE_DIR}/${source_file}" ${_fuzz_driver_src})
    target_compile_features(${target_name} PRIVATE cxx_std_20)
    target_include_directories(${target_name} PRIVATE "${CMAKE_SOURCE_DIR}/Source")
    target_compile_options(${target_name} PRIVATE ${_fuzz_compile_flags})
    target_link_options(${target_name} PRIVATE ${_fuzz_link_flags})
    target_link_libraries(${target_name} PRIVATE ${ARGN})
    set_target_properties(${target_name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fuzz_bin")
endfunction()

# TorqCore clean-room binary/text parser fuzzers (fast link against TorqCore alone)
torqwave_add_fuzzer(fuzz_audio_codecs       FuzzAudioCodecs.cpp       TorqCore::Core)
torqwave_add_fuzzer(fuzz_data_formats       FuzzDataFormats.cpp       TorqCore::Core)
torqwave_add_fuzzer(fuzz_truetype           FuzzTrueType.cpp          TorqCore::Core)

# Torqwave instrument, kit, and session/marker parser fuzzers
torqwave_add_fuzzer(fuzz_ni_importers       FuzzNiImporters.cpp       TorqwaveLib)
torqwave_add_fuzzer(fuzz_sampler_importers  FuzzSamplerImporters.cpp  TorqwaveLib)
torqwave_add_fuzzer(fuzz_markers_csv        FuzzMarkersCsv.cpp        TorqwaveLib)
torqwave_add_fuzzer(fuzz_adm_bwf            FuzzAdmBwf.cpp            TorqwaveLib)
torqwave_add_fuzzer(fuzz_flp_import         FuzzFlpImport.cpp         TorqwaveLib)
torqwave_add_fuzzer(fuzz_dawproject         FuzzDawProject.cpp        TorqwaveLib)
torqwave_add_fuzzer(fuzz_session_patterns   FuzzSessionPatterns.cpp   TorqwaveLib)

# Minimal valid seed generator for all 6 fuzz targets (uses TorqCore + Torqwave encoders)
add_executable(torqwave_fuzz_seeds "${CMAKE_CURRENT_SOURCE_DIR}/SeedGenerator.cpp")
target_compile_features(torqwave_fuzz_seeds PRIVATE cxx_std_20)
target_include_directories(torqwave_fuzz_seeds PRIVATE "${CMAKE_SOURCE_DIR}/Source")
if(NOT _fuzz_use_libfuzzer)
    target_compile_definitions(torqwave_fuzz_seeds PRIVATE TORQWAVE_FUZZ_STANDALONE_COV=1)
endif()
target_compile_options(torqwave_fuzz_seeds PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
target_link_options(torqwave_fuzz_seeds PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_libraries(torqwave_fuzz_seeds PRIVATE TorqwaveLib)
set_target_properties(torqwave_fuzz_seeds PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fuzz_bin")

# Fast deterministic ASan + UBSan security invariant regression suite
add_executable(torqwave_security_invariants "${CMAKE_CURRENT_SOURCE_DIR}/SecurityInvariantTests.cpp")
target_compile_features(torqwave_security_invariants PRIVATE cxx_std_20)
target_include_directories(torqwave_security_invariants PRIVATE "${CMAKE_SOURCE_DIR}/Source")
target_compile_options(torqwave_security_invariants PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
target_link_options(torqwave_security_invariants PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_libraries(torqwave_security_invariants PRIVATE TorqwaveLib)
set_target_properties(torqwave_security_invariants PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fuzz_bin")
