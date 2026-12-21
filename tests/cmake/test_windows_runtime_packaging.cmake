cmake_minimum_required(VERSION 3.20)
get_filename_component(_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(_original_system_root "$ENV{SystemRoot}")
set(ENV{SystemRoot} "C:/Custom Windows")
include("${_root}/cmake/packaging/WindowsRuntimePolicy.cmake")

foreach(_path IN ITEMS
    "C:/CUSTOM WINDOWS/System32/bcrypt.dll"
    "c:\\Custom Windows\\SysWOW64\\other.dll"
    "C:/Custom Windows/WinSxS/subfolder/other.dll"
    "D:/build/bin/BcRyPt.DlL"
    "D:/build/bin/KERNEL32.dll"
    "D:/build/bin/ntdll.dll"
    "D:/build/bin/advapi32.dll"
    "D:/build/bin/crypt32.dll"
    "D:/build/bin/UsEr32.DlL"
    "D:/build/bin/Ws2_32.DlL"
    "D:/build/bin/cfgmgr32.dll")
    themis_windows_is_os_dll("${_path}" _blocked)
    if(NOT _blocked)
        message(FATAL_ERROR "Expected Windows OS DLL exclusion: ${_path}")
    endif()
endforeach()
foreach(_path IN ITEMS
    "C:/Custom Windows/System32/vcruntime140.dll"
    "C:/Custom Windows/System32/MSVCP140.dll"
    "C:/Custom Windows/System32/ucrtbase.dll"
    "C:/Custom Windows/System32Extra/library.dll"
    "D:/project/system32/thirdparty.dll"
    "D:/build/bin/libcrypto-3-x64.dll")
    themis_windows_is_os_dll("${_path}" _blocked)
    if(_blocked)
        message(FATAL_ERROR "Legitimate runtime excluded: ${_path}")
    endif()
endforeach()
foreach(_name IN ITEMS BcRyPt.DlL KERNEL32.dll NTDLL.DLL ADVAPI32.dll CRYPT32.dll
    UsEr32.DlL Ws2_32.DlL cfgmgr32.dll)
    set(_matched FALSE)
    foreach(_regex IN LISTS THEMIS_WINDOWS_OS_DLL_REGEXES)
        if(_name MATCHES "${_regex}")
            set(_matched TRUE)
        endif()
    endforeach()
    foreach(_regex IN LISTS THEMIS_WINDOWS_OS_DLL_REGEXES)
        if("bcryptXdll" MATCHES "${_regex}")
            message(FATAL_ERROR "OS DLL name regex is broader than the reviewed name")
        endif()
    endforeach()
    if(NOT _matched)
        message(FATAL_ERROR "Dependency pre-filter misses ${_name}")
    endif()
endforeach()

set(ENV{SystemRoot} "${_original_system_root}")
if(NOT DEFINED ENV{TEMP} OR "$ENV{TEMP}" STREQUAL "")
    message(FATAL_ERROR "TEMP is required for isolated packaging tests")
endif()
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef _id)
file(TO_CMAKE_PATH "$ENV{TEMP}" _temp)
set(_tmp "${_temp}/themis-win-package-${_id}")
file(MAKE_DIRECTORY "${_tmp}/source" "${_tmp}/destination")
file(WRITE "${_tmp}/source/BcRyPt.DlL" "os")
file(WRITE "${_tmp}/source/UsEr32.DlL" "os")
file(WRITE "${_tmp}/source/Ws2_32.DlL" "os")
file(WRITE "${_tmp}/source/cfgmgr32.dll" "os")
file(WRITE "${_tmp}/source/libcrypto-3-x64.dll" "third-party")
file(WRITE "${_tmp}/source/vcruntime140.dll" "vc")
file(WRITE "${_tmp}/source/empty.dll" "")
file(CREATE_LINK "libcrypto-3-x64.dll" "${_tmp}/source/helper-linked.dll" SYMBOLIC RESULT _helper_link)
file(CREATE_LINK "empty.dll" "${_tmp}/source/empty-linked.dll" SYMBOLIC RESULT _empty_link)
execute_process(
    COMMAND "${CMAKE_COMMAND}" "-DBIN_DIR=${_tmp}/source" "-DDST_DIR=${_tmp}/destination"
        -P "${_root}/cmake/CopyRuntimeDlls.cmake"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "Runtime sync failed: ${_out}\n${_err}")
