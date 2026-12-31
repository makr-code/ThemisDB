# ThemisDB External Dependencies Management

# vcpkg Integration
if(DEFINED VCPKG_ROOT_DIR)
    set(_the_vcpkg_root "${VCPKG_ROOT_DIR}")
elseif(DEFINED ENV{VCPKG_ROOT})
    set(_the_vcpkg_root "$ENV{VCPKG_ROOT}")
else()
    set(_the_vcpkg_root "${CMAKE_SOURCE_DIR}/vcpkg")
endif()

if(DEFINED _THEMIS_VCPKG_INSTALLED_DIR)
    set(_themis_vcpkg_installed_root "${_THEMIS_VCPKG_INSTALLED_DIR}")
elseif(DEFINED VCPKG_INSTALLED_DIR AND NOT "${VCPKG_INSTALLED_DIR}" STREQUAL "")
    set(_themis_vcpkg_installed_root "${VCPKG_INSTALLED_DIR}")
else()
    set(_themis_vcpkg_installed_root "${CMAKE_SOURCE_DIR}/vcpkg_installed")
endif()

# Respect the system-package build mode: the community/system presets intentionally
# leave CMAKE_TOOLCHAIN_FILE empty to avoid network-vcpkg bootstrapping. A local
# checkout must not silently override that explicit opt-out.
if(DEFINED CMAKE_TOOLCHAIN_FILE AND "${CMAKE_TOOLCHAIN_FILE}" STREQUAL "")
    message(STATUS "CMAKE_TOOLCHAIN_FILE is empty; skipping automatic vcpkg activation (system package mode)")
elseif(EXISTS "${_the_vcpkg_root}")
    set(CMAKE_TOOLCHAIN_FILE "${_the_vcpkg_root}/scripts/buildsystems/vcpkg.cmake" CACHE STRING "Vcpkg toolchain file")
    set(_vcpkg_prefix_roots)
    if(WIN32)
        file(GLOB _vcpkg_packages "${_the_vcpkg_root}/packages/*_x64-windows")
        set(_themis_vcpkg_default_triplet "x64-windows")
    else()
        file(GLOB _vcpkg_packages "${_the_vcpkg_root}/packages/*_x64-linux")
        set(_themis_vcpkg_default_triplet "x64-linux")
    endif()
    if(DEFINED VCPKG_TARGET_TRIPLET AND NOT "${VCPKG_TARGET_TRIPLET}" STREQUAL "")
        set(_themis_vcpkg_triplet "${VCPKG_TARGET_TRIPLET}")
    else()
        set(_themis_vcpkg_triplet "${_themis_vcpkg_default_triplet}")
    endif()
    list(APPEND _vcpkg_prefix_roots "${_themis_vcpkg_installed_root}/${_themis_vcpkg_triplet}")
    if(NOT DEFINED VCPKG_INSTALLED_DIR OR "${VCPKG_INSTALLED_DIR}" STREQUAL "")
        list(APPEND _vcpkg_prefix_roots "${_the_vcpkg_root}/installed/${_themis_vcpkg_triplet}")
    endif()
    list(REMOVE_DUPLICATES _vcpkg_prefix_roots)
    message(STATUS "vcpkg root: ${_the_vcpkg_root}")
    list(LENGTH _vcpkg_packages _vcpkg_package_count)
    message(STATUS "vcpkg package dirs discovered: ${_vcpkg_package_count}")
    message(STATUS "vcpkg prefix roots: ${_vcpkg_prefix_roots}")
    foreach(_prefix_root ${_vcpkg_prefix_roots})
        if(EXISTS "${_prefix_root}")
            list(APPEND CMAKE_PREFIX_PATH "${_prefix_root}")
            list(APPEND CMAKE_PREFIX_PATH
                "${_prefix_root}/lib/cmake"
                "${_prefix_root}/share"
                "${_prefix_root}/lib"
            )
            list(APPEND CMAKE_LIBRARY_PATH "${_prefix_root}/lib")
            list(APPEND CMAKE_INCLUDE_PATH "${_prefix_root}/include")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES CMAKE_PREFIX_PATH)
    list(REMOVE_DUPLICATES CMAKE_LIBRARY_PATH)
    list(REMOVE_DUPLICATES CMAKE_INCLUDE_PATH)

    # Pre-seed ZLIB variables from the active vcpkg installation. Clear any
    # lingering cache entries that still point at a prior vcpkg root or package
    # layout before we repopulate from the current triplet.
    set(_themis_vcpkg_triplet "${VCPKG_TARGET_TRIPLET}")
    if(NOT _themis_vcpkg_triplet)
        if(WIN32)
            set(_themis_vcpkg_triplet "x64-windows")
        else()
            set(_themis_vcpkg_triplet "x64-linux")
        endif()
    endif()

    set(_themis_vcpkg_installed_zlib_root "${_themis_vcpkg_installed_root}/${_themis_vcpkg_triplet}")
    set(_themis_vcpkg_package_zlib_root "")
    if(NOT DEFINED VCPKG_INSTALLED_DIR OR "${VCPKG_INSTALLED_DIR}" STREQUAL "")
        set(_themis_vcpkg_package_zlib_root "${_the_vcpkg_root}/packages/zlib_${_themis_vcpkg_triplet}")
    endif()

    foreach(_themis_zlib_var IN ITEMS ZLIB_LIBRARY ZLIB_LIBRARY_RELEASE ZLIB_LIBRARY_DEBUG ZLIB_INCLUDE_DIR)
        if(DEFINED ${_themis_zlib_var})
            set(_themis_zlib_value "${${_themis_zlib_var}}")
            string(REPLACE "\\" "/" _themis_zlib_value "${_themis_zlib_value}")
            string(REPLACE "\\" "/" _themis_vcpkg_root_path "${_the_vcpkg_root}")
            string(REPLACE "\\" "/" _themis_vcpkg_installed_path "${_themis_vcpkg_installed_root}")
            string(TOLOWER "${_themis_zlib_value}" _themis_zlib_value_lower)
            string(TOLOWER "${_themis_vcpkg_root_path}" _themis_vcpkg_root_lower)
            string(TOLOWER "${_themis_vcpkg_installed_path}" _themis_vcpkg_installed_lower)
            set(_themis_zlib_value_is_stale FALSE)
            if(_themis_zlib_value_lower MATCHES ".*vcpkg.*")
                if(_themis_zlib_value_lower MATCHES "^${_themis_vcpkg_root_lower}/packages/zlib_.*" AND
                   NOT _themis_zlib_value_lower MATCHES "^${_themis_vcpkg_root_lower}/packages/zlib_${_themis_vcpkg_triplet}.*")
                    set(_themis_zlib_value_is_stale TRUE)
                elseif(_themis_zlib_value_lower MATCHES "^${_themis_vcpkg_installed_lower}/[^/]+.*" AND
                        NOT _themis_zlib_value_lower MATCHES "^${_themis_vcpkg_installed_lower}/${_themis_vcpkg_triplet}.*")
                    set(_themis_zlib_value_is_stale TRUE)
                elseif(NOT _themis_zlib_value_lower MATCHES "^${_themis_vcpkg_root_lower}.*" AND
                        NOT _themis_zlib_value_lower MATCHES "^${_themis_vcpkg_installed_lower}.*")
                    set(_themis_zlib_value_is_stale TRUE)
                endif()
            endif()
            if(_themis_zlib_value_is_stale)
                unset(${_themis_zlib_var} CACHE)
            endif()
        endif()
    endforeach()

    if(EXISTS "${_themis_vcpkg_installed_zlib_root}/lib/zlib.lib")
        set(ZLIB_LIBRARY "${_themis_vcpkg_installed_zlib_root}/lib/zlib.lib" CACHE FILEPATH "zlib library (preseeded from installed vcpkg tree)" FORCE)
        set(ZLIB_LIBRARY_RELEASE "${_themis_vcpkg_installed_zlib_root}/lib/zlib.lib" CACHE FILEPATH "zlib release library (preseeded from installed vcpkg tree)" FORCE)
    elseif(EXISTS "${_themis_vcpkg_installed_zlib_root}/lib/z.lib")
        set(ZLIB_LIBRARY "${_themis_vcpkg_installed_zlib_root}/lib/z.lib" CACHE FILEPATH "zlib library (preseeded from installed vcpkg tree)" FORCE)
        set(ZLIB_LIBRARY_RELEASE "${_themis_vcpkg_installed_zlib_root}/lib/z.lib" CACHE FILEPATH "zlib release library (preseeded from installed vcpkg tree)" FORCE)
    elseif(EXISTS "${_themis_vcpkg_installed_zlib_root}/lib/libz.a")
        set(ZLIB_LIBRARY "${_themis_vcpkg_installed_zlib_root}/lib/libz.a" CACHE FILEPATH "zlib library (preseeded from installed vcpkg tree)" FORCE)
        set(ZLIB_LIBRARY_RELEASE "${_themis_vcpkg_installed_zlib_root}/lib/libz.a" CACHE FILEPATH "zlib release library (preseeded from installed vcpkg tree)" FORCE)
    elseif(EXISTS "${_themis_vcpkg_installed_zlib_root}/lib/libz.so")
        set(ZLIB_LIBRARY "${_themis_vcpkg_installed_zlib_root}/lib/libz.so" CACHE FILEPATH "zlib library (preseeded from installed vcpkg tree)" FORCE)
        set(ZLIB_LIBRARY_RELEASE "${_themis_vcpkg_installed_zlib_root}/lib/libz.so" CACHE FILEPATH "zlib release library (preseeded from installed vcpkg tree)" FORCE)
    elseif(EXISTS "${_themis_vcpkg_installed_zlib_root}/lib/z.so")
        set(ZLIB_LIBRARY "${_themis_vcpkg_installed_zlib_root}/lib/z.so" CACHE FILEPATH "zlib library (preseeded from installed vcpkg tree)" FORCE)
        set(ZLIB_LIBRARY_RELEASE "${_themis_vcpkg_installed_zlib_root}/lib/z.so" CACHE FILEPATH "zlib release library (preseeded from installed vcpkg tree)" FORCE)
    else()
        unset(ZLIB_LIBRARY CACHE)
        unset(ZLIB_LIBRARY_RELEASE CACHE)
    endif()

    if(EXISTS "${_themis_vcpkg_installed_zlib_root}/include")
        set(ZLIB_INCLUDE_DIR "${_themis_vcpkg_installed_zlib_root}/include" CACHE PATH "zlib include dir (preseeded from installed vcpkg tree)" FORCE)
    endif()

    if(_themis_vcpkg_package_zlib_root AND EXISTS "${_themis_vcpkg_package_zlib_root}")
        set(_zlib_lib_path "")
        if(EXISTS "${_themis_vcpkg_package_zlib_root}/lib/zlib.lib")
            set(_zlib_lib_path "${_themis_vcpkg_package_zlib_root}/lib/zlib.lib")
        elseif(EXISTS "${_themis_vcpkg_package_zlib_root}/lib/z.lib")
            set(_zlib_lib_path "${_themis_vcpkg_package_zlib_root}/lib/z.lib")
        elseif(EXISTS "${_themis_vcpkg_package_zlib_root}/lib/libz.a")
            set(_zlib_lib_path "${_themis_vcpkg_package_zlib_root}/lib/libz.a")
        elseif(EXISTS "${_themis_vcpkg_package_zlib_root}/lib/libz.so")
            set(_zlib_lib_path "${_themis_vcpkg_package_zlib_root}/lib/libz.so")
        elseif(EXISTS "${_themis_vcpkg_package_zlib_root}/lib/z.so")
            set(_zlib_lib_path "${_themis_vcpkg_package_zlib_root}/lib/z.so")
        endif()
        if(_zlib_lib_path AND (NOT ZLIB_LIBRARY OR NOT EXISTS "${ZLIB_LIBRARY}"))
            set(ZLIB_LIBRARY "${_zlib_lib_path}" CACHE FILEPATH "zlib library (preseeded from vcpkg package tree)" FORCE)
        endif()
        if(_zlib_lib_path AND (NOT ZLIB_LIBRARY_RELEASE OR NOT EXISTS "${ZLIB_LIBRARY_RELEASE}"))
            set(ZLIB_LIBRARY_RELEASE "${_zlib_lib_path}" CACHE FILEPATH "zlib release library (preseeded from vcpkg package tree)" FORCE)
        endif()
        set(_zlib_inc_path "${_themis_vcpkg_package_zlib_root}/include")
        if(EXISTS "${_zlib_inc_path}" AND (NOT ZLIB_INCLUDE_DIR OR NOT EXISTS "${ZLIB_INCLUDE_DIR}"))
            set(ZLIB_INCLUDE_DIR "${_zlib_inc_path}" CACHE PATH "zlib include dir (preseeded from vcpkg package tree)" FORCE)
        endif()
    endif()
else()
    message(STATUS "vcpkg root not found at ${_the_vcpkg_root}; skipping vcpkg package prefix setup")
endif()

set(THEMIS_VCPKG_INSTALL_RETRY_COUNT "2" CACHE STRING
    "Number of retries for vcpkg auto-bootstrap installs on lock contention")
set(THEMIS_VCPKG_INSTALL_RETRY_DELAY_SEC "3" CACHE STRING
    "Delay in seconds between vcpkg auto-bootstrap retry attempts")
set(THEMIS_VCPKG_INSTALL_TIMEOUT_SEC "900" CACHE STRING
    "Timeout in seconds for a single vcpkg auto-bootstrap install attempt")
set(THEMIS_VCPKG_LOCK_WAIT_TIMEOUT_SEC "30" CACHE STRING
    "Maximum time in seconds to wait for a busy vcpkg lock before each install attempt")
