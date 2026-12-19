if(NOT THEMIS_BUILD_BENCHMARKS)
    return()
endif()

message(STATUS "Configuring benchmark module: agent_skills")

add_executable(bench_agent_skills_registry
    bench_agent_skills_registry.cpp
)
target_link_libraries(bench_agent_skills_registry PRIVATE
    themis_agent_skills
    benchmark::benchmark
    benchmark::benchmark_main
)
themis_apply_benchmark_release_flags(bench_agent_skills_registry)

themis_register_benchmark_ctest(
    NAME AgentSkillsRegistryBenchmarkSmoke
    TARGET bench_agent_skills_registry
    MODULE agent_skills
    KIND smoke
    TIMEOUT 1200
    MIN_TIME 0.01s
    EXTRA_LABELS not_release_critical
)

install(TARGETS bench_agent_skills_registry
    RUNTIME DESTINATION bin/benchmarks
    COMPONENT benchmarks
)
