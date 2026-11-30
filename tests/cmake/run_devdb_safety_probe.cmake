# Opt-in Windows probes; never run the complete HTTP suite or corruption fixtures.
# Usage: cmake -DPROBE=http-budget|startup-json|startup-yaml
#   -DBUILD_DIR=<worktree build> -P tests/cmake/run_devdb_safety_probe.cmake
# Acceptance: two HTTP budget cases pass without skips; invalid startup input
# is rejected before opening storage. Each invocation owns a fresh sandbox.
cmake_minimum_required(VERSION 3.20)

if(NOT WIN32)
    message(FATAL_ERROR "This probe is limited to the inspected Windows build")
endif()
if(NOT PROBE MATCHES "^(http-budget|startup-json|startup-yaml|startup-matrix|startup-valid-matrix)$")
    message(FATAL_ERROR "Select http-budget, startup-json, startup-yaml, startup-matrix, or startup-valid-matrix")
endif()
get_filename_component(_worktree "${CMAKE_CURRENT_LIST_DIR}/../.." REALPATH)
if(NOT DEFINED BUILD_DIR)
    message(FATAL_ERROR "BUILD_DIR is required")
endif()
get_filename_component(BUILD_DIR "${BUILD_DIR}" REALPATH)
file(READ "${BUILD_DIR}/CMakeCache.txt" _cache)
if(NOT _cache MATCHES "CMAKE_HOME_DIRECTORY:INTERNAL=${_worktree}[\r\n]")
    message(FATAL_ERROR "Build must belong to this worktree")
endif()
cmake_path(IS_PREFIX _worktree "${BUILD_DIR}" NORMALIZE _inside)
if(NOT _inside)
    message(FATAL_ERROR "Build and sandbox must remain inside this worktree")
endif()

# Prevent inherited integration settings from selecting existing data or peers.
execute_process(COMMAND cmd.exe /c set OUTPUT_VARIABLE _environment
    RESULT_VARIABLE _env_result)
if(NOT _env_result EQUAL 0)
    message(FATAL_ERROR "Cannot inspect inherited environment")
endif()
string(REPLACE "\n" ";" _environment "${_environment}")
foreach(_entry IN LISTS _environment)
    if(_entry MATCHES "^((THEMIS_[A-Za-z0-9_]+|SHARD_ID|CLUSTER_SIZE|ENABLE_METRICS|GTEST_[A-Za-z0-9_]+))=")
        unset(ENV{${CMAKE_MATCH_1}})
    endif()
endforeach()

string(RANDOM LENGTH 24 ALPHABET 0123456789abcdef _nonce)
set(_sandbox "${BUILD_DIR}/devdb-safety/${PROBE}-${_nonce}")
if(EXISTS "${_sandbox}")
    message(FATAL_ERROR "Refusing an existing sandbox")
endif()
file(MAKE_DIRECTORY "${_sandbox}/cwd" "${_sandbox}/tmp")
set(ENV{TEMP} "${_sandbox}/tmp")
set(ENV{TMP} "${_sandbox}/tmp")
set(ENV{THEMIS_PROVENANCE_DB_PATH} "${_sandbox}/provenance")
set(ENV{THEMIS_HEALTH_BIND_ADDRESS} "127.0.0.1")
set(ENV{THEMIS_HEALTH_PORT} "0")
set(ENV{THEMIS_WAL_GRPC_HOST} "127.0.0.1")
set(ENV{THEMIS_WAL_GRPC_PORT} "0")
set(ENV{THEMIS_DISABLE_AUTO_DOWNLOAD} "1")
message(STATUS "Fresh sandbox (retained, no recursive cleanup): ${_sandbox}")