set(THEMIS_VCPKG_LOCK_WAIT_POLL_SEC "2" CACHE STRING
    "Polling interval in seconds while waiting for vcpkg lock release")
option(THEMIS_VCPKG_FAIL_FAST_ON_LOCK
    "Fail immediately when a vcpkg lock is already active instead of waiting/retrying. Useful for diagnosis and CI gating."
    OFF
)

function(themis_wait_for_vcpkg_lock)
    set(_themis_lock_paths
        "${_themis_vcpkg_installed_root}/vcpkg/vcpkg-running.lock"
        "${_the_vcpkg_root}/vcpkg-running.lock"
    )

    math(EXPR _themis_wait_deadline "${THEMIS_VCPKG_LOCK_WAIT_TIMEOUT_SEC}")
    if(_themis_wait_deadline LESS 0)
        set(_themis_wait_deadline 0)
    endif()

    math(EXPR _themis_wait_poll "${THEMIS_VCPKG_LOCK_WAIT_POLL_SEC}")
    if(_themis_wait_poll LESS 1)
        set(_themis_wait_poll 1)
    endif()

    foreach(_themis_lock_file ${_themis_lock_paths})
        if(EXISTS "${_themis_lock_file}")
            if(THEMIS_VCPKG_FAIL_FAST_ON_LOCK)
                set(THEMIS_VCPKG_LOCK_WAIT_RESULT "FAIL_FAST" PARENT_SCOPE)
                return()
            endif()
            break()
        endif()
    endforeach()

    set(_themis_wait_elapsed 0)
    set(_themis_lock_busy TRUE)
    while(_themis_lock_busy)
        set(_themis_lock_busy FALSE)
        foreach(_themis_lock_file ${_themis_lock_paths})
            if(EXISTS "${_themis_lock_file}")
                set(_themis_lock_busy TRUE)
                break()
            endif()
        endforeach()

        if(NOT _themis_lock_busy)
            break()
        endif()

        if(THEMIS_VCPKG_FAIL_FAST_ON_LOCK)
            set(THEMIS_VCPKG_LOCK_WAIT_RESULT "FAIL_FAST" PARENT_SCOPE)
            return()
        endif()

        if(_themis_wait_elapsed GREATER_EQUAL _themis_wait_deadline)
            set(THEMIS_VCPKG_LOCK_WAIT_RESULT "TIMEOUT" PARENT_SCOPE)
            return()
        endif()

        message(STATUS "Auto-bootstrap: waiting for vcpkg lock release (${_themis_wait_elapsed}/${_themis_wait_deadline}s)")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep "${_themis_wait_poll}")
        math(EXPR _themis_wait_elapsed "${_themis_wait_elapsed} + ${_themis_wait_poll}")
    endwhile()

    set(THEMIS_VCPKG_LOCK_WAIT_RESULT "OK" PARENT_SCOPE)
endfunction()

function(themis_try_vcpkg_install _themis_pkg)
    if(NOT THEMIS_AUTO_BOOTSTRAP_DEPS)
        return()
    endif()
    if(NOT EXISTS "${_the_vcpkg_root}")
        return()
    endif()

    set(_themis_vcpkg_exe "${_the_vcpkg_root}/vcpkg")
    if(WIN32)
        set(_themis_vcpkg_exe "${_the_vcpkg_root}/vcpkg.exe")
    endif()
    if(NOT EXISTS "${_themis_vcpkg_exe}")
        message(WARNING "vcpkg executable not found at ${_themis_vcpkg_exe}; cannot auto-install ${_themis_pkg}")
        return()
    endif()

    if(DEFINED VCPKG_TARGET_TRIPLET AND NOT "${VCPKG_TARGET_TRIPLET}" STREQUAL "")
        set(_themis_triplet "${VCPKG_TARGET_TRIPLET}")
    elseif(WIN32)
        set(_themis_triplet "x64-windows")
    else()
        set(_themis_triplet "x64-linux")
    endif()

    set(_themis_vcpkg_install_options)
    if(DEFINED VCPKG_INSTALLED_DIR AND NOT "${VCPKG_INSTALLED_DIR}" STREQUAL "")
        list(APPEND _themis_vcpkg_install_options "--x-install-root=${VCPKG_INSTALLED_DIR}")
    endif()
    if(VCPKG_INSTALL_OPTIONS)
        list(APPEND _themis_vcpkg_install_options ${VCPKG_INSTALL_OPTIONS})
    endif()

    set(_themis_manifest_mode OFF)
    if(EXISTS "${CMAKE_SOURCE_DIR}/vcpkg.json")
        set(_themis_manifest_mode ON)
    endif()

    if(_themis_manifest_mode)
        get_property(_themis_manifest_install_attempted GLOBAL PROPERTY THEMIS_VCPKG_MANIFEST_INSTALL_ATTEMPTED)
        if(_themis_manifest_install_attempted)
            message(STATUS "Auto-bootstrap: manifest install already attempted in this configure run; skipping duplicate trigger for '${_themis_pkg}'")
            return()
        endif()

        math(EXPR _themis_retry_max "${THEMIS_VCPKG_INSTALL_RETRY_COUNT}")
        if(_themis_retry_max LESS 0)
            set(_themis_retry_max 0)
        endif()
        math(EXPR _themis_attempt_total "${_themis_retry_max} + 1")

        set(_themis_install_result 1)
        set(_themis_install_stdout "")
        set(_themis_install_stderr "")
        foreach(_themis_attempt RANGE 1 ${_themis_attempt_total})
            message(STATUS "Auto-bootstrap: manifest-mode install for '${_themis_pkg}' (attempt ${_themis_attempt}/${_themis_attempt_total}, triplet ${_themis_triplet})")
            themis_wait_for_vcpkg_lock()
            if(THEMIS_VCPKG_LOCK_WAIT_RESULT STREQUAL "TIMEOUT")
                set(_themis_install_result "lock-timeout")
                set(_themis_install_stdout "")
                set(_themis_install_stderr "vcpkg-running.lock remained busy before install attempt")
            elseif(THEMIS_VCPKG_LOCK_WAIT_RESULT STREQUAL "FAIL_FAST")
                set(_themis_install_result "lock-fail-fast")
                set(_themis_install_stdout "")
                set(_themis_install_stderr "vcpkg-running.lock already held and THEMIS_VCPKG_FAIL_FAST_ON_LOCK=ON")
            else()
                execute_process(
                    COMMAND "${_themis_vcpkg_exe}" install --triplet "${_themis_triplet}" --disable-metrics
                        ${_themis_vcpkg_install_options}
                    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                    RESULT_VARIABLE _themis_install_result
                    OUTPUT_VARIABLE _themis_install_stdout
                    ERROR_VARIABLE _themis_install_stderr
                    TIMEOUT ${THEMIS_VCPKG_INSTALL_TIMEOUT_SEC}
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_STRIP_TRAILING_WHITESPACE
                )
            endif()

            if(_themis_install_result EQUAL 0)
                break()
            endif()

            set(_themis_lock_error FALSE)
            if(_themis_install_stderr MATCHES "failed to take lock" OR _themis_install_stderr MATCHES "waiting to take filesystem lock" OR _themis_install_result MATCHES "timeout" OR _themis_install_result STREQUAL "lock-timeout" OR _themis_install_result STREQUAL "lock-fail-fast")
                set(_themis_lock_error TRUE)
            endif()
            if(NOT _themis_lock_error)
                break()
            endif()
            if(_themis_attempt LESS _themis_attempt_total)
                message(STATUS "Auto-bootstrap: lock contention detected, retrying in ${THEMIS_VCPKG_INSTALL_RETRY_DELAY_SEC}s")
                execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep "${THEMIS_VCPKG_INSTALL_RETRY_DELAY_SEC}")
            endif()
        endforeach()

        set_property(GLOBAL PROPERTY THEMIS_VCPKG_MANIFEST_INSTALL_ATTEMPTED TRUE)
    else()
        math(EXPR _themis_retry_max "${THEMIS_VCPKG_INSTALL_RETRY_COUNT}")
        if(_themis_retry_max LESS 0)
            set(_themis_retry_max 0)
        endif()
        math(EXPR _themis_attempt_total "${_themis_retry_max} + 1")

        set(_themis_install_result 1)
        set(_themis_install_stdout "")
        set(_themis_install_stderr "")
        foreach(_themis_attempt RANGE 1 ${_themis_attempt_total})
            message(STATUS "Auto-bootstrap: installing '${_themis_pkg}' (attempt ${_themis_attempt}/${_themis_attempt_total}, triplet ${_themis_triplet})")
            themis_wait_for_vcpkg_lock()
            if(THEMIS_VCPKG_LOCK_WAIT_RESULT STREQUAL "TIMEOUT")
                set(_themis_install_result "lock-timeout")
                set(_themis_install_stdout "")
                set(_themis_install_stderr "vcpkg-running.lock remained busy before install attempt")
            elseif(THEMIS_VCPKG_LOCK_WAIT_RESULT STREQUAL "FAIL_FAST")
                set(_themis_install_result "lock-fail-fast")
                set(_themis_install_stdout "")
                set(_themis_install_stderr "vcpkg-running.lock already held and THEMIS_VCPKG_FAIL_FAST_ON_LOCK=ON")
            else()
                execute_process(
                    COMMAND "${_themis_vcpkg_exe}" install "${_themis_pkg}" --triplet "${_themis_triplet}" --recurse --disable-metrics
                        ${_themis_vcpkg_install_options}
                    WORKING_DIRECTORY "${_the_vcpkg_root}"
                    RESULT_VARIABLE _themis_install_result
                    OUTPUT_VARIABLE _themis_install_stdout
                    ERROR_VARIABLE _themis_install_stderr
                    TIMEOUT ${THEMIS_VCPKG_INSTALL_TIMEOUT_SEC}
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_STRIP_TRAILING_WHITESPACE
                )
            endif()

            if(_themis_install_result EQUAL 0)
                break()
            endif()

            set(_themis_lock_error FALSE)
            if(_themis_install_stderr MATCHES "failed to take lock" OR _themis_install_stderr MATCHES "waiting to take filesystem lock" OR _themis_install_result MATCHES "timeout" OR _themis_install_result STREQUAL "lock-timeout" OR _themis_install_result STREQUAL "lock-fail-fast")
                set(_themis_lock_error TRUE)
            endif()
            if(NOT _themis_lock_error)
                break()
            endif()
            if(_themis_attempt LESS _themis_attempt_total)
                message(STATUS "Auto-bootstrap: lock contention detected, retrying in ${THEMIS_VCPKG_INSTALL_RETRY_DELAY_SEC}s")
                execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep "${THEMIS_VCPKG_INSTALL_RETRY_DELAY_SEC}")
            endif()
        endforeach()
    endif()

    if(_themis_install_result EQUAL 0)
        message(STATUS "Auto-bootstrap: vcpkg package '${_themis_pkg}' installed/resolved")
    else()
        set(_themis_lock_error FALSE)
        set(_themis_timeout_error FALSE)
        if(_themis_install_stderr MATCHES "failed to take lock" OR _themis_install_stderr MATCHES "waiting to take filesystem lock" OR _themis_install_result STREQUAL "lock-timeout" OR _themis_install_result STREQUAL "lock-fail-fast")
            set(_themis_lock_error TRUE)
            set_property(GLOBAL PROPERTY THEMIS_VCPKG_LOCK_CONTENTION TRUE)
        endif()
        if(_themis_install_result MATCHES "timeout" AND NOT _themis_install_result STREQUAL "lock-timeout")
            set(_themis_timeout_error TRUE)
            set_property(GLOBAL PROPERTY THEMIS_VCPKG_INSTALL_TIMEOUT TRUE)
        endif()
        message(WARNING
            "Auto-bootstrap: failed to install '${_themis_pkg}' via vcpkg (exit ${_themis_install_result}).\n"
            "stdout: ${_themis_install_stdout}\n"
            "stderr: ${_themis_install_stderr}")
        if(_themis_lock_error)
            message(WARNING
                "Auto-bootstrap: vcpkg lock contention detected. Ensure no parallel vcpkg/cmake configure is running, then rerun configure.")
        endif()
        if(_themis_timeout_error)
            message(WARNING
                "Auto-bootstrap: vcpkg install timed out after ${THEMIS_VCPKG_INSTALL_TIMEOUT_SEC}s. Increase THEMIS_VCPKG_INSTALL_TIMEOUT_SEC for cold caches/large dependency rebuilds.")
        endif()
    endif()
endfunction()

set(_themis_vcpkg_hint_includes "")
set(_themis_vcpkg_hint_libs "")
foreach(_themis_prefix_root ${_vcpkg_prefix_roots})
    if(EXISTS "${_themis_prefix_root}/include")
        list(APPEND _themis_vcpkg_hint_includes "${_themis_prefix_root}/include")
    endif()
    if(EXISTS "${_themis_prefix_root}/lib")
        list(APPEND _themis_vcpkg_hint_libs "${_themis_prefix_root}/lib")
    endif()
    if(EXISTS "${_themis_prefix_root}/debug/lib")
        list(APPEND _themis_vcpkg_hint_libs "${_themis_prefix_root}/debug/lib")
    endif()
endforeach()

# Prefer CONFIG packages (vcpkg) over FindXXX modules
set(CMAKE_FIND_PACKAGE_PREFER_CONFIG ON)

# ============================================================================
# RELEASE BUILD MODE DETECTION AND VALIDATION
# ============================================================================

# Automatically detect release mode based on CMAKE_BUILD_TYPE
if(CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo|MinSizeRel)$")
    set(_themis_default_release_build ON)
else()
    set(_themis_default_release_build OFF)
