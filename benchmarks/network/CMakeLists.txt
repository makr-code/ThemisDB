# benchmarks/network/CMakeLists.txt
# Explicit registration keeps the static benchmark audit and CMake source
# inventory on the same authoritative path.

if(NOT THEMIS_BUILD_BENCHMARKS)
    return()
endif()

if(NOT TARGET benchmark::benchmark)
    message(STATUS "[benchmarks/network] Google Benchmark not found — skipping")
    return()
endif()

message(STATUS "[benchmarks/network] Configuring network benchmark targets")

set(NET_BENCH_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/bench_network_protocol_path.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/bench_network_release_gates.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/bench_network_routing_gates.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/bench_resp3_gates.cpp"
)

if(THEMIS_ENABLE_RESP3)
    themis_add_standard_benchmark(
        bench_network_bench_resp3_gates
        bench_resp3_gates.cpp
    )
    target_compile_definitions(bench_network_bench_resp3_gates PRIVATE
        THEMIS_ENABLE_RESP3=1
        THEMIS_BENCHMARK_BUILD=1
    )
    if(TARGET themis_network)
        target_link_libraries(bench_network_bench_resp3_gates PRIVATE themis_network)
    endif()
    themis_register_benchmark_ctest(
        NAME    bench_network_bench_resp3_gates
        TARGET  bench_network_bench_resp3_gates
        MODULE  network
        TIMEOUT 120
    )
endif()

foreach(_src IN LISTS NET_BENCH_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "bench_network_${_stem}")

    if(_stem STREQUAL "bench_resp3_gates" AND NOT THEMIS_ENABLE_RESP3)
        message(STATUS "[benchmarks/network] Skipping RESP3 benchmark: capability disabled")
        continue()
    endif()

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")

    target_include_directories(${_target} PRIVATE
        "${CMAKE_SOURCE_DIR}/include"
        "${CMAKE_SOURCE_DIR}/src"
    )

    target_link_libraries(${_target} PRIVATE
        themis_core
        benchmark::benchmark
        benchmark::benchmark_main
        spdlog::spdlog
        Threads::Threads
    )

    if(_stem STREQUAL "bench_resp3_gates")
        target_compile_definitions(${_target} PRIVATE THEMIS_ENABLE_RESP3=1)
        target_compile_features(${_target} PRIVATE cxx_std_20)
        if(TARGET themis_network)
            target_link_libraries(${_target} PRIVATE themis_network)
        endif()
    endif()

    target_compile_definitions(${_target} PRIVATE THEMIS_BENCHMARK_BUILD=1)
    target_compile_features(${_target} PRIVATE cxx_std_17)

    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        themis_apply_benchmark_release_flags(${_target})
    endif()

    install(TARGETS ${_target}
        RUNTIME DESTINATION bin/benchmarks
        COMPONENT benchmarks
    )

    themis_register_benchmark_ctest(
        NAME    "${_target}"
        TARGET  "${_target}"
        MODULE  "network"
        TIMEOUT 120
    )

    message(STATUS "[benchmarks/network] Registered ${_target}")
endforeach()
