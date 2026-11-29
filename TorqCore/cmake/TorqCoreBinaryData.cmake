# Clean-room zero-dependency replacement for juce_add_binary_data().
# Generates a C++ header + translation unit embedding arbitrary files as constexpr-sized byte arrays.

set(_TORQCORE_CMAKE_DIR "${CMAKE_CURRENT_LIST_DIR}")

function(torqcore_add_binary_data target_name)
    cmake_parse_arguments(ARG "" "NAMESPACE;HEADER_NAME" "SOURCES" ${ARGN})

    if(NOT ARG_NAMESPACE)
        set(ARG_NAMESPACE "BinaryData")
    endif()
    if(NOT ARG_HEADER_NAME)
        set(ARG_HEADER_NAME "BinaryData.h")
    endif()

    set(out_dir "${CMAKE_CURRENT_BINARY_DIR}/torqcore_binary_data/${target_name}")
    set(out_header "${out_dir}/${ARG_HEADER_NAME}")
    set(out_cpp "${out_dir}/${target_name}.cpp")
    set(manifest_file "${out_dir}/manifest.txt")

    set(abs_sources)
    set(manifest_lines "")
    foreach(src IN LISTS ARG_SOURCES)
        get_filename_component(abs_src "${src}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        list(APPEND abs_sources "${abs_src}")
        string(APPEND manifest_lines "${abs_src}\n")
    endforeach()

    file(MAKE_DIRECTORY "${out_dir}")
    file(WRITE "${manifest_file}" "${manifest_lines}")

    add_custom_command(
        OUTPUT "${out_header}" "${out_cpp}"
        COMMAND "${CMAKE_COMMAND}"
            "-DMANIFEST=${manifest_file}"
            "-DOUT_HEADER=${out_header}"
            "-DOUT_CPP=${out_cpp}"
            "-DNAMESPACE=${ARG_NAMESPACE}"
            "-DHEADER_NAME=${ARG_HEADER_NAME}"
            -P "${_TORQCORE_CMAKE_DIR}/TorqCoreEmbedFiles.cmake"
        DEPENDS ${abs_sources} "${manifest_file}" "${_TORQCORE_CMAKE_DIR}/TorqCoreEmbedFiles.cmake"
        COMMENT "Embedding binary assets for ${target_name}"
        VERBATIM
    )

    add_library(${target_name} STATIC "${out_cpp}" "${out_header}")
    target_include_directories(${target_name} PUBLIC "${out_dir}")
    target_compile_features(${target_name} PUBLIC cxx_std_20)
endfunction()