endif()

option(THEMIS_RELEASE_BUILD
    "Enforce strict dependency checking for production/release builds. Automatically ON for Release/RelWithDebInfo/MinSizeRel builds."
    ${_themis_default_release_build}
)

# Validate incompatible flag combinations for release builds
if(THEMIS_RELEASE_BUILD AND THEMIS_ALLOW_MISSING_ROCKSDB)
    message(FATAL_ERROR
        "INVALID CONFIGURATION: THEMIS_RELEASE_BUILD=ON and THEMIS_ALLOW_MISSING_ROCKSDB=ON are mutually exclusive. "
        "Release builds cannot tolerate missing dependencies. Use THEMIS_ALLOW_MISSING_ROCKSDB=ON only in diagnostic/development builds with CMAKE_BUILD_TYPE=Debug."
    )
endif()

if(THEMIS_RELEASE_BUILD)
    message(STATUS "RELEASE BUILD MODE: Enforcing strict dependency checking. All required dependencies must be available.")
endif()

# ============================================================================
# REQUIRED DEPENDENCIES (core functionality)
# ============================================================================

# Use CMake's module finder so OPENSSL_ROOT_DIR takes precedence over unrelated
# OpenSSLConfig.cmake files found through a broad package prefix.
find_package(OpenSSL MODULE QUIET)

# If still not found, skip OpenSSL (not all features require it)
if(OpenSSL_FOUND)
    message(STATUS
        "OpenSSL found: version=${OPENSSL_VERSION}; "
        "include=${OPENSSL_INCLUDE_DIR}; "
        "ssl=${OPENSSL_SSL_LIBRARY}; "
        "crypto=${OPENSSL_CRYPTO_LIBRARY}; "
        "root=${OPENSSL_ROOT_DIR}"
    )
else()
    message(WARNING "OpenSSL not found - some features may be disabled")
endif()

message(STATUS "Preseed ZLIB_LIBRARY=${ZLIB_LIBRARY} ZLIB_INCLUDE_DIR=${ZLIB_INCLUDE_DIR}")
find_package(ZLIB QUIET)
if(NOT ZLIB_FOUND)
    find_package(ZLIB REQUIRED)
endif()

# Some package layouts expose only configuration-specific zlib variables. Keep
# the legacy aggregate variable usable by callers that do not inspect them.
if(NOT ZLIB_LIBRARY AND ZLIB_LIBRARY_RELEASE)
    set(ZLIB_LIBRARY "${ZLIB_LIBRARY_RELEASE}" CACHE FILEPATH
        "zlib library (normalized from release configuration)" FORCE)
endif()
if(ZLIB_LIBRARY AND (NOT ZLIB_LIBRARIES OR ZLIB_LIBRARIES MATCHES ".*-NOTFOUND.*"))
    set(ZLIB_LIBRARIES "${ZLIB_LIBRARY}")
endif()

# Normalize Windows vcpkg zlib paths: prefer the installed-tree export when available,
# but fall back to the package layout used by the current vcpkg package contents.
if(WIN32)
    set(_themis_zlib_root "${_themis_vcpkg_installed_root}/x64-windows")
    if(EXISTS "${_themis_zlib_root}/lib/zlib.lib")
        if(NOT ZLIB_LIBRARY OR NOT EXISTS "${ZLIB_LIBRARY}")
            set(ZLIB_LIBRARY "${_themis_zlib_root}/lib/zlib.lib" CACHE FILEPATH "zlib library (normalized from vcpkg)" FORCE)
        endif()
        if(NOT ZLIB_LIBRARY_RELEASE OR NOT EXISTS "${ZLIB_LIBRARY_RELEASE}")
            set(ZLIB_LIBRARY_RELEASE "${_themis_zlib_root}/lib/zlib.lib" CACHE FILEPATH "zlib release library (normalized from vcpkg)" FORCE)
        endif()
    elseif(_themis_vcpkg_package_zlib_root AND EXISTS "${_themis_vcpkg_package_zlib_root}")
        set(_themis_zlib_pkg "${_themis_vcpkg_package_zlib_root}")
        set(_themis_zlib_release_lib "")
        set(_themis_zlib_debug_lib "")
        if(EXISTS "${_themis_zlib_pkg}/lib/zlib.lib")
            set(_themis_zlib_release_lib "${_themis_zlib_pkg}/lib/zlib.lib")
        elseif(EXISTS "${_themis_zlib_pkg}/lib/z.lib")
            set(_themis_zlib_release_lib "${_themis_zlib_pkg}/lib/z.lib")
        endif()
        if(EXISTS "${_themis_zlib_pkg}/debug/lib/zlib.lib")
            set(_themis_zlib_debug_lib "${_themis_zlib_pkg}/debug/lib/zlib.lib")
        elseif(EXISTS "${_themis_zlib_pkg}/debug/lib/zd.lib")
            set(_themis_zlib_debug_lib "${_themis_zlib_pkg}/debug/lib/zd.lib")
        endif()
        if(_themis_zlib_release_lib)
            if(NOT ZLIB_LIBRARY OR NOT EXISTS "${ZLIB_LIBRARY}")
                set(ZLIB_LIBRARY "${_themis_zlib_release_lib}" CACHE FILEPATH "zlib library (normalized from vcpkg packages)" FORCE)
            endif()
            if(NOT ZLIB_LIBRARY_RELEASE OR NOT EXISTS "${ZLIB_LIBRARY_RELEASE}")
                set(ZLIB_LIBRARY_RELEASE "${_themis_zlib_release_lib}" CACHE FILEPATH "zlib release library (normalized from vcpkg packages)" FORCE)
            endif()
        endif()
        if(_themis_zlib_debug_lib AND (NOT ZLIB_LIBRARY_DEBUG OR NOT EXISTS "${ZLIB_LIBRARY_DEBUG}"))
            set(ZLIB_LIBRARY_DEBUG "${_themis_zlib_debug_lib}" CACHE FILEPATH "zlib debug library (normalized from vcpkg packages)" FORCE)
        endif()
    endif()
endif()
if(NOT ZLIB_LIBRARIES AND ZLIB_LIBRARY)
    set(ZLIB_LIBRARIES "${ZLIB_LIBRARY}")
endif()
message(STATUS "ZLIB found: ${ZLIB_VERSION} | ZLIB_LIBRARY=${ZLIB_LIBRARY} | ZLIB_LIBRARY_RELEASE=${ZLIB_LIBRARY_RELEASE}")

# Create ZLIB::ZLIB target if it doesn't exist (needed for RocksDB and CURL compatibility).
if(ZLIB_FOUND AND NOT TARGET ZLIB::ZLIB)
    add_library(ZLIB::ZLIB INTERFACE IMPORTED)
    set_target_properties(ZLIB::ZLIB PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${ZLIB_INCLUDE_DIR}"
        INTERFACE_LINK_LIBRARIES "${ZLIB_LIBRARIES}"
    )
    message(STATUS "Created ZLIB::ZLIB imported target")
endif()

# Some config-package targets exist without a link payload; repair those so
# shared-module link interfaces do not silently omit zlib.
if(ZLIB_FOUND AND TARGET ZLIB::ZLIB)
    get_target_property(_themis_zlib_link_libraries ZLIB::ZLIB INTERFACE_LINK_LIBRARIES)
    get_target_property(_themis_zlib_imported_location ZLIB::ZLIB IMPORTED_LOCATION)
    if((NOT _themis_zlib_link_libraries OR
        _themis_zlib_link_libraries MATCHES ".*-NOTFOUND.*") AND
       (NOT _themis_zlib_imported_location OR
        _themis_zlib_imported_location MATCHES ".*-NOTFOUND.*") AND
       ZLIB_LIBRARIES)
        set_target_properties(ZLIB::ZLIB PROPERTIES
            INTERFACE_LINK_LIBRARIES "${ZLIB_LIBRARIES}"
        )
    endif()
endif()

# zstd (compression codec) - must be found before RocksDB
find_package(zstd QUIET CONFIG)
if(zstd_FOUND)
    message(STATUS "zstd found - enabling Zstandard compression")
    # Create zstd::zstd alias for RocksDB compatibility
    if(TARGET zstd::libzstd_shared AND NOT TARGET zstd::zstd)
        add_library(zstd::zstd ALIAS zstd::libzstd_shared)
    elseif(TARGET zstd::libzstd_static AND NOT TARGET zstd::zstd)
        add_library(zstd::zstd ALIAS zstd::libzstd_static)
    endif()
else()
    # Try pkg-config as fallback
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(zstd QUIET IMPORTED_TARGET libzstd)
        if(zstd_FOUND)
            message(STATUS "zstd found via pkg-config")
            # Create imported target for compatibility when it was not
            # already preloaded for RocksDB detection.
            if(NOT TARGET zstd::zstd)
                add_library(zstd::zstd INTERFACE IMPORTED)
                set_target_properties(zstd::zstd PROPERTIES
                    INTERFACE_LINK_LIBRARIES PkgConfig::zstd
                )
            endif()
        else()
            message(STATUS "zstd not found - using fallback compression")
        endif()
    else()
        message(STATUS "zstd not found - using fallback compression")
    endif()
endif()

# System RocksDB CMake packages may refer to lz4::lz4 without discovering it.
find_package(lz4 CONFIG QUIET)
if(NOT TARGET lz4::lz4)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(THEMIS_LZ4 QUIET IMPORTED_TARGET GLOBAL liblz4)
        if(THEMIS_LZ4_FOUND)
            add_library(lz4::lz4 INTERFACE IMPORTED GLOBAL)
            set_target_properties(lz4::lz4 PROPERTIES
                INTERFACE_LINK_LIBRARIES PkgConfig::THEMIS_LZ4
            )
        endif()
    endif()
endif()

# RocksDB: Prefer CONFIG (vcpkg) and fallback to unofficial target if provided by vcpkg
option(THEMIS_ALLOW_MISSING_ROCKSDB
    "Allow CMake configure to continue without a detected RocksDB install (build of RocksDB-dependent targets may fail)."
    OFF
)
# Some system RocksDB package configs reference lz4::lz4 in their imported
# target interface. Resolve that dependency before loading the RocksDB config.
find_package(lz4 CONFIG QUIET)
if(NOT TARGET lz4::lz4)
    if(TARGET LZ4::lz4_shared)
        add_library(lz4::lz4 INTERFACE IMPORTED GLOBAL)
        set_property(TARGET lz4::lz4 PROPERTY
            INTERFACE_LINK_LIBRARIES LZ4::lz4_shared
        )
    elseif(TARGET LZ4::lz4_static)
        add_library(lz4::lz4 INTERFACE IMPORTED GLOBAL)
        set_property(TARGET lz4::lz4 PROPERTY
            INTERFACE_LINK_LIBRARIES LZ4::lz4_static
        )
    else()
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(_THEMIS_LZ4 QUIET IMPORTED_TARGET GLOBAL liblz4)
            if(_THEMIS_LZ4_FOUND)
                add_library(lz4::lz4 INTERFACE IMPORTED GLOBAL)
                set_property(TARGET lz4::lz4 PROPERTY
                    INTERFACE_LINK_LIBRARIES PkgConfig::_THEMIS_LZ4
                )
            endif()
        endif()
    endif()
endif()
find_package(RocksDB CONFIG QUIET)
if(RocksDB_FOUND)
   message(STATUS "RocksDB found via CONFIG")
   # Preserve the config-aware vcpkg target selection. vcpkg exports separate
   # IMPORTED_LOCATION_DEBUG/RELEASE entries for RocksDB, and overriding the
   # generic IMPORTED_LOCATION here causes Debug builds to link against the
   # Release library (rocksdb.lib instead of rocksdbd.lib), producing LNK2038
   # CRT and _ITERATOR_DEBUG_LEVEL mismatches on MSVC.
   if(NOT WIN32)
       find_library(_ROCKSDB_DYNAMIC NAMES librocksdb.so rocksdb.so)
       if(_ROCKSDB_DYNAMIC)
           message(STATUS "RocksDB CONFIG found, checking for dynamic library: ${_ROCKSDB_DYNAMIC}")
           if(TARGET RocksDB::rocksdb)
               set_target_properties(RocksDB::rocksdb PROPERTIES
                   IMPORTED_LOCATION "${_ROCKSDB_DYNAMIC}"
                   IMPORTED_NO_SONAME_RELEASE FALSE
               )
               message(STATUS "Updated RocksDB to use dynamic library: ${_ROCKSDB_DYNAMIC}")
           endif()
       endif()
   endif()