if(PROBE STREQUAL "http-budget")
    # Schema validation is deliberately not disabled. Stage the current AQL
    # schema into the fresh working directory, not a repository data fixture.
    file(MAKE_DIRECTORY "${_sandbox}/cwd/config/schemas")
    file(COPY "${_worktree}/config/schemas/aql_request.json"
        DESTINATION "${_sandbox}/cwd/config/schemas")
    set(_exe "${BUILD_DIR}/bin/tests_by_module/network/Debug/module_network_test_http_aql_focused.exe")
    if(NOT EXISTS "${_exe}")
        message(FATAL_ERROR "Build module_network_test_http_aql_focused first")
    endif()
    # Existing fixture has a fixed port. Fail closed on a collision. This check
    # is not an atomic port reservation; run without competing HTTP fixtures.
    execute_process(COMMAND powershell.exe -NoProfile -NonInteractive -Command
        "$ErrorActionPreference='Stop'; $l=[System.Net.Sockets.TcpListener]::new([System.Net.IPAddress]::Loopback,18082); $l.Server.ExclusiveAddressUse=$true; try {$l.Start()} catch {exit 1} finally {$l.Stop()}"
        RESULT_VARIABLE _port_result TIMEOUT 10)
    if(NOT _port_result EQUAL 0)
        message(FATAL_ERROR "Loopback port 18082 unavailable; no HTTP test launched")
    endif()
    set(_filter "HttpAqlApiTest.DefaultFullScanBudgetIsUnlimitedOverHttp:HttpAqlBoundedScanTest.StartupFullScanBudgetRejectsClientOverrideOverHttp")
    execute_process(COMMAND "${_exe}" "--gtest_filter=${_filter}" --gtest_repeat=1
        WORKING_DIRECTORY "${_sandbox}/cwd"
        OUTPUT_VARIABLE _out ERROR_VARIABLE _err RESULT_VARIABLE _result TIMEOUT 45)
    message("${_out}${_err}")
    if(NOT _result EQUAL 0 OR NOT _out MATCHES "\\[  PASSED  \\] 2 tests\\."
       OR _out MATCHES "\\[  SKIPPED \\]")
        message(FATAL_ERROR "HTTP budget acceptance failed (exit: ${_result})")
    endif()
