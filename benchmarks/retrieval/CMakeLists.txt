cmake_minimum_required(VERSION 3.20)
# benchmarks/retrieval — Wave D dedicated gate benchmarks

# RT-BM-01..04: retrieval engine dedicated benchmark gates
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bench_retrieval_dedicated_gates.cpp")
    add_executable(bench_retrieval_dedicated_gates
        bench_retrieval_dedicated_gates.cpp
    )
    target_include_directories(bench_retrieval_dedicated_gates PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(bench_retrieval_dedicated_gates PRIVATE
        benchmark::benchmark
        Threads::Threads
    )
    target_compile_definitions(bench_retrieval_dedicated_gates PRIVATE
        THEMIS_TEST_BUILD=1
    )
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bench_dual_read_validator.cpp")
    file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/dual_read_fixture.json"
        THEMIS_RETRIEVAL_JUDGMENT_DIGEST)
    add_executable(bench_dual_read_validator
        bench_dual_read_validator.cpp
    )
    target_include_directories(bench_dual_read_validator PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(bench_dual_read_validator PRIVATE
        benchmark::benchmark
        themis_retrieval
        spdlog::spdlog
        Threads::Threads
    )
    target_compile_definitions(bench_dual_read_validator PRIVATE
        THEMIS_TEST_BUILD=1
        THEMIS_RETRIEVAL_BENCH_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/dual_read_fixture.json"
        THEMIS_RETRIEVAL_JUDGMENT_DIGEST="${THEMIS_RETRIEVAL_JUDGMENT_DIGEST}"
    )

    themis_register_benchmark_ctest(
        NAME    "bench_dual_read_validator"
        TARGET  "bench_dual_read_validator"
        MODULE  "retrieval"
        TIMEOUT 300
        MIN_TIME "0.1s"
    )
endif()
