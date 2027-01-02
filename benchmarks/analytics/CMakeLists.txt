if(NOT THEMIS_BUILD_BENCHMARKS)
    return()
endif()

message(STATUS "Configuring benchmark module: analytics")

themis_add_standard_benchmark(bench_diff_engine bench_diff_engine.cpp)
themis_add_standard_benchmark(bench_streaming_window bench_streaming_window.cpp)
# Streaming joins are not currently in themis_core's source inventory.
themis_add_standard_benchmark(bench_streaming_join bench_streaming_join.cpp
    "${THEMIS_ROOT_DIR}/src/analytics/streaming_join.cpp")
themis_register_benchmark_ctest(
    NAME bench_streaming_join
    TARGET bench_streaming_join
    MODULE "analytics"
    MIN_TIME "0.01s"
)
themis_add_standard_benchmark(bench_analytics_release_gates bench_analytics_release_gates.cpp)
themis_add_standard_benchmark(bench_analytics_distributed_coordinator bench_analytics_distributed_coordinator.cpp)
themis_add_standard_benchmark(bench_analytics_gap_closure bench_analytics_gap_closure.cpp)
themis_add_standard_benchmark(bench_analytics_dedicated_gates bench_analytics_dedicated_gates.cpp)
themis_add_standard_benchmark(bench_analytics_operability_paths bench_analytics_operability_paths.cpp)
