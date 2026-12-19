# training module benchmarks — Wave D dedicated gates

if(NOT THEMIS_BUILD_BENCHMARKS)
    return()
endif()

message(STATUS "Configuring benchmark module: training")

# Keep the production-path LoRA data benchmark visible to the source audit.
if(THEMIS_ENABLE_LLM)
    themis_add_standard_benchmark(
        bench_lora_data_paths
        bench_lora_data_paths.cpp
    )
endif()

file(GLOB TRAINING_BENCH_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/bench_*.cpp"
)

foreach(_src IN LISTS TRAINING_BENCH_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)

    if(_stem STREQUAL "bench_lora_data_paths" AND NOT THEMIS_ENABLE_LLM)
        continue()
    endif()
    if(TARGET ${_stem})
        continue()
    endif()

    themis_add_standard_benchmark(${_stem} "${_src}")
endforeach()

if(TARGET bench_lora_data_paths)
    if(THEMIS_BUILD_MODULAR)
        target_sources(bench_lora_data_paths PRIVATE
            ${THEMIS_ROOT_DIR}/src/aql/aql_lora_finetuner.cpp
        )
    endif()
    if(TARGET themis_training)
        target_link_libraries(bench_lora_data_paths PRIVATE themis_training)
    endif()
    if(TARGET themis_llm)
        target_link_libraries(bench_lora_data_paths PRIVATE themis_llm)
    endif()
endif()
