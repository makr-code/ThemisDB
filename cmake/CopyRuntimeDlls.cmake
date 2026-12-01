# CopyRuntimeDlls.cmake
# Build-time helper for syncing runtime DLLs into a target executable directory.
#
# The hardened logic resolves the actual import graph for the executable when
# TARGET_FILE is given and falls back to broad bin/vcpkg directory syncing when
# it is not. This avoids stale dependency copies and catches transitive DLLs that
# are not manually listed in the build tree.

if(NOT DEFINED DST_DIR OR "${DST_DIR}" STREQUAL "")
    message(FATAL_ERROR "CopyRuntimeDlls.cmake requires DST_DIR")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/packaging/WindowsRuntimePolicy.cmake")
if(NOT DEFINED THEMIS_FILTER_WINDOWS_RUNTIME)
    set(THEMIS_FILTER_WINDOWS_RUNTIME ON)
endif()

# Multiple focused test targets can share the same output directory and invoke
# this script in parallel. Serialize per destination directory to avoid races
# between copy_if_different and GET_RUNTIME_DEPENDENCIES/dumpbin scans.
set(_copy_runtime_lock "${DST_DIR}/.copy-runtime-dlls.lock")
file(LOCK "${_copy_runtime_lock}" GUARD PROCESS)

file(MAKE_DIRECTORY "${DST_DIR}")

function(_is_windows_system_path INPUT_PATH OUT_VAR)
    themis_windows_is_os_dll("${INPUT_PATH}" _is_system)
    set(${OUT_VAR} "${_is_system}" PARENT_SCOPE)
endfunction()

function(_is_known_optional_windows_runtime_dll DLL_NAME OUT_VAR)
    if(NOT DLL_NAME OR "${DLL_NAME}" STREQUAL "")
        set(${OUT_VAR} FALSE PARENT_SCOPE)
        return()
    endif()

    string(TOLOWER "${DLL_NAME}" _dll_lower)
    set(_known_optional_windows_runtime_dlls
        "azureattestmanager.dll"
        "azureattestnormal.dll"
        "hvsifiletrust.dll"
        "pdmutilities.dll"
        "wpaxholder.dll"
    )

    list(FIND _known_optional_windows_runtime_dlls "${_dll_lower}" _known_idx)
    if(_known_idx GREATER -1)
        set(${OUT_VAR} TRUE PARENT_SCOPE)
    else()
        set(${OUT_VAR} FALSE PARENT_SCOPE)
    endif()
endfunction()

function(_copy_single_file_if_needed SOURCE_PATH DEST_DIR)
    if(NOT SOURCE_PATH OR "${SOURCE_PATH}" STREQUAL "")
        return()
    endif()

    if(NOT EXISTS "${SOURCE_PATH}")
        return()
    endif()

    if(THEMIS_FILTER_WINDOWS_RUNTIME)
        themis_windows_is_os_dll("${SOURCE_PATH}" _is_system)
        if(_is_system)
            return()
        endif()
    endif()

    get_filename_component(_copy_name "${SOURCE_PATH}" NAME)
    set(_dest_path "${DEST_DIR}/${_copy_name}")

    if(THEMIS_PRESERVE_DESTINATION_SYMLINKS AND IS_SYMLINK "${_dest_path}")
        return()
    endif()
    if(IS_SYMLINK "${SOURCE_PATH}")
        file(COPY "${SOURCE_PATH}" DESTINATION "${DEST_DIR}")
        return()
    endif()

    if(EXISTS "${_dest_path}")
        file(REAL_PATH "${SOURCE_PATH}" _src_real)
        file(REAL_PATH "${_dest_path}" _dst_real)
        if(_src_real STREQUAL _dst_real)
            return()
        endif()
    endif()

    set(_copy_result 1)
    set(_attempt_max 5)
    set(_sleep_secs 1)
    foreach(_attempt RANGE 1 ${_attempt_max})
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SOURCE_PATH}" "${DEST_DIR}"
            RESULT_VARIABLE _copy_result
        )
        if(_copy_result EQUAL 0)
            return()
        endif()
        if(_attempt LESS ${_attempt_max})
            execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep ${_sleep_secs})
            math(EXPR _sleep_secs "${_sleep_secs} * 2")
        endif()
    endforeach()

    message(FATAL_ERROR "[CopyRuntimeDlls] Failed to copy dependency after ${_attempt_max} attempts: ${SOURCE_PATH}")
endfunction()

function(_cleanup_zero_byte_themis_dlls TARGET_DIR)
    if(NOT TARGET_DIR OR "${TARGET_DIR}" STREQUAL "")
        return()
    endif()

    if(NOT EXISTS "${TARGET_DIR}")
        return()
    endif()

    file(GLOB _target_dlls "${TARGET_DIR}/themis*.dll")
    foreach(_dll IN LISTS _target_dlls)
        file(SIZE "${_dll}" _dll_size)
        if(_dll_size EQUAL 0)
            file(REMOVE "${_dll}")
            message(STATUS "[CopyRuntimeDlls] Removed zero-byte DLL: ${_dll}")
        endif()
    endforeach()
