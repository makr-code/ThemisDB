# Auto-generated module tests for prefix 'scheduler'

file(GLOB SCHEDULER_PREFIX_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/test_scheduler_*.cpp"
)

foreach(_src IN LISTS SCHEDULER_PREFIX_TEST_SOURCES)
    get_filename_component(_stem "${_src}" NAME_WE)
    set(_target "module_scheduler_${_stem}_focused")
    set(_ctest "${_stem}_scheduler_FocusedTests")
    set(_labels scheduler)

    if(TARGET ${_target})
        continue()
    endif()

    add_executable(${_target} "${_src}")
    if(NOT THEMIS_ENABLE_HTTP_SERVER AND
       (_stem STREQUAL "test_scheduler_integration" OR
        _stem STREQUAL "test_scheduler_coordination_failures"))
        target_sources(${_target} PRIVATE
            ${THEMIS_ROOT_DIR}/src/scheduler/task_scheduler.cpp
            ${THEMIS_ROOT_DIR}/src/scheduler/task_audit_event.cpp
            ${THEMIS_ROOT_DIR}/src/scheduler/task_audit_manager.cpp
            ${THEMIS_ROOT_DIR}/src/scheduler/task_result_store.cpp
            ${THEMIS_ROOT_DIR}/src/scheduler/task_anomaly_detector.cpp
            ${THEMIS_ROOT_DIR}/src/scheduler/hybrid_retention_manager.cpp
            ${THEMIS_ROOT_DIR}/src/scheduler/event_trigger.cpp
            ${THEMIS_ROOT_DIR}/src/scheduler/external_scheduler_adapter.cpp
        )
        if(_stem STREQUAL "test_scheduler_coordination_failures")
            target_sources(${_target} PRIVATE
                ${THEMIS_ROOT_DIR}/src/scheduler/distributed_task_coordinator.cpp
            )
        endif()
    endif()
    target_include_directories(${_target} PRIVATE
        ${THEMIS_ROOT_DIR}/include
        ${THEMIS_ROOT_DIR}/src
    )
    target_link_libraries(${_target} PRIVATE
        ${TEST_LIBS}
        themis_core
        spdlog::spdlog
        Threads::Threads
    )
    if(_stem STREQUAL "test_scheduler_integration")
        target_link_libraries(${_target} PRIVATE nlohmann_json::nlohmann_json)
    endif()
    target_compile_definitions(${_target} PRIVATE THEMIS_TEST_BUILD=1)

    if(_stem STREQUAL "test_scheduler_contract_hardening_focused" OR
       _stem STREQUAL "test_scheduler_integration" OR
       _stem STREQUAL "test_scheduler_stress_burst_retention")
        list(APPEND _labels wave_b wave_b_boundary_runtime_ops)
    endif()

    themis_register_module_focused_test(
        MODULE scheduler
        NAME ${_ctest}
        TARGET ${_target}
        TIER unit
        TIMEOUT 120
        LABELS ${_labels}
    )
endforeach()