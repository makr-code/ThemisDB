# benchmarks/security/CMakeLists.txt
# Auto-glob all bench_*.cpp files and register them as standard benchmarks.

if(NOT THEMIS_BUILD_BENCHMARKS)
    return()
endif()

if(NOT TARGET benchmark::benchmark)
    message(STATUS "[benchmarks/security] Google Benchmark not found — skipping")
    return()
endif()

message(STATUS "[benchmarks/security] Configuring security benchmark targets")

file(GLOB SEC_BENCH_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/bench_*.cpp")
set(_canonically_registered_security_benchmarks
    bench_audit_export_gates
    bench_encryption
    bench_hsm_provider
    bench_sbom_verification_gates
    bench_security_phase2_crypto_gates
    bench_security_phase3_policy_gates
    bench_security_release_gates
)

foreach(_src IN LISTS SEC_BENCH_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)

    if(_stem STREQUAL "bench_security" OR _stem STREQUAL "bench_compliance_security_governance")
        continue()
    endif()

    # Canonical security benchmarks are already registered centrally in
    # benchmarks/CMakeLists.txt. Do not execute the same source twice under a
    # different target name; the duplicates add contention without coverage.
    if(TARGET ${_stem} OR _stem IN_LIST _canonically_registered_security_benchmarks)
        continue()
    endif()

    set(_target "bench_security_${_stem}")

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

    target_compile_definitions(${_target} PRIVATE THEMIS_BENCHMARK_BUILD=1)
    target_compile_features(${_target} PRIVATE cxx_std_17)

    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        themis_apply_benchmark_release_flags(${_target})
    endif()

    install(TARGETS ${_target}
        RUNTIME DESTINATION bin/benchmarks
        COMPONENT benchmarks
    )

    set(_benchmark_timeout 120)
    if(_stem STREQUAL "bench_audit_export_gates")
        set(_benchmark_timeout 300)
    endif()
    themis_register_benchmark_ctest(
        NAME    "${_target}"
        TARGET  "${_target}"
        MODULE  "security"
        TIMEOUT "${_benchmark_timeout}"
    )

    message(STATUS "[benchmarks/security] Registered ${_target}")
endforeach()