endfunction()

function(_copy_dlls_if_present SRC_DIR)
    if(NOT SRC_DIR OR "${SRC_DIR}" STREQUAL "")
        return()
    endif()

    if(NOT EXISTS "${SRC_DIR}")
        message(STATUS "[CopyRuntimeDlls] Skip missing source directory: ${SRC_DIR}")
        return()
    endif()

    file(REAL_PATH "${SRC_DIR}" _src_real)
    file(REAL_PATH "${DST_DIR}" _dst_real)
    if(_src_real STREQUAL _dst_real)
        message(STATUS "[CopyRuntimeDlls] Skip self-copy directory: ${SRC_DIR}")
        return()
    endif()

    file(GLOB _dlls "${SRC_DIR}/*.dll")
    foreach(_dll IN LISTS _dlls)
        if(IS_SYMLINK "${_dll}")
            if(NOT EXISTS "${_dll}")
                message(WARNING "[CopyRuntimeDlls] Skip dangling DLL symlink: ${_dll}")
                continue()
            endif()
            file(REAL_PATH "${_dll}" _dll_size_path)
        else()
            set(_dll_size_path "${_dll}")
        endif()
        file(SIZE "${_dll_size_path}" _dll_size)
        if(_dll_size EQUAL 0)
            message(WARNING "[CopyRuntimeDlls] Skip zero-byte DLL: ${_dll}")
            continue()
        endif()
        _copy_single_file_if_needed("${_dll}" "${DST_DIR}")
    endforeach()
endfunction()

_cleanup_zero_byte_themis_dlls("${DST_DIR}")