else()
   if(THEMIS_AUTO_BOOTSTRAP_DEPS)
       find_path(_themis_rocksdb_probe_include rocksdb/db.h HINTS ${_themis_vcpkg_hint_includes})
       if(NOT _themis_rocksdb_probe_include)
           themis_try_vcpkg_install("rocksdb")
       endif()
   endif()

   find_package(RocksDB CONFIG QUIET)
   if(RocksDB_FOUND)
       message(STATUS "RocksDB found via CONFIG after bootstrap retry")
   endif()

   if(NOT RocksDB_FOUND)
   # vcpkg often provides 'unofficial-rocksdb' with target 'unofficial::rocksdb'
   find_package(unofficial-rocksdb CONFIG QUIET)
   if(unofficial-rocksdb_FOUND)
       add_library(RocksDB::rocksdb ALIAS unofficial::rocksdb)
       message(STATUS "RocksDB found via vcpkg (unofficial)")
   else()
       # Try pkg-config as fallback (covers system-installed librocksdb-dev)
       find_package(PkgConfig QUIET)
       if(PkgConfig_FOUND)
           pkg_check_modules(RocksDB_PC QUIET rocksdb)
       endif()
       if(RocksDB_PC_FOUND)
           # Check if dynamic library exists
           find_library(_ROCKSDB_DYNAMIC NAMES librocksdb.so rocksdb.so PATHS ${RocksDB_PC_LIBRARY_DIRS} NO_DEFAULT_PATH)
            
           if(_ROCKSDB_DYNAMIC)
               # Use dynamic library explicitly
               message(STATUS "RocksDB found as dynamic library: ${_ROCKSDB_DYNAMIC}")
               add_library(RocksDB::rocksdb SHARED IMPORTED)
               set_target_properties(RocksDB::rocksdb PROPERTIES
                   IMPORTED_LOCATION "${_ROCKSDB_DYNAMIC}"
                   INTERFACE_INCLUDE_DIRECTORIES "${RocksDB_PC_INCLUDE_DIRS}"
               )
           else()
               # Try to find it manually if pkg-config didn't find the dynamic version
               find_library(_ROCKSDB_FALLBACK NAMES librocksdb.so rocksdb.so)
               if(_ROCKSDB_FALLBACK)
                   message(STATUS "RocksDB found at: ${_ROCKSDB_FALLBACK}")
                   add_library(RocksDB::rocksdb SHARED IMPORTED)
                   set_target_properties(RocksDB::rocksdb PROPERTIES
                       IMPORTED_LOCATION "${_ROCKSDB_FALLBACK}"
                       INTERFACE_INCLUDE_DIRECTORIES "${RocksDB_PC_INCLUDE_DIRS}"
                   )
               else()
                   # Fall back to interface library with pkg-config (for static linking if shared not available)
                   message(STATUS "RocksDB found via pkg-config: ${RocksDB_PC_LIBRARIES}")
                   add_library(RocksDB::rocksdb INTERFACE IMPORTED)
                   set_target_properties(RocksDB::rocksdb PROPERTIES
                       INTERFACE_INCLUDE_DIRECTORIES "${RocksDB_PC_INCLUDE_DIRS}"
                       INTERFACE_LINK_LIBRARIES     "${RocksDB_PC_LIBRARIES}"
                       INTERFACE_LINK_DIRECTORIES   "${RocksDB_PC_LIBRARY_DIRS}"
                   )
               endif()
           endif()
           set(RocksDB_FOUND TRUE)
           message(STATUS "RocksDB found via pkg-config: ${RocksDB_PC_VERSION}")
       else()
           # Final fallback for distro packages that do not ship a rocksdb.pc file.
           find_path(ROCKSDB_INCLUDE_DIR NAMES rocksdb/db.h HINTS ${_themis_vcpkg_hint_includes})
           find_library(ROCKSDB_LIBRARY NAMES rocksdb librocksdb HINTS ${_themis_vcpkg_hint_libs})
           if(ROCKSDB_INCLUDE_DIR AND ROCKSDB_LIBRARY)
               message(STATUS "RocksDB found via manual search: ${ROCKSDB_LIBRARY}")
               add_library(RocksDB::rocksdb UNKNOWN IMPORTED)
               set_target_properties(RocksDB::rocksdb PROPERTIES
                   IMPORTED_LOCATION "${ROCKSDB_LIBRARY}"
                   INTERFACE_INCLUDE_DIRECTORIES "${ROCKSDB_INCLUDE_DIR}"
               )
               set(RocksDB_FOUND TRUE)
           elseif(THEMIS_ALLOW_MISSING_ROCKSDB)
               message(WARNING
                   "RocksDB not found. Continuing configure because THEMIS_ALLOW_MISSING_ROCKSDB=ON. "
                   "Install via vcpkg (rocksdb) or system package librocksdb-dev before building "
                   "RocksDB-dependent targets."
               )
               if(NOT TARGET RocksDB::rocksdb)
                   add_library(RocksDB::rocksdb INTERFACE IMPORTED)
               endif()
               set(RocksDB_FOUND FALSE)
           else()
               get_property(_themis_vcpkg_lock_contention GLOBAL PROPERTY THEMIS_VCPKG_LOCK_CONTENTION)
               get_property(_themis_vcpkg_install_timeout GLOBAL PROPERTY THEMIS_VCPKG_INSTALL_TIMEOUT)
               if(_themis_vcpkg_lock_contention)
                   message(FATAL_ERROR
                       "RocksDB not found after auto-bootstrap attempt. vcpkg lock contention was detected during dependency install.\n"
                       "Resolve by stopping parallel vcpkg/cmake processes and rerunning configure.\n"
                       "Alternative: install manually via vcpkg (rocksdb) or system package librocksdb-dev.")
               elseif(_themis_vcpkg_install_timeout)
                   message(FATAL_ERROR
                       "RocksDB not found after auto-bootstrap attempt. vcpkg install timed out before completion.\n"
                       "Increase THEMIS_VCPKG_INSTALL_TIMEOUT_SEC (e.g. 1800) and rerun configure, or preinstall via vcpkg.")
               else()
                   message(FATAL_ERROR "RocksDB not found. Install via vcpkg (rocksdb) or system package librocksdb-dev.")
               endif()
           endif()
       endif()
   endif()
   endif()
endif()

# Define THEMIS_ROCKSDB_AVAILABLE for conditional compilation when RocksDB is available
if(RocksDB_FOUND)
    add_compile_definitions(THEMIS_ROCKSDB_AVAILABLE)
endif()

find_package(simdjson CONFIG)
if(simdjson_FOUND)
    message(STATUS "simdjson found")
else()
    message(WARNING "simdjson not found - some features may be disabled")
endif()

find_package(TBB CONFIG QUIET)
if(TBB_FOUND)
    message(STATUS "TBB found")
elseif(THEMIS_ENABLE_LLM)
    message(FATAL_ERROR
        "oneTBB is required when THEMIS_ENABLE_LLM=ON; install TBB or provide a CMake package")
else()
    message(STATUS "TBB not found; LLM is disabled, so the TBB dependency is not required")
endif()

# fmt: Try CONFIG first (vcpkg), fall back to MODULE/system and manual import.
find_package(fmt CONFIG QUIET)
if(NOT fmt_FOUND)
    if(THEMIS_AUTO_BOOTSTRAP_DEPS)
        themis_try_vcpkg_install("fmt")
        find_package(fmt CONFIG QUIET)
    endif()
endif()
if(NOT fmt_FOUND)
    find_package(fmt MODULE QUIET)
endif()
if(NOT fmt_FOUND)
    find_path(FMT_INCLUDE_DIR NAMES fmt/core.h HINTS ${_themis_vcpkg_hint_includes})
    find_library(FMT_LIBRARY NAMES fmt fmtd HINTS ${_themis_vcpkg_hint_libs})
    if(FMT_INCLUDE_DIR AND FMT_LIBRARY)
        add_library(fmt::fmt UNKNOWN IMPORTED)
        set_target_properties(fmt::fmt PROPERTIES
            IMPORTED_LOCATION "${FMT_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${FMT_INCLUDE_DIR}"
        )
        set(fmt_FOUND TRUE)
        message(STATUS "fmt found via manual vcpkg/system fallback: ${FMT_LIBRARY}")
    endif()
endif()
if(fmt_FOUND)
    message(STATUS "fmt found")
else()
    # fmt is a CRITICAL dependency - ALWAYS fail if not found
    get_property(_themis_vcpkg_lock_contention GLOBAL PROPERTY THEMIS_VCPKG_LOCK_CONTENTION)
    get_property(_themis_vcpkg_install_timeout GLOBAL PROPERTY THEMIS_VCPKG_INSTALL_TIMEOUT)
    if(_themis_vcpkg_lock_contention)
        message(FATAL_ERROR
            "fmt library not found. Auto-bootstrap detected vcpkg lock contention during dependency installation.\n"
            "Stop parallel vcpkg/cmake jobs and rerun configure.\n"
            "Manual fallback: vcpkg install fmt (or distro package manager).")
    elseif(_themis_vcpkg_install_timeout)
        message(FATAL_ERROR
            "fmt library not found. Auto-bootstrap timed out before vcpkg dependency installation completed.\n"
            "Increase THEMIS_VCPKG_INSTALL_TIMEOUT_SEC (e.g. 1800) and rerun configure, or preinstall via vcpkg.")
    else()
        message(FATAL_ERROR
            "fmt library not found. This is a critical dependency and cannot be skipped.\n"
            "  Auto-bootstrap hint: configure with -DTHEMIS_AUTO_BOOTSTRAP_DEPS=ON\n"
            "  - vcpkg: vcpkg install fmt\n"
            "  - Debian/Ubuntu: sudo apt-get install libfmt-dev\n"
            "  - Fedora/RHEL: sudo dnf install fmt-devel\n"
            "  - macOS: brew install fmt")
    endif()
endif()

# spdlog: Try CONFIG first (vcpkg), fall back to MODULE (system packages)
find_package(spdlog CONFIG QUIET)
if(NOT spdlog_FOUND)
    find_package(spdlog MODULE QUIET)
endif()
if(spdlog_FOUND)
    message(STATUS "spdlog found")
else()
    # spdlog is a CRITICAL dependency - ALWAYS fail if not found
    message(FATAL_ERROR 
        "spdlog library not found. This is a critical dependency and cannot be skipped. Install via:\n"
        "  - vcpkg: vcpkg install spdlog\n"
        "  - Debian/Ubuntu: sudo apt-get install libspdlog-dev\n"
        "  - Fedora/RHEL: sudo dnf install spdlog-devel\n"
        "  - macOS: brew install spdlog"
    )
endif()

# Disable spdlog compile-time format string checks for better compatibility with runtime format strings
if(spdlog_FOUND AND NOT MSVC)
    add_compile_definitions(SPDLOG_USE_SPDLOG_FMT_EXT=0)
    add_compile_definitions(SPDLOG_DISABLE_DEFAULT_LOGGER)
    add_compile_definitions(SPDLOG_NO_EXCEPTIONS)
    add_compile_definitions(SPDLOG_FMT_EXTERNAL)
    # Note: Do not use SPDLOG_USE_STD_FORMAT with fmt namespace - causes incompatibilities
endif()

find_package(nlohmann_json CONFIG QUIET)
if(NOT nlohmann_json_FOUND)
    find_package(nlohmann_json MODULE QUIET)
endif()
if(nlohmann_json_FOUND)
    message(STATUS "nlohmann_json found")
else()
    set(_themis_nlohmann_fallback "${CMAKE_CURRENT_SOURCE_DIR}/include/nlohmann/json.hpp")
    if(THEMIS_DIAGNOSTIC_MODE AND EXISTS "${_themis_nlohmann_fallback}")
        add_library(nlohmann_json::nlohmann_json INTERFACE IMPORTED)
        set_target_properties(nlohmann_json::nlohmann_json PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/include"
        )
        message(WARNING "nlohmann_json config not found; diagnostic fallback active at include/nlohmann/json.hpp")
    else()
        message(FATAL_ERROR 
            "nlohmann_json library not found. This is a required core dependency. Install via:\n"
            "  - vcpkg: vcpkg install nlohmann-json\n"
            "  - Debian/Ubuntu: sudo apt-get install nlohmann-json3-dev\n"
            "  - Fedora/RHEL: sudo dnf install nlohmann-json-devel\n"
            "  - macOS: brew install nlohmann-json"
        )
    endif()
endif()

# Boost: try CONFIG first (vcpkg), then fall back to MODULE (system packages)
## Prefer vcpkg-provided Boost CMake config to avoid ABI/version mismatches,
## but allow system package installations that expose Boost via FindBoost.cmake.
if(POLICY CMP0167)
    cmake_policy(SET CMP0167 NEW)
endif()

set(_themis_boost_mode "")
if(CMAKE_TOOLCHAIN_FILE)
    set(Boost_FOUND FALSE)
    find_package(Boost 1.70 CONFIG QUIET COMPONENTS filesystem)
    if(Boost_FOUND AND TARGET Boost::filesystem)
        set(_themis_boost_mode "CONFIG")
    endif()
endif()

if(NOT _themis_boost_mode)
    cmake_policy(PUSH)
    if(POLICY CMP0167)
        cmake_policy(SET CMP0167 OLD)
    endif()
    if(DEFINED Boost_NO_BOOST_CMAKE)
        set(_themis_boost_no_config_was_defined TRUE)
        set(_themis_saved_boost_no_config "${Boost_NO_BOOST_CMAKE}")
    else()
        set(_themis_boost_no_config_was_defined FALSE)
    endif()
    set(Boost_FOUND FALSE)
    set(Boost_NO_BOOST_CMAKE ON)
    find_package(Boost 1.70 MODULE QUIET COMPONENTS filesystem)
    if(_themis_boost_no_config_was_defined)
        set(Boost_NO_BOOST_CMAKE "${_themis_saved_boost_no_config}")
    else()
        unset(Boost_NO_BOOST_CMAKE)
    endif()
    cmake_policy(POP)
    if(Boost_FOUND AND TARGET Boost::filesystem)
        set(_themis_boost_mode "MODULE")
    endif()
endif()

if(_themis_boost_mode)
    set(_themis_boost_system_header_only FALSE)
    if(NOT TARGET Boost::headers AND TARGET Boost::boost)
        add_library(Boost::headers ALIAS Boost::boost)
    endif()
    # Boost.System has been header-only since Boost 1.69. Recent distro
    # packages therefore omit Boost::system even though Boost headers are valid.
    if(NOT TARGET Boost::system AND TARGET Boost::headers)
        add_library(Boost::system INTERFACE IMPORTED GLOBAL)
        set_property(TARGET Boost::system PROPERTY
            INTERFACE_LINK_LIBRARIES Boost::headers)
        set(_themis_boost_system_header_only TRUE)
    endif()

    if(_themis_boost_mode STREQUAL "CONFIG")
        message(STATUS "Boost found via CONFIG: ${Boost_VERSION} (Boost_DIR=${Boost_DIR})")
    else()
        message(STATUS "Boost found via MODULE: ${Boost_VERSION}")
    endif()
    if(_themis_boost_system_header_only)
        message(STATUS "Boost.System uses its header-only implementation")
    endif()