endif()
if(EXISTS "${_tmp}/destination/BcRyPt.DlL" OR EXISTS "${_tmp}/destination/UsEr32.DlL" OR
   EXISTS "${_tmp}/destination/Ws2_32.DlL" OR EXISTS "${_tmp}/destination/cfgmgr32.dll" OR
   EXISTS "${_tmp}/destination/empty.dll" OR IS_SYMLINK "${_tmp}/destination/empty-linked.dll" OR
   NOT EXISTS "${_tmp}/destination/libcrypto-3-x64.dll" OR
   NOT EXISTS "${_tmp}/destination/vcruntime140.dll")
    message(FATAL_ERROR "Runtime sync did not preserve the intended DLLs")
endif()
if(_helper_link STREQUAL "0")
    if(NOT IS_SYMLINK "${_tmp}/destination/helper-linked.dll" OR
       NOT EXISTS "${_tmp}/destination/helper-linked.dll")
        message(FATAL_ERROR "Runtime sync lost the source symlink or its target")
    endif()
    file(READ_SYMLINK "${_tmp}/destination/helper-linked.dll" _helper_target)
    if(NOT _helper_target STREQUAL "libcrypto-3-x64.dll")
        message(FATAL_ERROR "Runtime sync changed the symlink target: ${_helper_target}")
    endif()
endif()

