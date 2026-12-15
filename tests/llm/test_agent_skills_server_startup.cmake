if(NOT DEFINED SERVER_BINARY OR NOT EXISTS "${SERVER_BINARY}" OR
   NOT DEFINED SCRATCH_ROOT OR NOT IS_DIRECTORY "${SCRATCH_ROOT}")
    message(FATAL_ERROR "Server binary and existing scratch root are required")
endif()

string(RANDOM LENGTH 24 ALPHABET 0123456789abcdef _id)
set(_base "${SCRATCH_ROOT}/agent-skills-server-test-${_id}")
set(_run "${_base}/bin")
set(_log "${_base}/logs/themis_server.log")
set(_config "${_base}/server.json")
set(_skills "${_base}/skills")
file(MAKE_DIRECTORY "${_run}" "${_skills}/test-skill")
file(WRITE "${_skills}/test-skill/SKILL.md"
    "---\nname: test-skill\ndescription: Test startup catalog.\n---\nTest guidance.\n")
string(REPLACE "\\" "\\\\" _skills_json "${_skills}")
string(REPLACE "\\" "\\\\" _missing_json "${_base}/missing")

function(check_startup name skills expected)
    file(REMOVE "${_log}")
    file(WRITE "${_config}"
        "{\"llm\":{\"agent_skills\":${skills}},\"server\":{\"aql_full_scan_entry_limit\":-1}}")
    execute_process(
        COMMAND "${SERVER_BINARY}" --config "${_config}" --host 127.0.0.1
                --port 8765 --threads 1 --db "${_base}/unused-db"
        WORKING_DIRECTORY "${_run}"
        RESULT_VARIABLE _exit
        OUTPUT_QUIET ERROR_QUIET
        TIMEOUT 30
    )
    if(NOT _exit STREQUAL "1" OR NOT EXISTS "${_log}")
        message(FATAL_ERROR "${name}: server did not stop as expected (exit ${_exit})")
    endif()
    file(READ "${_log}" _output)
    string(FIND "${_output}" "${expected}" _found)
    if(_found EQUAL -1)
        message(FATAL_ERROR "${name}: expected startup diagnostic not found")
    endif()
    string(FIND "${_output}" "server.aql_full_scan_entry_limit must be" _stopped)
    if(name STREQUAL "required" OR
       name STREQUAL "http-disabled" OR
       name STREQUAL "http-mode")
        if(NOT _stopped EQUAL -1)
            message(FATAL_ERROR "${name}: server continued after required catalog failure")
        endif()
    else()
        if(_stopped EQUAL -1)
            message(FATAL_ERROR "${name}: server stopped before later configuration validation")
        endif()
    endif()
    if(name STREQUAL "disabled")
        string(FIND "${_output}" "Agent Skills catalog" _catalog_log)
        if(NOT _catalog_log EQUAL -1)
            message(FATAL_ERROR "${name}: disabled catalog unexpectedly initialized")
        endif()
    endif()
endfunction()

check_startup(required "{\"enabled\":true,\"root\":\"\"}"
    "Agent Skills catalog required for startup")
check_startup(ready "{\"enabled\":true,\"root\":\"${_skills_json}\"}"
    "Agent Skills catalog ready with 1 packages")
check_startup(http-disabled "{\"enabled\":false,\"http_execution_enabled\":true}"
    "http_execution_enabled requires enabled=true")
check_startup(http-mode
    "{\"enabled\":true,\"root\":\"${_skills_json}\",\"http_execution_enabled\":true,\"http_governance_key_id\":\"startup-test-key\"}"
    "Agent Skills HTTP execution requires a validated mode spec")
check_startup(optional "{\"enabled\":true,\"root\":\"${_missing_json}\",\"startup_failure_policy\":\"optional\"}"
    "Optional Agent Skills catalog unavailable")
check_startup(disabled "{\"enabled\":false}"
    "server.aql_full_scan_entry_limit must be")

file(REMOVE_RECURSE "${_base}")