else()
    message(FATAL_ERROR "Boost (>=1.70) not found. Ensure vcpkg is installed and the triplet matches the build (VCPKG_TARGET_TRIPLET=${VCPKG_TARGET_TRIPLET}), or install system packages such as libboost-filesystem-dev and libboost-system-dev")
endif()

if(NOT TARGET Boost::system AND (TARGET Boost::headers OR TARGET Boost::boost))
    add_library(Boost::system INTERFACE IMPORTED GLOBAL)
    if(TARGET Boost::headers)
        set_property(TARGET Boost::system PROPERTY INTERFACE_LINK_LIBRARIES Boost::headers)
    else()
        set_property(TARGET Boost::system PROPERTY INTERFACE_LINK_LIBRARIES Boost::boost)
    endif()
endif()

find_package(Threads REQUIRED)
message(STATUS "Threads found")

find_package(OpenMP QUIET)
if(OpenMP_CXX_FOUND)
    message(STATUS "OpenMP found")
else()
    message(STATUS "OpenMP not found - parallel features will be disabled")
endif()

# Protobuf (required for gRPC and general serialization)
find_package(Protobuf CONFIG QUIET)
if(NOT Protobuf_FOUND)
    find_package(Protobuf QUIET)
endif()
if(Protobuf_FOUND)
    message(STATUS "Protobuf found: ${Protobuf_VERSION}")
else()
    message(WARNING "Protobuf not found - gRPC features will be disabled")
endif()

# gRPC (inter-shard communication)
# Priority: CONFIG, then pkg-config, then fallback
if(THEMIS_ENABLE_GRPC)
    find_package(gRPC QUIET CONFIG)
    if(NOT gRPC_FOUND)
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(gRPC QUIET grpc++ grpc)
            if(gRPC_FOUND)
                message(STATUS "gRPC found via pkg-config")
                # Create imported target so downstream CMake code (e.g. ModularBuild.cmake)
                # can use gRPC::grpc++ regardless of whether CONFIG or pkg-config found it.
                if(NOT TARGET gRPC::grpc++)
                    add_library(gRPC::grpc++ INTERFACE IMPORTED)
                    target_link_libraries(gRPC::grpc++ INTERFACE ${gRPC_LIBRARIES})
                    target_include_directories(gRPC::grpc++ INTERFACE ${gRPC_INCLUDE_DIRS})
                    if(gRPC_CFLAGS_OTHER)
                        target_compile_options(gRPC::grpc++ INTERFACE ${gRPC_CFLAGS_OTHER})
                    endif()
                endif()
            endif()
        endif()
    endif()
    
    if(NOT gRPC_FOUND)
        message(WARNING "gRPC not found - gRPC features will be disabled. Install grpc-devel or configure VCPKG_ROOT")
        set(THEMIS_ENABLE_GRPC OFF CACHE BOOL "Disabled due to missing gRPC" FORCE)
    else()
        message(STATUS "gRPC found")
    endif()
else()
    message(STATUS "gRPC support disabled (THEMIS_ENABLE_GRPC=OFF)")
endif()

# GTest (unit testing framework - required for tests)
if(THEMIS_BUILD_TESTS)
    find_package(GTest QUIET)
    if(GTest_FOUND)
        message(STATUS "GTest found - tests enabled")
        add_compile_definitions(THEMIS_HAS_GTEST=1)
    else()
        message(WARNING "GTest not found - tests will not be built")
        message(WARNING "Install with: vcpkg install gtest OR apt-get install libgtest-dev")
        set(THEMIS_BUILD_TESTS OFF CACHE BOOL "Build tests" FORCE)
    endif()
else()
    message(STATUS "Tests disabled (THEMIS_BUILD_TESTS=OFF)")
endif()

# Google Benchmark (performance testing - required for benchmarks)
if(THEMIS_BUILD_BENCHMARKS)
    find_package(benchmark QUIET CONFIG)
    if(benchmark_FOUND)
        message(STATUS "Google Benchmark found - benchmarks enabled")
        add_compile_definitions(THEMIS_HAS_BENCHMARK=1)
    else()
        message(WARNING "Google Benchmark not found - Google-Benchmark-dependent benchmarks will not be built")
        message(WARNING "Install with: vcpkg install benchmark OR apt-get install libbenchmark-dev")
        set(THEMIS_HAS_BENCHMARK OFF)
    endif()
else()
    message(STATUS "Benchmarks disabled (THEMIS_BUILD_BENCHMARKS=OFF)")
endif()

# Prometheus C++ Client (metrics - optional for LoRA framework)
find_package(prometheus-cpp QUIET CONFIG)
if(prometheus-cpp_FOUND)
    message(STATUS "Prometheus C++ client found - metrics enabled")
    add_compile_definitions(THEMIS_HAS_PROMETHEUS=1)
else()
    message(STATUS "Prometheus C++ client not found - metrics collection disabled")
    message(STATUS "Install with: vcpkg install prometheus-cpp (optional)")
    # Provide optional fallback targets so optional test/link declarations do not
    # fail configure when prometheus-cpp is not installed on CI runners.
    foreach(_prom_tgt core pull push util)
        if(NOT TARGET prometheus-cpp::${_prom_tgt})
            add_library(prometheus-cpp::${_prom_tgt} INTERFACE IMPORTED GLOBAL)
        endif()
    endforeach()
endif()

# ============================================================================
# OPTIONAL DEPENDENCIES (features)
# ============================================================================

# CURL (HTTP client, optional - some features disabled if missing)
# When found, defines THEMIS_HAS_CURL=1 globally.
# Consumer: src/process/fim_importer.cpp — FimImporter::makeCurlHttpFetchFn()
#           returns a real libcurl-backed HttpFetchFn when this flag is set.
#           Call importer.setHttpFetchFn(FimImporter::makeCurlHttpFetchFn()) at startup.
find_package(CURL QUIET MODULE)

if(CURL_FOUND)
    message(STATUS "CURL found - enabling HTTP client features")
    add_compile_definitions(THEMIS_HAS_CURL=1)
else()
    message(WARNING "CURL not found - some HTTP features will be disabled")
endif()

# cpp-httplib (built-in HTTP server)
find_package(httplib QUIET CONFIG)
if(TARGET httplib::httplib)
    get_target_property(_themis_httplib_imported httplib::httplib IMPORTED)
    if(_themis_httplib_imported)
        set_property(TARGET httplib::httplib PROPERTY IMPORTED_GLOBAL TRUE)
    endif()
endif()
if(NOT httplib_FOUND)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(HTTPLIB_PC QUIET cpp-httplib)
        if(HTTPLIB_PC_FOUND AND NOT TARGET httplib::httplib)
            add_library(httplib::httplib INTERFACE IMPORTED GLOBAL)
            set_target_properties(httplib::httplib PROPERTIES
                INTERFACE_INCLUDE_DIRECTORIES "${HTTPLIB_PC_INCLUDE_DIRS}"
                INTERFACE_LINK_LIBRARIES "${HTTPLIB_PC_LINK_LIBRARIES}"
            )
            if(HTTPLIB_PC_CFLAGS_OTHER)
                set_property(TARGET httplib::httplib APPEND PROPERTY
                    INTERFACE_COMPILE_OPTIONS "${HTTPLIB_PC_CFLAGS_OTHER}"
                )
            endif()
            if(HTTPLIB_PC_CFLAGS)
                foreach(_httplib_cflag IN LISTS HTTPLIB_PC_CFLAGS)
                    if(_httplib_cflag MATCHES "^-D(.+)$")
                        set_property(TARGET httplib::httplib APPEND PROPERTY
                            INTERFACE_COMPILE_DEFINITIONS "${CMAKE_MATCH_1}"
                        )
                    endif()
                endforeach()
            endif()
            set(httplib_FOUND TRUE)
        endif()
    endif()