# Exercise CPack's actual pre-build hook, first clean then contaminated.
file(WRITE "${_tmp}/CMakeLists.txt"
"cmake_minimum_required(VERSION 3.20)
project(WindowsPackageFixture NONE)
install(DIRECTORY \"${_tmp}/destination/\" DESTINATION bin COMPONENT runtime)
set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME fixture)
set(CPACK_PACKAGE_VERSION 1.0)
set(CPACK_PRE_BUILD_SCRIPTS \"${_root}/cmake/packaging/ValidateWindowsPackage.cmake\")
set(CPACK_POST_BUILD_SCRIPTS \"${_root}/cmake/packaging/ValidateWindowsCpackArtifacts.cmake\")
include(CPack)
")
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${_tmp}" -B "${_tmp}/build" -G Ninja
    RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "Fixture configure failed: ${_out}\n${_err}")
endif()
execute_process(COMMAND "${CMAKE_CPACK_COMMAND}" --config "${_tmp}/build/CPackConfig.cmake"
    -B "${_tmp}/packages"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "Clean CPack fixture failed: ${_out}\n${_err}")
endif()
foreach(_os_name IN ITEMS BcRyPt.DlL UsEr32.DlL Ws2_32.DlL cfgmgr32.dll)
    file(WRITE "${_tmp}/destination/${_os_name}" "os")
    execute_process(COMMAND "${CMAKE_CPACK_COMMAND}" --config "${_tmp}/build/CPackConfig.cmake"
        -B "${_tmp}/bad-packages"
        RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(_result EQUAL 0 OR NOT "${_out}${_err}" MATCHES "Windows OS DLL in package staging")
        message(FATAL_ERROR "CPack did not reject ${_os_name}: ${_out}\n${_err}")
    endif()
    file(REMOVE "${_tmp}/destination/${_os_name}")
endforeach()

# The ZIP inspector must reject a contaminated final archive, independently of
# staging. The custom package-zip route must filter a dirty build bin as well.
file(WRITE "${_tmp}/destination/UsEr32.DlL" "os")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${_tmp}/bad.zip" --format=zip destination
    WORKING_DIRECTORY "${_tmp}" RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "Could not create contaminated ZIP fixture")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" "-DCPACK_PACKAGE_FILES=${_tmp}/bad.zip"
    -P "${_root}/cmake/packaging/ValidateWindowsCpackArtifacts.cmake"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(_result EQUAL 0 OR NOT "${_out}${_err}" MATCHES "Windows OS DLL in ZIP")
    message(FATAL_ERROR "ZIP inspector did not reject the bad archive: ${_out}\n${_err}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -P "${_root}/cmake/packaging/ValidateWindowsCpackArtifacts.cmake"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(_result EQUAL 0 OR NOT "${_out}${_err}" MATCHES "did not provide")
    message(FATAL_ERROR "Missing CPack artifact list was not rejected: ${_out}\n${_err}")
endif()

file(REMOVE "${_tmp}/destination/UsEr32.DlL")
file(MAKE_DIRECTORY "${_tmp}/build/bin" "${_tmp}/fixture-source/cmake/packaging")
file(WRITE "${_tmp}/build/bin/KeRnEl32.DlL" "os")
file(WRITE "${_tmp}/build/bin/UsEr32.DlL" "os")
file(WRITE "${_tmp}/build/bin/Ws2_32.DlL" "os")
file(WRITE "${_tmp}/build/bin/libcrypto-3-x64.dll" "third-party")
file(WRITE "${_tmp}/build/bin/vcruntime140.dll" "vc")
file(MAKE_DIRECTORY "${_tmp}/build/bin/nested")
file(WRITE "${_tmp}/build/bin/nested/example.txt" "nested")
file(CREATE_LINK "libcrypto-3-x64.dll" "${_tmp}/build/bin/linked.dll" SYMBOLIC RESULT _file_link)
file(CREATE_LINK "nested" "${_tmp}/build/bin/linked-directory" SYMBOLIC RESULT _dir_link)
file(COPY "${_root}/cmake/CopyRuntimeDlls.cmake" DESTINATION "${_tmp}/fixture-source/cmake")
file(COPY "${_root}/cmake/packaging/WindowsRuntimePolicy.cmake"
    DESTINATION "${_tmp}/fixture-source/cmake/packaging")
execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DTHEMIS_BINARY_DIR=${_tmp}/build"
    "-DTHEMIS_SOURCE_DIR=${_tmp}/fixture-source"
    "-DTHEMIS_RELEASE_DIR=${_tmp}/release"
    "-DTHEMIS_PACKAGE_NAME=missing-edition"
    "-DTHEMIS_PACKAGE_WINDOWS=ON"
    -P "${_root}/cmake/packaging/CreateZipPackage.cmake"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(_result EQUAL 0 OR NOT "${_out}${_err}" MATCHES "THEMIS_EDITION must name the package edition")
    message(FATAL_ERROR "Missing package edition was not rejected: ${_out}\n${_err}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DTHEMIS_BINARY_DIR=${_tmp}/build"
    "-DTHEMIS_SOURCE_DIR=${_tmp}/fixture-source"
    "-DTHEMIS_RELEASE_DIR=${_tmp}/release"
    "-DTHEMIS_PACKAGE_NAME=missing-docs"
    "-DTHEMIS_EDITION=COMMUNITY"
    "-DTHEMIS_PACKAGE_WINDOWS=ON"
    -P "${_root}/cmake/packaging/CreateZipPackage.cmake"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(_result EQUAL 0 OR NOT "${_out}${_err}" MATCHES "Release package requires README.md")
    message(FATAL_ERROR "Missing release document was not rejected: ${_out}\n${_err}")
endif()
set(_required_docs README.md CHANGELOG.md RELEASE_STRATEGY.md QUICKSTART.md SETUP.md
    VERSION VERSIONING.md LICENSE)
foreach(_doc IN LISTS _required_docs)
    file(WRITE "${_tmp}/fixture-source/${_doc}" "fixture ${_doc}\n")
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DTHEMIS_BINARY_DIR=${_tmp}/build"
    "-DTHEMIS_SOURCE_DIR=${_tmp}/fixture-source"
    "-DTHEMIS_RELEASE_DIR=${_tmp}/release"
    "-DTHEMIS_PACKAGE_NAME=fixture"
    "-DTHEMIS_EDITION=COMMUNITY"
    "-DTHEMIS_PACKAGE_WINDOWS=ON"
    -P "${_root}/cmake/packaging/CreateZipPackage.cmake"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "Custom ZIP fixture failed: ${_out}\n${_err}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar tf "${_tmp}/release/fixture.zip"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _entries ERROR_VARIABLE _err)
if(NOT _result EQUAL 0 OR
   _entries MATCHES "[kK][eE][rR][nN][eE][lL]32" OR
   _entries MATCHES "[uU][sS][eE][rR]32" OR
   _entries MATCHES "[wW][sS]2_32" OR
   NOT _entries MATCHES "libcrypto-3-x64\\.dll" OR
   NOT _entries MATCHES "vcruntime140\\.dll")
    message(FATAL_ERROR "Custom ZIP content incorrect: ${_entries}\n${_err}")
endif()
foreach(_doc IN LISTS _required_docs)
    string(REPLACE "." "\\." _doc_pattern "${_doc}")
    if(NOT _entries MATCHES "(^|\n)fixture/${_doc_pattern}(\r?\n|$)")
        message(FATAL_ERROR "Custom ZIP missing release document ${_doc}: ${_entries}")
    endif()
endforeach()
if(_file_link STREQUAL "0" AND NOT IS_SYMLINK "${_tmp}/release/.staging/fixture/bin/linked.dll")
    message(FATAL_ERROR "Windows ZIP staging lost the file symlink")
endif()
if(_dir_link STREQUAL "0" AND NOT IS_SYMLINK "${_tmp}/release/.staging/fixture/bin/linked-directory")
    message(FATAL_ERROR "Windows ZIP staging lost the directory symlink")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}"
    "-DTHEMIS_BINARY_DIR=${_tmp}/build"
    "-DTHEMIS_SOURCE_DIR=${_tmp}/fixture-source"
    "-DTHEMIS_RELEASE_DIR=${_tmp}/release"
    "-DTHEMIS_PACKAGE_NAME=nonwindows"
    "-DTHEMIS_EDITION=COMMUNITY"
    "-DTHEMIS_PACKAGE_WINDOWS=OFF"
    -P "${_root}/cmake/packaging/CreateZipPackage.cmake"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(NOT _result EQUAL 0 OR NOT EXISTS "${_tmp}/release/.staging/nonwindows/bin/UsEr32.DlL" OR
   NOT EXISTS "${_tmp}/release/.staging/nonwindows/bin/Ws2_32.DlL")
    message(FATAL_ERROR "Non-Windows ZIP unexpectedly filtered DLL names: ${_out}\n${_err}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar tf "${_tmp}/release/nonwindows.zip"
    RESULT_VARIABLE _result OUTPUT_VARIABLE _entries ERROR_VARIABLE _err)
if(NOT _result EQUAL 0 OR NOT _entries MATCHES "UsEr32\\.DlL" OR
   NOT _entries MATCHES "Ws2_32\\.DlL")
    message(FATAL_ERROR "Non-Windows ZIP omitted DLL names: ${_entries}\n${_err}")
endif()
if(_file_link STREQUAL "0" AND NOT IS_SYMLINK "${_tmp}/release/.staging/nonwindows/bin/linked.dll")
    message(FATAL_ERROR "Non-Windows ZIP staging lost the file symlink")
endif()
if(_dir_link STREQUAL "0" AND NOT IS_SYMLINK "${_tmp}/release/.staging/nonwindows/bin/linked-directory")
    message(FATAL_ERROR "Non-Windows ZIP staging lost the directory symlink")
endif()
if(_file_link STREQUAL "0" AND _dir_link STREQUAL "0")
    foreach(_package IN ITEMS fixture nonwindows)
        file(MAKE_DIRECTORY "${_tmp}/extract-${_package}")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E tar xf "${_tmp}/release/${_package}.zip"
            WORKING_DIRECTORY "${_tmp}/extract-${_package}"
            RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
        if(NOT _result EQUAL 0 OR
           NOT IS_SYMLINK "${_tmp}/extract-${_package}/${_package}/bin/linked.dll" OR
           NOT IS_SYMLINK "${_tmp}/extract-${_package}/${_package}/bin/linked-directory")
            message(FATAL_ERROR "ZIP ${_package} lost symlinks after extraction: ${_out}\n${_err}")
        endif()
        file(READ_SYMLINK "${_tmp}/extract-${_package}/${_package}/bin/linked.dll" _file_target)
        file(READ_SYMLINK "${_tmp}/extract-${_package}/${_package}/bin/linked-directory" _dir_target)
        if(NOT _file_target STREQUAL "libcrypto-3-x64.dll" OR NOT _dir_target STREQUAL "nested")
            message(FATAL_ERROR "ZIP ${_package} changed a symlink target")
        endif()
    endforeach()
endif()
if(NOT _file_link STREQUAL "0" OR NOT _dir_link STREQUAL "0")
    message(STATUS "Symlink fixture unavailable: file=${_file_link}; directory=${_dir_link}")
endif()

if(THEMIS_REQUIRE_NATIVE_RUNTIME_TEST)
    if(NOT WIN32 OR NOT EXISTS "$ENV{SystemRoot}/System32/bcrypt.dll")
        message(FATAL_ERROR "Native Windows MSVC and bcrypt.dll are required")
    endif()
    file(MAKE_DIRECTORY "${_tmp}/native")
    file(WRITE "${_tmp}/native/third.c" "__declspec(dllexport) int thirdparty(void) { return 1; }\n")
    file(WRITE "${_tmp}/native/main.c"
        "#include <windows.h>\n#include <bcrypt.h>\n__declspec(dllimport) int thirdparty(void);\nint main(void) { BCRYPT_ALG_HANDLE h = 0; return (int)BCryptOpenAlgorithmProvider(&h, BCRYPT_SHA256_ALGORITHM, 0, 0) + thirdparty(); }\n")
    file(WRITE "${_tmp}/native/ThirdPartyLists.txt"
"cmake_minimum_required(VERSION 3.20)
project(ThirdParty C)
add_library(thirdparty SHARED third.c)
set_target_properties(thirdparty PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY \"${_tmp}/native-third/bin\"
    ARCHIVE_OUTPUT_DIRECTORY \"${_tmp}/native-third/lib\")
")
    file(MAKE_DIRECTORY "${_tmp}/third-source")
    configure_file("${_tmp}/native/ThirdPartyLists.txt" "${_tmp}/third-source/CMakeLists.txt" COPYONLY)
    file(COPY "${_tmp}/native/third.c" DESTINATION "${_tmp}/third-source")
    execute_process(COMMAND "${CMAKE_COMMAND}" -S "${_tmp}/third-source" -B "${_tmp}/native-third"
        -G Ninja -DCMAKE_BUILD_TYPE=Release
        RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Third-party fixture configure failed: ${_out}\n${_err}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" --build "${_tmp}/native-third"
        RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Third-party fixture build failed: ${_out}\n${_err}")
    endif()
    file(WRITE "${_tmp}/native/CMakeLists.txt"
"cmake_minimum_required(VERSION 3.20)
project(NativeWindowsRuntime C)
include(\"${_root}/cmake/packaging/WindowsRuntimePolicy.cmake\")
add_library(thirdparty SHARED IMPORTED)
set_target_properties(thirdparty PROPERTIES
    IMPORTED_LOCATION \"${_tmp}/native-third/bin/thirdparty.dll\"
    IMPORTED_IMPLIB \"${_tmp}/native-third/lib/thirdparty.lib\")
add_executable(server main.c)
target_link_libraries(server PRIVATE thirdparty bcrypt)
set_target_properties(server PROPERTIES RUNTIME_OUTPUT_DIRECTORY \"${_tmp}/native-build/bin\")
install(TARGETS server RUNTIME_DEPENDENCY_SET deps RUNTIME DESTINATION bin)
install(RUNTIME_DEPENDENCY_SET deps DESTINATION bin
    DIRECTORIES \"${_tmp}/native-build/bin\"
    PRE_EXCLUDE_REGEXES \"api-ms-.*\" \"ext-ms-.*\" \${THEMIS_WINDOWS_OS_DLL_REGEXES}
    POST_INCLUDE_REGEXES \"\${THEMIS_WINDOWS_VC_RUNTIME_REGEX}\"
    POST_EXCLUDE_REGEXES \${THEMIS_WINDOWS_SYSTEM_PATH_REGEXES})
")
    execute_process(COMMAND "${CMAKE_COMMAND}" -S "${_tmp}/native" -B "${_tmp}/native-build"
        -G Ninja -DCMAKE_BUILD_TYPE=Release
        RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Native configure failed: ${_out}\n${_err}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" --build "${_tmp}/native-build"
        RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Native build failed: ${_out}\n${_err}")
    endif()
    file(COPY "${_tmp}/native-third/bin/thirdparty.dll" DESTINATION "${_tmp}/native-build/bin")
    file(COPY "$ENV{SystemRoot}/System32/bcrypt.dll" DESTINATION "${_tmp}/native-build/bin")
    execute_process(COMMAND "${CMAKE_COMMAND}" --install "${_tmp}/native-build"
        --prefix "${_tmp}/native-install"
        RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(NOT _result EQUAL 0 OR EXISTS "${_tmp}/native-install/bin/bcrypt.dll" OR
       NOT EXISTS "${_tmp}/native-install/bin/thirdparty.dll" OR
       NOT EXISTS "${_tmp}/native-install/bin/vcruntime140.dll")
        message(FATAL_ERROR "Native runtime install was incorrect: ${_out}\n${_err}")
    endif()
    file(MAKE_DIRECTORY "${_tmp}/native-sync")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DBIN_DIR=${_tmp}/native-build/bin"
        "-DDST_DIR=${_tmp}/native-sync" "-DTARGET_FILE=${_tmp}/native-build/bin/server.exe"
        -P "${_root}/cmake/CopyRuntimeDlls.cmake"
        RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(NOT _result EQUAL 0 OR EXISTS "${_tmp}/native-sync/bcrypt.dll" OR
       NOT EXISTS "${_tmp}/native-sync/thirdparty.dll" OR
       NOT EXISTS "${_tmp}/native-sync/vcruntime140.dll")
        message(FATAL_ERROR "Native dependency sync was incorrect: ${_out}\n${_err}")
    endif()
endif()
file(REMOVE_RECURSE "${_tmp}")
message(STATUS "Windows runtime packaging policy checks passed")
