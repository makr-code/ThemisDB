# Opt-in integration probe:
#   -DCMAKE_PROJECT_Themis_INCLUDE=<repo>/cmake/tests/HnswOwnerWiringProbe.cmake
# Build the generated hnsw_wiring_probe_* object rules with a single job. These
# consumers use the real project targets, not reconstructed target properties.
if(NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    return()
endif()

function(_themis_add_hnsw_owner_wiring_probes)
    set(_bridge "${CMAKE_SOURCE_DIR}/src/tensor/hnsw_tt_bridge.cpp")
    foreach(_owner IN ITEMS themis_core themis_storage themis_tensor)
        if(NOT TARGET ${_owner})
            continue()
        endif()

        get_target_property(_type ${_owner} TYPE)
        get_target_property(_source_dir ${_owner} SOURCE_DIR)
        get_target_property(_sources ${_owner} SOURCES)
        set(_owns_bridge FALSE)
        foreach(_source IN LISTS _sources)
            if(NOT _source MATCHES "\\$<")
                get_filename_component(_absolute "${_source}" ABSOLUTE
                                       BASE_DIR "${_source_dir}")
                if(_absolute STREQUAL _bridge)
                    set(_owns_bridge TRUE)
                endif()
            endif()
        endforeach()
        if((_owner STREQUAL "themis_storage" OR
            (_owner STREQUAL "themis_core" AND NOT THEMIS_BUILD_MODULAR) OR
            (_owner STREQUAL "themis_tensor" AND NOT THEMIS_TENSOR_DEDUP_OWNER_SOURCES))
           AND NOT _owns_bridge)
            message(FATAL_ERROR "${_owner} unexpectedly does not own hnsw_tt_bridge.cpp")
        endif()

        get_target_property(_links ${_owner} INTERFACE_LINK_LIBRARIES)
        if(NOT _type STREQUAL "INTERFACE_LIBRARY" OR NOT THEMIS_BUILD_MODULAR)
            if(THEMIS_ENABLE_HNSW)
                if(NOT "hnswlib::hnswlib" IN_LIST _links)
                    message(FATAL_ERROR "${_owner} does not expose hnswlib")
                endif()
            elseif("hnswlib::hnswlib" IN_LIST _links)
                message(FATAL_ERROR "${_owner} exposes hnswlib while HNSW is OFF")
            endif()
        endif()

        set(_source "${CMAKE_BINARY_DIR}/hnsw_wiring_probe_${_owner}.cpp")
        if(THEMIS_ENABLE_HNSW)
            set(_check "#ifndef THEMIS_HNSW_ENABLED\n#error HNSW definition not propagated\n#endif\n#include <hnswlib/hnswlib.h>\n")
        else()
            set(_check "#ifdef THEMIS_HNSW_ENABLED\n#error HNSW definition propagated while disabled\n#endif\n")
        endif()
        file(GENERATE OUTPUT "${_source}"
             CONTENT "${_check}int hnsw_wiring_probe_${_owner}() { return 0; }\n")
        add_library(hnsw_wiring_probe_${_owner} OBJECT "${_source}")
        target_link_libraries(hnsw_wiring_probe_${_owner} PRIVATE ${_owner})
    endforeach()
endfunction()

cmake_language(DEFER CALL _themis_add_hnsw_owner_wiring_probes)