else()
    set(_exe "${BUILD_DIR}/bin/themis_server.exe")
    if(NOT EXISTS "${_exe}")
        message(FATAL_ERROR "Build themis_server first")
    endif()
    if(PROBE STREQUAL "startup-valid-matrix")
        foreach(_setting IN ITEMS
                aql_full_scan_entry_limit
                aql_max_rows
                aql_max_memory_bytes)
            foreach(_value IN ITEMS 0 14)
                string(RANDOM LENGTH 8 ALPHABET 0123456789abcdef _case)
                set(_config "${_sandbox}/startup-valid-${_setting}-${_case}.json")
                file(WRITE "${_config}"
                    "{\"storage\":{\"rocksdb_path\":\"${_sandbox}/db-${_case}\"},\"server\":{\"host\":\"127.0.0.1\",\"port\":0,\"${_setting}\":${_value}}}\n")
                execute_process(COMMAND "${_exe}" --config "${_config}"
                    --db "${_sandbox}/db-${_case}" --host 127.0.0.1 --port 0
                    --server-profile minimal --allow-hsm-stub --allow-degraded-build
                    WORKING_DIRECTORY "${_sandbox}/cwd"
                    OUTPUT_VARIABLE _out ERROR_VARIABLE _err RESULT_VARIABLE _result TIMEOUT 20)
                set(_combined "${_out}${_err}")
                if(NOT _combined MATCHES "server.${_setting}" AND
                   NOT _combined MATCHES "AQL fallback full-scan entry limit: ${_value}" AND
                   NOT _combined MATCHES "AQL max rows: ${_value}" AND
                   NOT _combined MATCHES "AQL max serialized memory bytes: ${_value}")
                    message(FATAL_ERROR "Valid ${_setting}=${_value} did not reach HTTP configuration")
                endif()
                if(_combined MATCHES "server.${_setting} must be")
                    message(FATAL_ERROR "Valid ${_setting}=${_value} was rejected")
                endif()
            endforeach()
        endforeach()
        message(STATUS "startup-valid-matrix: 0 and 14 accepted")
        return()
    endif()
    if(PROBE STREQUAL "startup-matrix")
        set(_invalid_values
            "-1"
            "true"
            "\"14\""
            "14.5"
            "18446744073709551616")
        foreach(_setting IN ITEMS
                aql_full_scan_entry_limit
                aql_max_rows
                aql_max_memory_bytes)
            foreach(_value IN LISTS _invalid_values)
                string(RANDOM LENGTH 8 ALPHABET 0123456789abcdef _case)
                set(_config "${_sandbox}/startup-${_setting}-${_case}.json")
                file(WRITE "${_config}"
                    "{\"storage\":{\"rocksdb_path\":\"${_sandbox}/db-${_case}\"},\"server\":{\"host\":\"127.0.0.1\",\"port\":0,\"${_setting}\":${_value}}}\n")
                execute_process(COMMAND "${_exe}" --config "${_config}"
                    --db "${_sandbox}/db-${_case}" --host 127.0.0.1 --port 0
                    --server-profile minimal --allow-hsm-stub --allow-degraded-build
                    WORKING_DIRECTORY "${_sandbox}/cwd"
                    OUTPUT_VARIABLE _out ERROR_VARIABLE _err RESULT_VARIABLE _result TIMEOUT 30)
                if(NOT _result EQUAL 1 OR NOT "${_out}${_err}" MATCHES
                   "server.${_setting}")
                    message(FATAL_ERROR "Startup matrix rejected ${_setting}=${_value} incorrectly (exit: ${_result})")
                endif()
                if(EXISTS "${_sandbox}/db-${_case}")
                    message(FATAL_ERROR "Invalid ${_setting}=${_value} opened storage")
                endif()
            endforeach()
        endforeach()
        message(STATUS "startup-matrix: invalid scalar acceptance passed")
        return()
    endif()
    if(PROBE STREQUAL "startup-json")
        set(_config "${_sandbox}/startup.json")
        file(WRITE "${_config}"
            "{\"storage\":{\"rocksdb_path\":\"${_sandbox}/db\",\"memtable_size_mb\":16,\"block_cache_size_mb\":16},\"server\":{\"host\":\"127.0.0.1\",\"port\":0,\"worker_threads\":1,\"aql_full_scan_entry_limit\":-1}}\n")
    else()
        set(_config "${_sandbox}/startup.yaml")
        file(WRITE "${_config}"
            "storage:\n  rocksdb_path: '${_sandbox}/db'\n  memtable_size_mb: 16\n  block_cache_size_mb: 16\nserver:\n  host: '127.0.0.1'\n  port: 0\n  worker_threads: 1\n  aql_full_scan_entry_limit: -1\n")
    endif()
    execute_process(COMMAND "${_exe}" --config "${_config}"
        --db "${_sandbox}/db" --host 127.0.0.1 --port 0
        --server-profile minimal --allow-hsm-stub --allow-degraded-build
        WORKING_DIRECTORY "${_sandbox}/cwd"
        OUTPUT_VARIABLE _out ERROR_VARIABLE _err RESULT_VARIABLE _result TIMEOUT 30)
    message("${_out}${_err}")
    if(NOT _result EQUAL 1 OR NOT "${_out}${_err}" MATCHES
       "server.aql_full_scan_entry_limit must be a non-negative integer")
        message(FATAL_ERROR "Startup rejection unproven (exit: ${_result}); stop")
    endif()
    if(EXISTS "${_sandbox}/db")
        message(FATAL_ERROR
            "Startup opened storage before rejecting invalid scan policy; initialization-order blocker. Stop; no existing data was used.")
    endif()
endif()
message(STATUS "${PROBE}: acceptance passed")