endif()
if(httplib_FOUND AND NOT TARGET httplib::httplib)
    set(_themis_httplib_include_dirs "")
    foreach(_themis_httplib_inc_var IN ITEMS
        httplib_INCLUDE_DIRS
        httplib_INCLUDE_DIR
        HTTPLIB_INCLUDE_DIRS
        HTTPLIB_INCLUDE_DIR
    )
        if(DEFINED ${_themis_httplib_inc_var} AND NOT "${${_themis_httplib_inc_var}}" STREQUAL "")
            list(APPEND _themis_httplib_include_dirs "${${_themis_httplib_inc_var}}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _themis_httplib_include_dirs)

    set(_themis_httplib_link_libraries "")
    foreach(_themis_httplib_lib_var IN ITEMS
        httplib_LIBRARIES
        httplib_LIBRARY
        HTTPLIB_LIBRARIES
        HTTPLIB_LIBRARY
    )
        if(DEFINED ${_themis_httplib_lib_var} AND NOT "${${_themis_httplib_lib_var}}" STREQUAL "")
            list(APPEND _themis_httplib_link_libraries "${${_themis_httplib_lib_var}}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _themis_httplib_link_libraries)

    add_library(httplib::httplib INTERFACE IMPORTED GLOBAL)
    if(_themis_httplib_include_dirs)
        set_target_properties(httplib::httplib PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${_themis_httplib_include_dirs}"
        )
    endif()
    if(_themis_httplib_link_libraries)
        set_target_properties(httplib::httplib PROPERTIES
            INTERFACE_LINK_LIBRARIES "${_themis_httplib_link_libraries}"
        )
    endif()
endif()
if(NOT TARGET httplib::httplib)
    set(_themis_httplib_fallback_include "")
    set(_themis_httplib_triplet "")
    if(DEFINED VCPKG_TARGET_TRIPLET AND NOT "${VCPKG_TARGET_TRIPLET}" STREQUAL "")
        set(_themis_httplib_triplet "${VCPKG_TARGET_TRIPLET}")
    elseif(WIN32)
        set(_themis_httplib_triplet "x64-windows")
    else()
        set(_themis_httplib_triplet "x64-linux")
    endif()

    set(_themis_httplib_candidates
        "${_themis_vcpkg_installed_root}/${_themis_httplib_triplet}/include"
    )
    if(NOT DEFINED VCPKG_INSTALLED_DIR OR "${VCPKG_INSTALLED_DIR}" STREQUAL "")
        list(APPEND _themis_httplib_candidates
            "${_the_vcpkg_root}/installed/${_themis_httplib_triplet}/include"
            "${_the_vcpkg_root}/packages/cpp-httplib_${_themis_httplib_triplet}/include"
        )
    endif()

    foreach(_themis_httplib_inc_dir IN LISTS _themis_httplib_candidates)
        if(EXISTS "${_themis_httplib_inc_dir}/httplib.h")
            set(_themis_httplib_fallback_include "${_themis_httplib_inc_dir}")
            break()
        endif()
    endforeach()

    if(NOT "${_themis_httplib_fallback_include}" STREQUAL "")
        add_library(httplib::httplib INTERFACE IMPORTED GLOBAL)
        set_target_properties(httplib::httplib PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${_themis_httplib_fallback_include}"
        )
        set(httplib_FOUND TRUE)
        message(STATUS "cpp-httplib fallback include directory: ${_themis_httplib_fallback_include}")
    endif()
endif()
if(httplib_FOUND)
    message(STATUS "cpp-httplib found - enabling built-in HTTP server")
    add_compile_definitions(THEMIS_HAS_HTTPLIB=1)
else()
    message(WARNING "cpp-httplib not found - built-in HTTP server features may be limited")
    if(THEMIS_ENABLE_HTTP_SERVER)
        message(FATAL_ERROR
            "THEMIS_ENABLE_HTTP_SERVER is ON but cpp-httplib (httplib.h) was not found.\n"
            "Install cpp-httplib via vcpkg, system package manager, or set THEMIS_ENABLE_HTTP_SERVER=OFF.\n"
            "Searched paths:\n"
            "  \${VCPKG_INSTALLED_DIR}/\${VCPKG_TARGET_TRIPLET}/include\n"
        )
    endif()
endif()

# MessagePack (binary buffer protocol)
# Try msgpack (primary) then msgpack-cxx (alternate package name)
find_package(msgpack QUIET CONFIG)
if(NOT msgpack_FOUND)
    find_package(msgpack-cxx QUIET CONFIG)
endif()
if(msgpack_FOUND OR msgpack-cxx_FOUND)
    message(STATUS "MessagePack found - enabling binary buffer protocol")
    add_compile_definitions(THEMIS_HAS_MSGPACK=1)
else()
    message(STATUS "MessagePack not found - binary buffer protocol disabled")
endif()

# Kerberos/GSSAPI (enterprise SSO authentication - optional)
# Kerberos/GSSAPI - PERMANENTLY DISABLED on Windows
# Kerberos is not available on Windows and causes build issues.
# For Windows deployments, use alternative authentication (LDAP, OAuth2, SAML, etc.)
option(THEMIS_ENABLE_KERBEROS "Enable Kerberos/GSSAPI authentication support if available" ON)
if(THEMIS_ENABLE_KERBEROS AND NOT WIN32)  # Kerberos not supported on Windows
    # Try to find Kerberos using pkg-config first (most reliable on Unix)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(KRB5 QUIET krb5 krb5-gssapi)
        if(KRB5_FOUND)
            message(STATUS "Kerberos found via pkg-config")
            add_compile_definitions(THEMIS_HAS_KERBEROS=1)
            
            # Create imported target for compatibility
            if(NOT TARGET KRB5::krb5)
                add_library(KRB5::krb5 INTERFACE IMPORTED)
                set_target_properties(KRB5::krb5 PROPERTIES
                    INTERFACE_INCLUDE_DIRECTORIES "${KRB5_INCLUDE_DIRS}"
                    INTERFACE_LINK_LIBRARIES "${KRB5_LIBRARIES}"
                )
            endif()
            
            if(NOT TARGET KRB5::gssapi)
                add_library(KRB5::gssapi INTERFACE IMPORTED)
                set_target_properties(KRB5::gssapi PROPERTIES
                    INTERFACE_INCLUDE_DIRECTORIES "${KRB5_INCLUDE_DIRS}"
                    INTERFACE_LINK_LIBRARIES "${KRB5_LIBRARIES}"
                )
            endif()
        endif()
    endif()
    
    # If pkg-config didn't work, try FindKerberos module
    if(NOT KRB5_FOUND)
        find_package(Kerberos QUIET)
        if(Kerberos_FOUND)
            message(STATUS "Kerberos found via FindKerberos")
            add_compile_definitions(THEMIS_HAS_KERBEROS=1)
            
            # Create aliases for consistency
            if(NOT TARGET KRB5::krb5)
                add_library(KRB5::krb5 ALIAS Kerberos::Kerberos)
            endif()
            if(NOT TARGET KRB5::gssapi)
                add_library(KRB5::gssapi ALIAS Kerberos::Kerberos)
            endif()
        endif()
    endif()
    
    if(NOT KRB5_FOUND AND NOT Kerberos_FOUND)
        message(WARNING "Kerberos not found - enterprise SSO authentication disabled")
        message(STATUS "Install with: apt-get install libkrb5-dev (Ubuntu/Debian)")
        message(STATUS "            : yum install krb5-devel (RHEL/CentOS)")
        message(STATUS "            : brew install krb5 (macOS)")
        set(THEMIS_ENABLE_KERBEROS OFF)
    else()
        # Kerberos was found - already ON from option()
        message(STATUS "Kerberos/GSSAPI authentication enabled")
    endif()
else()
    message(STATUS "Kerberos support disabled (THEMIS_ENABLE_KERBEROS=OFF or Windows platform)")
endif()

# LDAP / Active Directory direct-bind authentication (optional)
option(THEMIS_ENABLE_LDAP "Enable LDAP/Active Directory direct-bind authentication" ON)
if(THEMIS_ENABLE_LDAP)
    if(WIN32)
        # WinLDAP (wldap32) is part of the Windows SDK — always available
        message(STATUS "LDAP support: using built-in WinLDAP (wldap32)")
        add_compile_definitions(THEMIS_HAS_LDAP=1)
        set(THEMIS_LDAP_LIBRARIES wldap32)
        set(THEMIS_LDAP_FOUND TRUE)
    elseif(APPLE)
        # On macOS, Apple's system libldap.dylib is a deprecated stub that does
        # not provide OpenLDAP symbols (ldap_initialize, ldap_start_tls_s,
        # ldap_unbind_ext_s, etc.) for arm64.  Searching default system paths
        # would find the stub and set THEMIS_HAS_LDAP=1, causing the LDAP code
        # to be compiled with OpenLDAP function calls that the linker cannot
        # resolve.  Instead, require Homebrew openldap explicitly.
        find_library(LDAP_LIB NAMES ldap
            HINTS /opt/homebrew/lib /usr/local/lib
                  /opt/homebrew/opt/openldap/lib
                  /usr/local/opt/openldap/lib
            NO_DEFAULT_PATH
            DOC "Homebrew OpenLDAP library (macOS)")
        find_library(LBER_LIB NAMES lber
            HINTS /opt/homebrew/lib /usr/local/lib
                  /opt/homebrew/opt/openldap/lib
                  /usr/local/opt/openldap/lib
            NO_DEFAULT_PATH
            DOC "Homebrew OpenLDAP BER library (macOS)")
        find_path(LDAP_INCLUDE_DIR NAMES ldap.h
            HINTS /opt/homebrew/include /usr/local/include
            /opt/homebrew/opt/openldap/include
            /usr/local/opt/openldap/include
            NO_DEFAULT_PATH)
        if(LDAP_LIB AND LDAP_INCLUDE_DIR)
            message(STATUS "Homebrew OpenLDAP found: ${LDAP_LIB}")
            add_compile_definitions(THEMIS_HAS_LDAP=1)
            set(THEMIS_LDAP_LIBRARIES ${LDAP_LIB})
            if(LBER_LIB)
                list(APPEND THEMIS_LDAP_LIBRARIES ${LBER_LIB})
            endif()
            set(THEMIS_LDAP_INCLUDE_DIRS ${LDAP_INCLUDE_DIR})
            set(THEMIS_LDAP_FOUND TRUE)
        else()
            message(STATUS
                "Homebrew OpenLDAP not found on macOS - LDAP/AD direct-bind "
                "authentication will be compiled as a no-op stub.  "
                "Install with: brew install openldap")
            set(THEMIS_LDAP_FOUND FALSE)
        endif()
    else()
        # Unix: try pkg-config first, then a plain find
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(LDAP QUIET ldap lber)
        endif()
        if(LDAP_FOUND)
            message(STATUS "OpenLDAP found via pkg-config")
            add_compile_definitions(THEMIS_HAS_LDAP=1)
            set(THEMIS_LDAP_LIBRARIES ${LDAP_LIBRARIES})
            set(THEMIS_LDAP_INCLUDE_DIRS ${LDAP_INCLUDE_DIRS})
            set(THEMIS_LDAP_FOUND TRUE)
        else()
            find_library(LDAP_LIB     NAMES ldap  DOC "OpenLDAP library")
            find_library(LBER_LIB     NAMES lber  DOC "OpenLDAP BER library")
            find_path(LDAP_INCLUDE_DIR NAMES ldap.h
                HINTS /usr/include /usr/local/include /usr/include/openldap)
            if(LDAP_LIB AND LDAP_INCLUDE_DIR)
                message(STATUS "OpenLDAP found: ${LDAP_LIB}")
                add_compile_definitions(THEMIS_HAS_LDAP=1)
                set(THEMIS_LDAP_LIBRARIES ${LDAP_LIB})
                if(LBER_LIB)
                    list(APPEND THEMIS_LDAP_LIBRARIES ${LBER_LIB})
                endif()
                set(THEMIS_LDAP_INCLUDE_DIRS ${LDAP_INCLUDE_DIR})
                set(THEMIS_LDAP_FOUND TRUE)
            else()
                message(WARNING
                    "OpenLDAP not found - LDAP/AD direct-bind authentication will be "
                    "compiled as a no-op stub.  "
                    "Install with: apt-get install libldap-dev (Debian/Ubuntu) "
                    "or yum install openldap-devel (RHEL/CentOS)")
                set(THEMIS_LDAP_FOUND FALSE)
            endif()
        endif()
    endif()
else()
    message(STATUS "LDAP support disabled (THEMIS_ENABLE_LDAP=OFF)")
    set(THEMIS_LDAP_FOUND FALSE)
endif()

# ONNX Runtime (ML model inference)
# Guard repeated CONFIG loads: onnxruntimeConfig.cmake defines
# safeint_interface without existence checks.
if(NOT onnxruntime_FOUND AND NOT TARGET onnxruntime::onnxruntime AND NOT TARGET safeint_interface)
    find_package(onnxruntime QUIET CONFIG)
endif()
if(onnxruntime_FOUND OR TARGET onnxruntime::onnxruntime)
    message(STATUS "ONNX Runtime found - enabling ONNX model serving backend")
    add_compile_definitions(THEMIS_HAS_ONNX=1)
else()
    message(STATUS "ONNX Runtime not found - ONNX serving backend disabled "
                   "(install via vcpkg: onnxruntime)")
endif()

# TensorFlow Serving REST client (requires libcurl)
# Enable explicitly with -DTHEMIS_ENABLE_TF_SERVING=ON
option(THEMIS_ENABLE_TF_SERVING "Enable TensorFlow Serving REST API backend" OFF)
if(THEMIS_ENABLE_TF_SERVING)
    if(CURL_FOUND)
        message(STATUS "TF Serving backend enabled (libcurl available)")
        add_compile_definitions(THEMIS_HAS_TF_SERVING=1)
    else()
        message(WARNING "TF Serving requested but libcurl not found - backend disabled")
    endif()
endif()

# Arrow + Parquet (Parquet export support)
find_package(Arrow QUIET CONFIG)
find_package(Parquet QUIET CONFIG)
find_package(ArrowFlight QUIET CONFIG)

if(Arrow_FOUND)
    message(STATUS "Arrow found - enabling Parquet export")
    add_compile_definitions(THEMIS_HAS_ARROW=1)
    if(Parquet_FOUND)
        add_compile_definitions(THEMIS_HAS_PARQUET=1)
    endif()
    if(ArrowFlight_FOUND OR TARGET Arrow::arrow_flight_shared OR TARGET Arrow::arrow_flight_static)
        message(STATUS "Arrow Flight found - enabling native Arrow Flight RPC transport")
        add_compile_definitions(THEMIS_HAS_ARROW_FLIGHT=1)
    else()
        message(STATUS "Arrow Flight not found - using in-process transport only")
    endif()
else()
    message(STATUS "Arrow not found - Parquet export and native Arrow Flight disabled")
endif()

# YAML (configuration parsing)
find_package(yaml-cpp QUIET CONFIG)
if(yaml-cpp_FOUND)
    message(STATUS "yaml-cpp found")
else()
    message(WARNING "yaml-cpp not found - configuration features may be limited")
endif()

# (zstd is handled earlier, before RocksDB)

# FFmpeg (video processing and audio conversion - optional for content/voice plugins)
# When found, defines THEMIS_HAS_FFMPEG=1 globally.
# Consumer: src/voice/voice_assistant.cpp — VoiceAssistant::makeFFmpegAudioConvertFn()
#           returns a real libavformat/libavcodec AudioConvertFn when this flag is set.
#           Call assistant.setAudioConvertFn(VoiceAssistant::makeFFmpegAudioConvertFn()) at startup.
find_package(PkgConfig QUIET)
set(FFMPEG_FOUND FALSE)

if(PkgConfig_FOUND)
    pkg_check_modules(FFMPEG QUIET 
        libavformat 
        libavcodec 
        libswscale 
        libavutil
    )
endif()

# Fallback for vcpkg/Windows: Check if FFmpeg libraries exist
if(NOT FFMPEG_FOUND)
    find_library(AVFORMAT_LIB NAMES avformat HINTS ${CMAKE_PREFIX_PATH}/lib)
    find_library(AVCODEC_LIB NAMES avcodec HINTS ${CMAKE_PREFIX_PATH}/lib)
    find_library(SWSCALE_LIB NAMES swscale HINTS ${CMAKE_PREFIX_PATH}/lib)
    find_library(AVUTIL_LIB NAMES avutil HINTS ${CMAKE_PREFIX_PATH}/lib)
    
    if(AVFORMAT_LIB AND AVCODEC_LIB AND SWSCALE_LIB AND AVUTIL_LIB)
        set(FFMPEG_FOUND TRUE)
        message(STATUS "FFmpeg found via vcpkg - enabling real video processing")
        add_compile_definitions(THEMIS_HAS_FFMPEG=1)
    endif()
endif()

if(FFMPEG_FOUND)
    # Create imported targets for FFmpeg libraries
    if(NOT TARGET FFmpeg::avformat)
        add_library(FFmpeg::avformat INTERFACE IMPORTED)
        if(PkgConfig_FOUND AND FFMPEG_INCLUDE_DIRS)
            set_target_properties(FFmpeg::avformat PROPERTIES
                INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIRS}"
                INTERFACE_LINK_LIBRARIES "${FFMPEG_LIBRARIES}"
            )
        else()
            # vcpkg/Windows: Use direct library paths
            set_target_properties(FFmpeg::avformat PROPERTIES
                INTERFACE_LINK_LIBRARIES "${AVFORMAT_LIB};${AVCODEC_LIB};${SWSCALE_LIB};${AVUTIL_LIB}"
            )
        endif()
    endif()
else()
    message(STATUS "FFmpeg not found - video processor will use simulation mode")
    if(WIN32)
        message(STATUS "Install with: vcpkg install ffmpeg:x64-windows")
    else()
        message(STATUS "Install with: apt-get install libavformat-dev libavcodec-dev libswscale-dev libavutil-dev")
    endif()
endif()


# HNSW library (vector indexing)
find_package(hnswlib QUIET CONFIG)
if(THEMIS_ENABLE_HNSW)
    if(THEMIS_ENABLE_GPU)
        message(FATAL_ERROR "THEMIS_ENABLE_HNSW is incompatible with THEMIS_ENABLE_GPU=ON")
    elseif(NOT hnswlib_FOUND)
        message(FATAL_ERROR
            "THEMIS_ENABLE_HNSW is ON but hnswlib was not found. "
            "Ensure the vcpkg manifest feature 'hnsw' is enabled.")
    else()
        message(STATUS "hnswlib found - enabling HNSW vector search")
    endif()
elseif(THEMIS_ENABLE_GPU)
    message(STATUS "GPU enabled - using GPU vector search, HNSW optional")
else()
    message(STATUS "HNSW disabled; set THEMIS_ENABLE_HNSW=ON to enable the CPU backend")
endif()

# mimalloc (fast memory allocator, optional)
if(THEMIS_ENABLE_MIMALLOC)
    find_package(mimalloc QUIET CONFIG)
    if(mimalloc_FOUND)
        message(STATUS "mimalloc found - enabling high-performance memory allocation")
        add_compile_definitions(THEMIS_HAS_MIMALLOC=1)
    else()
        message(WARNING "THEMIS_ENABLE_MIMALLOC=ON but mimalloc not found - falling back to the default allocator")
        set(THEMIS_ENABLE_MIMALLOC OFF CACHE BOOL "Enable mimalloc" FORCE)
    endif()
endif()

# jemalloc (alternative memory allocator, Linux/Mac only, best fragmentation resistance)
if(THEMIS_ENABLE_JEMALLOC)
    if(NOT WIN32)
        find_package(jemalloc QUIET CONFIG)
        if(NOT jemalloc_FOUND)
            find_package(PkgConfig QUIET)
            if(PkgConfig_FOUND)
                pkg_check_modules(jemalloc QUIET jemalloc)
            endif()
        endif()
        if(jemalloc_FOUND OR jemalloc_LIBRARIES)
            message(STATUS "jemalloc found - enabling jemalloc allocator")
            add_compile_definitions(THEMIS_HAS_JEMALLOC=1)
        else()
            message(FATAL_ERROR "THEMIS_ENABLE_JEMALLOC=ON but jemalloc not found. Install: vcpkg install jemalloc OR apt install libjemalloc-dev")
        endif()
    endif()
endif()

# OpenTelemetry (distributed tracing and observability)
if(THEMIS_ENABLE_TRACING)
    find_package(opentelemetry-cpp REQUIRED CONFIG)
    message(STATUS "OpenTelemetry-cpp found - enabling distributed tracing")
    add_compile_definitions(THEMIS_ENABLE_TRACING=1)
endif()

# ============================================================================
# PROTOCOL-SPECIFIC DEPENDENCIES
# ============================================================================

# HTTP/2 support
if(THEMIS_ENABLE_HTTP2)
    find_package(nghttp2 QUIET)
    if(nghttp2_FOUND)
        message(STATUS "nghttp2 found - enabling HTTP/2 support")
        add_compile_definitions(THEMIS_ENABLE_HTTP2=1)
    else()
        message(FATAL_ERROR "THEMIS_ENABLE_HTTP2=ON but nghttp2 not found")
    endif()
endif()

# HTTP/3 support
if(THEMIS_ENABLE_HTTP3)
    find_package(nghttp3 QUIET)
    find_package(ngtcp2 QUIET)
    if(nghttp3_FOUND AND ngtcp2_FOUND)
        message(STATUS "nghttp3 + ngtcp2 found - enabling HTTP/3 support")
        add_compile_definitions(THEMIS_ENABLE_HTTP3=1)
    else()
        message(FATAL_ERROR "THEMIS_ENABLE_HTTP3=ON but nghttp3 or ngtcp2 not found")
    endif()
endif()

# ============================================================================
# Redis – distributed cache coordination (optional, via hiredis)
# ============================================================================
option(THEMIS_ENABLE_REDIS "Enable Redis-compatible distributed cache coordination (hiredis)" OFF)
if(THEMIS_ENABLE_REDIS)
    find_package(hiredis CONFIG QUIET)
    if(hiredis_FOUND)
        message(STATUS "hiredis found – enabling Redis distributed cache coordination")
        add_compile_definitions(THEMIS_ENABLE_REDIS=1)
    else()
        message(WARNING "THEMIS_ENABLE_REDIS=ON but hiredis not found – Redis transport disabled")
        set(THEMIS_ENABLE_REDIS OFF CACHE BOOL "Disabled: hiredis not found" FORCE)
    endif()
else()
    message(STATUS "Redis distributed cache coordination disabled (THEMIS_ENABLE_REDIS=OFF)")
endif()

# ============================================================================
# HARDWARE ACCELERATION DEPENDENCIES
# ============================================================================

# CUDA (GPU acceleration)
# GPU acceleration support (FAISS for vector search)
option(THEMIS_REQUIRE_FAISS "Require a real FAISS package for ANN-enabled builds" OFF)
if(THEMIS_REQUIRE_FAISS AND NOT THEMIS_ENABLE_GPU)
    message(FATAL_ERROR "THEMIS_REQUIRE_FAISS=ON requires THEMIS_ENABLE_GPU=ON; Vulkan remains the primary GPU implementation")
endif()
if(THEMIS_ENABLE_GPU)
    # FAISS is always required for GPU vector search (CPU or CUDA backend)
    find_package(faiss QUIET)
    if(faiss_FOUND)
        message(STATUS "FAISS found - enabling GPU-accelerated vector search")
        add_compile_definitions(THEMIS_HAS_FAISS=1)
    elseif(THEMIS_REQUIRE_FAISS)
        message(FATAL_ERROR "THEMIS_REQUIRE_FAISS=ON but the FAISS package was not found")
    else()
        message(WARNING "FAISS not found - GPU vector search will be limited")
    endif()
endif()

if(THEMIS_ENABLE_CUDA)
    find_package(CUDA QUIET)
    find_package(CUDAToolkit QUIET)
    if(CUDA_FOUND AND CUDAToolkit_FOUND)
        message(STATUS "CUDA Toolkit found: ${CUDAToolkit_VERSION}")
        add_compile_definitions(THEMIS_ENABLE_CUDA=1)
    else()
        message(WARNING "THEMIS_ENABLE_CUDA=ON but CUDA toolkit components were not found. Disabling CUDA backend.")
        set(THEMIS_ENABLE_CUDA OFF CACHE BOOL "CUDA disabled: toolkit not found" FORCE)
    endif()
endif()

if(THEMIS_ENABLE_CUDA)
    
    # Optional: FAISS for GPU-accelerated vector search
    find_package(faiss QUIET)
    if(faiss_FOUND)
        message(STATUS "FAISS found - enabling GPU vector search")
        add_compile_definitions(THEMIS_HAS_FAISS=1)
    else()
        message(STATUS "FAISS not found - using CuBLAS for vector operations")
    endif()

    if(THEMIS_ENABLE_CUVS)
        find_package(raft QUIET)
        if(raft_FOUND)
            message(STATUS "RAFT found - enabling CUDA/cuVS ANN dispatch path")
            add_compile_definitions(THEMIS_ENABLE_CUVS=1)
        else()
            message(WARNING "THEMIS_ENABLE_CUVS=ON but RAFT was not found. Disabling cuVS gate and keeping CPU fallback.")
            set(THEMIS_ENABLE_CUVS OFF CACHE BOOL "cuVS gate disabled: RAFT not found" FORCE)
        endif()
    endif()
    
    # Optional: NCCL for multi-GPU communication (v2.5+)
    if(THEMIS_ENABLE_NCCL)
        find_library(NCCL_LIBRARIES nccl)
        find_path(NCCL_INCLUDE_DIRS nccl.h)
        if(NCCL_LIBRARIES AND NCCL_INCLUDE_DIRS)
            message(STATUS "NCCL found - enabling multi-GPU vector indexing")
            add_compile_definitions(THEMIS_ENABLE_NCCL=1)
            # Export for use in targets
            set(NCCL_FOUND TRUE)
        else()
            message(WARNING "NCCL not found - multi-GPU features will be limited")
            set(THEMIS_ENABLE_NCCL OFF CACHE BOOL "NCCL not available" FORCE)
            set(NCCL_FOUND FALSE)
        endif()
    endif()
endif()

# HIP (AMD GPU acceleration) - optional alternative to CUDA
if(THEMIS_ENABLE_HIP)
    find_package(HIP QUIET)
    if(HIP_FOUND)
        message(STATUS "HIP found - enabling AMD GPU support")
        add_compile_definitions(THEMIS_ENABLE_HIP=1)
    else()
        message(WARNING "THEMIS_ENABLE_HIP=ON but HIP/ROCm was not found. Disabling HIP backend.")
        set(THEMIS_ENABLE_HIP OFF CACHE BOOL "HIP disabled: toolkit not found" FORCE)
    endif()
endif()

if(THEMIS_ENABLE_HIP)
    
    # Optional: RCCL for multi-GPU communication on AMD (v2.5+)
    if(THEMIS_ENABLE_RCCL)
        find_library(RCCL_LIBRARIES rccl PATHS /opt/rocm/lib)
        find_path(RCCL_INCLUDE_DIRS rccl/rccl.h PATHS /opt/rocm/include)
        if(RCCL_LIBRARIES AND RCCL_INCLUDE_DIRS)
            message(STATUS "RCCL found - enabling multi-GPU vector indexing (AMD)")
            add_compile_definitions(THEMIS_ENABLE_RCCL=1)
            # Export for use in targets
            set(RCCL_FOUND TRUE)
        else()
            message(WARNING "RCCL not found - multi-GPU features will be limited (AMD)")
            set(THEMIS_ENABLE_RCCL OFF CACHE BOOL "RCCL not available" FORCE)
            set(RCCL_FOUND FALSE)
        endif()
    endif()
endif()

if(THEMIS_ENABLE_VULKAN)
    find_package(Vulkan QUIET)
    if(NOT Vulkan_FOUND)
        message(WARNING "THEMIS_ENABLE_VULKAN=ON but Vulkan SDK was not found. Disabling Vulkan backend.")
        set(THEMIS_ENABLE_VULKAN OFF CACHE BOOL "Vulkan disabled: SDK not found" FORCE)
    endif()
endif()

# ============================================================================
# LLM DEPENDENCIES
# ============================================================================

if(THEMIS_ENABLE_LLM)
    # Ensure C language is enabled so OpenMP::OpenMP_C target exists
    enable_language(C)
    # Try to find OpenMP - optional for LLM support (llama.cpp can work without it with reduced parallelism)
    find_package(OpenMP QUIET)
    if(OpenMP_FOUND)
        message(STATUS "OpenMP found for LLM support")
    else()
        message(STATUS "OpenMP not found - llama.cpp will use single-threaded inference")
        set(GGML_OPENMP OFF CACHE BOOL "Disable unavailable OpenMP backend in llama.cpp" FORCE)
    endif()
    
    # =========================================================================
    # LLAMA.CPP INTEGRATION WITH DEPENDENCY PINNING
    # =========================================================================
    # The gitlink is the only revision pin; updates arrive through reviewed PRs.
    include("${CMAKE_CURRENT_LIST_DIR}/LlamaCppSubmodule.cmake")
    themis_validate_llama_submodule("${PROJECT_SOURCE_DIR}/llama.cpp" _THEMIS_LLAMA_CPP_COMMIT)
    
    # Configure llama.cpp build options before adding the submodule.
    set(LLAMA_BUILD_APP OFF CACHE BOOL "Build llama app" FORCE)
    set(LLAMA_BUILD_TESTS OFF CACHE BOOL "Build llama tests" FORCE)
    set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "Build llama examples" FORCE)
    set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "Build llama tools" FORCE)
    set(LLAMA_BUILD_COMMON OFF CACHE BOOL "Build llama common utils" FORCE)
    set(GGML_CPU_REPACK OFF CACHE BOOL "Preserve base tensor layouts for native LoRA training" FORCE)
    set(LLAMA_BUILD_SERVER OFF CACHE BOOL "Build llama server" FORCE)
    set(LLAMA_INSTALL OFF CACHE BOOL "Install llama" FORCE)

    # Keep llama.cpp backend options aligned with Themis GPU toggles.
    # Both LLAMA_* and GGML_* are set for compatibility across llama.cpp revisions.
    if(THEMIS_ENABLE_VULKAN)
        set(LLAMA_VULKAN ON CACHE BOOL "Enable Vulkan backend in llama.cpp" FORCE)
        set(GGML_VULKAN ON CACHE BOOL "Enable Vulkan backend in ggml" FORCE)

        # ggml-vulkan requires glslc at configure time. In local vcpkg setups,
        # the executable is provided by shaderc under installed/tools.
        if(DEFINED VCPKG_HOST_TRIPLET)
            set(_themis_glslc_candidate
                "${_themis_vcpkg_installed_root}/${VCPKG_HOST_TRIPLET}/tools/shaderc/glslc${CMAKE_EXECUTABLE_SUFFIX}")
            if(EXISTS "${_themis_glslc_candidate}")
                set(Vulkan_GLSLC_EXECUTABLE "${_themis_glslc_candidate}" CACHE FILEPATH
                    "Path to glslc executable for Vulkan shader compilation" FORCE)
                message(STATUS "llama.cpp backend: using glslc from vcpkg shaderc (${Vulkan_GLSLC_EXECUTABLE})")
            endif()
            unset(_themis_glslc_candidate)
        endif()

        message(STATUS "llama.cpp backend: Vulkan ENABLED")
    else()
        set(LLAMA_VULKAN OFF CACHE BOOL "Enable Vulkan backend in llama.cpp" FORCE)
        set(GGML_VULKAN OFF CACHE BOOL "Enable Vulkan backend in ggml" FORCE)
    endif()
    
    # =========================================================================
    # MSVC C++20 char8_t COMPATIBILITY FIX (PR #LLAMA-CPP-MSVC)
    # =========================================================================
    # llama-chat.cpp uses u8"..." literals which MSVC C++20 strictly differentiates
    # from const char*. We need to add compiler flags to handle this.
    if(MSVC)
        # Suppress char8_t strict checking and allow implicit conversions
        set(LLAMA_CXXFLAGS "/permissive- /Zc:char8_t-")
        set(CMAKE_CXX_FLAGS_INIT "${CMAKE_CXX_FLAGS_INIT} ${LLAMA_CXXFLAGS}")
        message(STATUS "llama.cpp: Applied MSVC char8_t compatibility flags")
    endif()
    
    # =========================================================================
    # PERFORMANCE OPTIMIZATIONS - PR #1022 CRITICAL FIXES
    # =========================================================================
    # Flash Attention: +15-25% performance improvement
    # Continuous Batching: +8x throughput for parallel requests
    
    if(CMAKE_BUILD_TYPE MATCHES "Release|RelWithDebInfo")
        # Enable Flash Attention for Release builds (15-25% performance gain)
        set(LLAMA_FLASH_ATTN ON CACHE BOOL "Enable Flash Attention optimization" FORCE)
        message(STATUS "Flash Attention: ENABLED (Release build)")
    else()
        # Optional for Debug builds to maintain debuggability
        set(LLAMA_FLASH_ATTN OFF CACHE BOOL "Enable Flash Attention optimization" FORCE)
        message(STATUS "Flash Attention: DISABLED (Debug build)")
    endif()
    
    # Enable Continuous Batching for all builds (8x throughput improvement)
    set(LLAMA_CONTINUOUS_BATCHING ON CACHE BOOL "Enable continuous batching" FORCE)
    message(STATUS "Continuous Batching: ENABLED (+8x throughput)")
    
    add_subdirectory("${PROJECT_SOURCE_DIR}/llama.cpp" "${CMAKE_BINARY_DIR}/llama_cpp")

    # gguf.cpp lacks a direct errno include under LLVM libc++; keep the
    # workaround private to ggml-base C++ sources, not C sources or consumers.
    if(APPLE AND TARGET ggml-base)
        target_compile_options(ggml-base PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-include;cerrno>")
    endif()

    # The pinned ggml-metal.cpp uses std::unique_ptr without including <memory>.
    # Do not rely on transitive libc++ includes or affect C/Objective-C sources.
    if(APPLE AND TARGET ggml-metal)
        target_compile_options(ggml-metal PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-include;memory>")
    endif()

    # Homebrew Clang diagnoses fixed-underlying-type enum declarations in the
    # Xcode 15.4 Accelerate SDK headers included by ggml-cpu/ggml-blas C++ sources.
    # Probe the positive diagnostic form so unknown warning groups cannot pass
    # silently, then demote only this diagnostic; retain all other -Werror checks.
    if(APPLE AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND
       (TARGET ggml-cpu OR TARGET ggml-blas))
        include(CheckCXXCompilerFlag)
        check_cxx_compiler_flag("-Werror=elaborated-enum-base" _THEMIS_HAVE_ELABORATED_ENUM_BASE)
        if(_THEMIS_HAVE_ELABORATED_ENUM_BASE)
            foreach(_themis_accelerate_target IN ITEMS ggml-cpu ggml-blas)
                if(TARGET ${_themis_accelerate_target})
                    target_compile_options(${_themis_accelerate_target} PRIVATE
                        "$<$<COMPILE_LANGUAGE:CXX>:-Wno-error=elaborated-enum-base>")
                endif()
            endforeach()
        endif()
    endif()

    # =========================================================================
    # APPLY MSVC CHAR8_T FIXES TO LLAMA TARGETS
    # =========================================================================
    # Apply compatibility flags after the submodule creates its targets.
    if(MSVC AND TARGET llama)
        target_compile_options(llama PRIVATE /Zc:char8_t-)
        message(STATUS "Applied /Zc:char8_t- to llama target for MSVC compatibility")
    endif()
    
    if(MSVC AND TARGET ggml)
        target_compile_options(ggml PRIVATE /Zc:char8_t-)
        message(STATUS "Applied /Zc:char8_t- to ggml target for MSVC compatibility")
    endif()

    # Fix: CompilerOptions.cmake adds -ffast-math globally for Release builds.
    # -ffast-math implies -ffinite-math-only, which breaks ggml-cpu.c/vec.cpp/ops.cpp
    # that explicitly require non-finite math (NaN/Inf).
    # See: https://github.com/ggml-org/llama.cpp/pull/7154#issuecomment-2143844461
    if(NOT MSVC)
        foreach(_ggml_fix_target IN ITEMS ggml ggml-cpu ggml-alloc ggml-backend ggml-backend-reg)
            if(TARGET ${_ggml_fix_target})
                target_compile_options(${_ggml_fix_target} PRIVATE -fno-finite-math-only)
            endif()
        endforeach()
        message(STATUS "llama.cpp: Applied -fno-finite-math-only to ggml targets (Release -ffast-math override)")
    endif()

    # Ensure OpenMP is linked to llama target (only if found)
    if(TARGET llama)
        if(OpenMP_FOUND)
            target_link_libraries(llama PUBLIC OpenMP::OpenMP_C)
        endif()
        message(STATUS "llama.cpp configured successfully - LLM plugin support enabled")
        message(STATUS "  - Submodule commit: ${_THEMIS_LLAMA_CPP_COMMIT}")
        message(STATUS "  - Flash Attention: ${LLAMA_FLASH_ATTN}")
        message(STATUS "  - Continuous Batching: ${LLAMA_CONTINUOUS_BATCHING}")
        add_compile_definitions(THEMIS_ENABLE_LLM=1)
        # Expose the verified pin to LlamaWrapper's best-effort runtime diagnostic.
        if(_THEMIS_LLAMA_CPP_COMMIT)
            add_compile_definitions(THEMIS_LLAMA_CPP_EXPECTED_COMMIT="${_THEMIS_LLAMA_CPP_COMMIT}")
        endif()
    else()
        message(FATAL_ERROR "llama.cpp submodule did not create target 'llama'")
    endif()
    
    # Voice assistant support (requires Whisper, Piper)
    if(THEMIS_ENABLE_VOICE_ASSISTANT)
        if(THEMIS_ENABLE_WHISPER)
            find_package(whisper QUIET CONFIG)
            if(whisper_FOUND)
                message(STATUS "Whisper.cpp found - enabling Speech-to-Text")
                add_compile_definitions(THEMIS_ENABLE_WHISPER=1)
            else()
                message(FATAL_ERROR "THEMIS_ENABLE_WHISPER=ON but whisper.cpp not found")
            endif()
        endif()
        
        if(THEMIS_ENABLE_PIPER_TTS)
            find_package(piper-phoneme-ids QUIET CONFIG)
            if(piper-phoneme-ids_FOUND)
                message(STATUS "Piper TTS found - enabling Text-to-Speech")
                add_compile_definitions(THEMIS_ENABLE_PIPER_TTS=1)
            else()
                message(FATAL_ERROR "THEMIS_ENABLE_PIPER_TTS=ON but Piper TTS not found")
            endif()
        endif()
    endif()

    # RNNoise: deep-learning noise suppression (optional, standalone – does not
    # require THEMIS_ENABLE_VOICE_ASSISTANT; usable in any audio pipeline).
    if(THEMIS_ENABLE_RNNOISE)
        find_package(rnnoise QUIET CONFIG)
        if(NOT rnnoise_FOUND)
            # Try pkg-config fallback (common on Linux distributions)
            find_package(PkgConfig QUIET)
            if(PkgConfig_FOUND)
                pkg_check_modules(RNNOISE QUIET rnnoise)
            endif()
        endif()
        if(rnnoise_FOUND OR RNNOISE_FOUND)
            message(STATUS "RNNoise found - enabling deep-learning noise suppression")
            add_compile_definitions(THEMIS_ENABLE_RNNOISE=1)
            if(rnnoise_FOUND)
                target_link_libraries(themis_core PUBLIC rnnoise::rnnoise)
            else()
                target_include_directories(themis_core PUBLIC ${RNNOISE_INCLUDE_DIRS})
                target_link_libraries(themis_core PUBLIC ${RNNOISE_LIBRARIES})
            endif()
        else()
            message(FATAL_ERROR "THEMIS_ENABLE_RNNOISE=ON but RNNoise library not found. "
                "Install via vcpkg (rnnoise) or your system package manager (librnnoise-dev).")
        endif()
    endif()
endif()

# ============================================================================
# BENCHMARK-SPECIFIC DEPENDENCIES
# ============================================================================

if(THEMIS_BUILD_BENCHMARKS)
    find_package(benchmark REQUIRED CONFIG)
    message(STATUS "Google Benchmark found")
    
    # Docker RAID benchmark extras
    if(THEMIS_BUILD_DOCKER_RAID_BENCHMARK)
        find_package(prometheus-cpp QUIET CONFIG)
        if(prometheus-cpp_FOUND)
            message(STATUS "prometheus-cpp found - enabling RAID benchmark metrics")
            add_compile_definitions(THEMIS_HAS_PROMETHEUS=1)
        endif()
    endif()
endif()

# ============================================================================
# CLOUD STORAGE DEPENDENCIES (GAP-008: Backup Automation)
# ============================================================================

# Cloud storage support for backup automation (AWS S3, Azure Blob, Google Cloud Storage)
option(THEMIS_ENABLE_CLOUD_STORAGE "Enable cloud storage backends for backup automation" OFF)

if(THEMIS_ENABLE_CLOUD_STORAGE)
    message(STATUS "Cloud storage support enabled - searching for SDKs...")
    
    # AWS SDK for C++ (S3 support)
    find_package(AWSSDK QUIET CONFIG COMPONENTS s3 transfer)
    if(AWSSDK_FOUND)
        message(STATUS "AWS SDK C++ found - enabling S3 backup support")
        add_compile_definitions(THEMIS_HAS_AWS_SDK=1)
        set(THEMIS_HAS_AWS_SDK ON)
    else()
        message(WARNING "AWS SDK C++ not found - S3 backup support disabled")
        message(STATUS "Install with: vcpkg install aws-sdk-cpp[s3,transfer]")
        set(THEMIS_HAS_AWS_SDK OFF)
    endif()
    
    # Azure Storage SDK for C++
    find_package(azure-storage-blobs-cpp QUIET CONFIG)
    if(azure-storage-blobs-cpp_FOUND)
        message(STATUS "Azure Storage C++ SDK found - enabling Azure Blob backup support")
        add_compile_definitions(THEMIS_HAS_AZURE_STORAGE=1)
        set(THEMIS_HAS_AZURE_STORAGE ON)
    else()
        message(WARNING "Azure Storage C++ SDK not found - Azure Blob backup support disabled")
        message(STATUS "Install with: vcpkg install azure-storage-blobs-cpp")
        set(THEMIS_HAS_AZURE_STORAGE OFF)
    endif()
    
    # Google Cloud C++ SDK (Storage support)
    find_package(google_cloud_cpp_storage QUIET CONFIG)
    if(google_cloud_cpp_storage_FOUND)
        message(STATUS "Google Cloud C++ SDK (Storage) found - enabling GCS backup support")
        add_compile_definitions(THEMIS_HAS_GCS_SDK=1)
        set(THEMIS_HAS_GCS_SDK ON)
    else()
        message(WARNING "Google Cloud C++ SDK (Storage) not found - GCS backup support disabled")
        message(STATUS "Install with: vcpkg install google-cloud-cpp[storage]")
        set(THEMIS_HAS_GCS_SDK OFF)
    endif()
    
    # Summary of cloud storage support
    if(NOT THEMIS_HAS_AWS_SDK AND NOT THEMIS_HAS_AZURE_STORAGE AND NOT THEMIS_HAS_GCS_SDK)
        message(WARNING "No cloud storage SDKs found - cloud backup features will be unavailable")
        message(STATUS "To enable cloud storage, install at least one SDK:")
        message(STATUS "  - AWS S3: vcpkg install aws-sdk-cpp[s3,transfer]")
        message(STATUS "  - Azure Blob: vcpkg install azure-storage-blobs-cpp")
        message(STATUS "  - Google Cloud Storage: vcpkg install google-cloud-cpp[storage]")
        set(THEMIS_ENABLE_CLOUD_STORAGE OFF CACHE BOOL "Disabled due to missing SDKs" FORCE)
    else()
        message(STATUS "Cloud storage SDKs enabled:")
        if(THEMIS_HAS_AWS_SDK)
            message(STATUS "  ✓ AWS S3")
        endif()
        if(THEMIS_HAS_AZURE_STORAGE)
            message(STATUS "  ✓ Azure Blob Storage")
        endif()
        if(THEMIS_HAS_GCS_SDK)
            message(STATUS "  ✓ Google Cloud Storage")
        endif()
    endif()
else()
    message(STATUS "Cloud storage support disabled (THEMIS_ENABLE_CLOUD_STORAGE=OFF)")
    message(STATUS "Enable with: cmake -DTHEMIS_ENABLE_CLOUD_STORAGE=ON")
endif()

# ============================================================================
# SUMMARY
# ============================================================================

message(STATUS "============================================")
message(STATUS "ThemisDB Dependencies Summary")
message(STATUS "============================================")
message(STATUS "Required: OpenSSL, RocksDB, gRPC, Protobuf, GTest")
message(STATUS "Optional: CURL, Arrow, Parquet, mimalloc, OpenTelemetry")
message(STATUS "Protocols: HTTP/2=${THEMIS_ENABLE_HTTP2}, HTTP/3=${THEMIS_ENABLE_HTTP3}")
message(STATUS "Features: LLM=${THEMIS_ENABLE_LLM}, GPU=${THEMIS_ENABLE_GPU}, CUDA=${THEMIS_ENABLE_CUDA}")
message(STATUS "Cloud Storage: Enabled=${THEMIS_ENABLE_CLOUD_STORAGE}")
if(THEMIS_ENABLE_CLOUD_STORAGE)
    message(STATUS "  - AWS S3: ${THEMIS_HAS_AWS_SDK}")
    message(STATUS "  - Azure Blob: ${THEMIS_HAS_AZURE_STORAGE}")
    message(STATUS "  - Google Cloud Storage: ${THEMIS_HAS_GCS_SDK}")
endif()
message(STATUS "============================================")
