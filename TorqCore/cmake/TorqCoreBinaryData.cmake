# Clean-room zero-dependency replacement for juce_add_binary_data().
# Uses the compiled torqcore_embed host tool to emit C++ byte arrays fast (even for multi-MB zips).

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
    set(_existing_manifest "")
    if(EXISTS "${manifest_file}")
        file(READ "${manifest_file}" _existing_manifest)
    endif()
    if(NOT _existing_manifest STREQUAL "${manifest_lines}")
        file(WRITE "${manifest_file}" "${manifest_lines}")
    endif()

    if(TORQCORE_EMBED_EXE)
        set(_torqcore_embed_cmd "${TORQCORE_EMBED_EXE}")
        set(_torqcore_embed_dep "${TORQCORE_EMBED_EXE}")
    else()
        set(_torqcore_embed_cmd $<TARGET_FILE:torqcore_embed>)
        set(_torqcore_embed_dep torqcore_embed)
    endif()

    add_custom_command(
        OUTPUT "${out_header}" "${out_cpp}"
        COMMAND "${_torqcore_embed_cmd}"
            "${manifest_file}"
            "${out_header}"
            "${out_cpp}"
            "${ARG_NAMESPACE}"
            "${ARG_HEADER_NAME}"
        DEPENDS ${_torqcore_embed_dep} ${abs_sources} "${manifest_file}"
        COMMENT "Embedding binary assets for ${target_name}"
        VERBATIM
    )

    add_library(${target_name} STATIC "${out_cpp}" "${out_header}")
    target_include_directories(${target_name} PUBLIC "${out_dir}")
    target_compile_features(${target_name} PUBLIC cxx_std_20)
endfunction()