if(DEFINED TARGET_FILE AND NOT "${TARGET_FILE}" STREQUAL "")
    if(NOT EXISTS "${TARGET_FILE}")
        message(FATAL_ERROR "[CopyRuntimeDlls] TARGET_FILE does not exist: ${TARGET_FILE}")
    endif()

    # The loader searches beside the executable first. Refresh existing llama
    # runtime copies before scanning so their transitive imports are current.
    if(DEFINED BIN_DIR AND EXISTS "${BIN_DIR}")
        file(GLOB _llama_runtime_dlls "${BIN_DIR}/llama.dll" "${BIN_DIR}/ggml*.dll")
        foreach(_dll IN LISTS _llama_runtime_dlls)
            get_filename_component(_dll_name "${_dll}" NAME)
            if(EXISTS "${DST_DIR}/${_dll_name}")
                _copy_single_file_if_needed("${_dll}" "${DST_DIR}")
            endif()
        endforeach()
    endif()

    set(_dep_dirs)
    foreach(_dir IN LISTS BIN_DIR VCPKG_BIN_DIR)
        if(_dir AND EXISTS "${_dir}")
            list(APPEND _dep_dirs "${_dir}")
        endif()
    endforeach()

    if(NOT _dep_dirs)
        set(_dep_dirs "${CMAKE_BINARY_DIR}/bin")
    endif()

    list(REMOVE_DUPLICATES _dep_dirs)

    # Some vcpkg ports only ship a runtime DLL in one variant directory.
    # To avoid loader failures in Debug builds (e.g. missing lz4.dll), search
    # both debug/bin and bin when either sibling exists.
    set(_expanded_dep_dirs ${_dep_dirs})
    foreach(_dir IN LISTS _dep_dirs)
        if(NOT _dir OR NOT EXISTS "${_dir}")
            continue()
        endif()

        file(TO_CMAKE_PATH "${_dir}" _dir_norm)
        if(_dir_norm MATCHES "/debug/bin$")
            string(REGEX REPLACE "/debug/bin$" "/bin" _paired_dir "${_dir_norm}")
            if(EXISTS "${_paired_dir}")
                list(APPEND _expanded_dep_dirs "${_paired_dir}")
            endif()
        elseif(_dir_norm MATCHES "/bin$")
            set(_paired_dir "${_dir_norm}/../debug/bin")
            if(EXISTS "${_paired_dir}")
                list(APPEND _expanded_dep_dirs "${_paired_dir}")
            endif()
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _expanded_dep_dirs)

    # Normalize runtime-dependency paths consistently to avoid noisy dev warnings
    # on newer CMake versions when matching post-exclude regexes.
    if(POLICY CMP0207)
        cmake_policy(PUSH)
        cmake_policy(SET CMP0207 NEW)
    endif()

    # Windows system DLLs such as msiltcfg.dll are safe OS components and should
    # never be treated as project-local runtime dependencies. Excluding them here
    # prevents CMake from invoking dumpbin on them during dependency scanning.
    file(GET_RUNTIME_DEPENDENCIES
        EXECUTABLES "${TARGET_FILE}"
        RESOLVED_DEPENDENCIES_VAR _resolved_deps
        UNRESOLVED_DEPENDENCIES_VAR _unresolved_deps
        CONFLICTING_DEPENDENCIES_PREFIX _conflicting_deps
        DIRECTORIES ${_expanded_dep_dirs}
        PRE_EXCLUDE_REGEXES ${THEMIS_WINDOWS_OS_DLL_REGEXES}
            "^api-ms-win-.*" "^ext-ms-win-.*"
        POST_INCLUDE_REGEXES "${THEMIS_WINDOWS_VC_RUNTIME_REGEX}"
        POST_EXCLUDE_REGEXES
            ${THEMIS_WINDOWS_SYSTEM_PATH_REGEXES}
    )

    if(POLICY CMP0207)
        cmake_policy(POP)
    endif()

    foreach(_dep IN LISTS _resolved_deps)
        if(EXISTS "${_dep}")
            _is_windows_system_path("${_dep}" _dep_is_system)
            if(_dep_is_system)
                continue()
            endif()

            # GET_RUNTIME_DEPENDENCIES may resolve an existing, stale DLL beside
            # the executable before searching BIN_DIR. Prefer the just-built
            # project module or pinned llama runtime when both files have the
            # same canonical name.
            get_filename_component(_dep_name "${_dep}" NAME)
            string(TOLOWER "${_dep_name}" _dep_name_lower)
            if(_dep_name_lower MATCHES "^(themis.*|llama|ggml.*)\\.dll$" AND
               DEFINED BIN_DIR AND EXISTS "${BIN_DIR}/${_dep_name}")
                _copy_single_file_if_needed("${BIN_DIR}/${_dep_name}" "${DST_DIR}")
            else()
                _copy_single_file_if_needed("${_dep}" "${DST_DIR}")
            endif()
        endif()
    endforeach()

    set(_suppressed_unresolved_optional_windows)
    foreach(_dep IN LISTS _unresolved_deps)
        if(_dep MATCHES "^(api-ms-|ext-ms-)")
            continue()
        endif()
        _is_known_optional_windows_runtime_dll("${_dep}" _is_known_optional_windows_dll)
        if(_is_known_optional_windows_dll)
            list(APPEND _suppressed_unresolved_optional_windows "${_dep}")
            continue()
        endif()
        message(WARNING "[CopyRuntimeDlls] Unresolved runtime dependency for ${TARGET_FILE}: ${_dep}")
    endforeach()

    if(_suppressed_unresolved_optional_windows)
        list(REMOVE_DUPLICATES _suppressed_unresolved_optional_windows)
        message(STATUS "[CopyRuntimeDlls] Suppressed known optional Windows runtime dependencies for ${TARGET_FILE}: ${_suppressed_unresolved_optional_windows}")
    endif()

    if(DEFINED _conflicting_deps_FILENAMES)
        foreach(_dll_name IN LISTS _conflicting_deps_FILENAMES)
            set(_conflict_var "_conflicting_deps_${_dll_name}")
            if(DEFINED ${_conflict_var})
                set(_conflict_candidates "${${_conflict_var}}")
                set(_has_system_candidate FALSE)
                set(_has_non_system_candidate FALSE)
                set(_has_dst_candidate FALSE)
                set(_has_dep_root_candidate FALSE)
                set(_has_other_candidate FALSE)

                file(TO_CMAKE_PATH "${DST_DIR}" _dst_norm)
                foreach(_candidate IN LISTS _conflict_candidates)
                    _is_windows_system_path("${_candidate}" _candidate_is_system)
                    if(_candidate_is_system)
                        set(_has_system_candidate TRUE)
                    else()
                        set(_has_non_system_candidate TRUE)
                    endif()

                    file(TO_CMAKE_PATH "${_candidate}" _candidate_norm)
                    string(FIND "${_candidate_norm}" "${_dst_norm}/" _dst_pos)
                    if(_dst_pos EQUAL 0)
                        set(_has_dst_candidate TRUE)
                        continue()
                    endif()

                    set(_is_dep_root FALSE)
                    foreach(_dep_root IN LISTS _expanded_dep_dirs)
                        file(TO_CMAKE_PATH "${_dep_root}" _dep_root_norm)
                        string(FIND "${_candidate_norm}" "${_dep_root_norm}/" _dep_pos)
                        if(_dep_pos EQUAL 0)
                            set(_is_dep_root TRUE)
                            break()
                        endif()
                    endforeach()

                    if(_is_dep_root)
                        set(_has_dep_root_candidate TRUE)
                    else()
                        set(_has_other_candidate TRUE)
                    endif()
                endforeach()

                if(_has_system_candidate AND _has_non_system_candidate)
                    continue()
                endif()

                # Expected and harmless: one candidate in the module-local output
                # directory and another in configured dependency roots.
                if(_has_dst_candidate AND _has_dep_root_candidate AND NOT _has_other_candidate)
                    continue()
                endif()

                message(WARNING "[CopyRuntimeDlls] Conflicting runtime dependency candidates for ${_dll_name}: ${_conflict_candidates}")
            endif()
        endforeach()
    endif()

    return()
endif()

_copy_dlls_if_present("${BIN_DIR}")
_copy_dlls_if_present("${VCPKG_BIN_DIR}")
