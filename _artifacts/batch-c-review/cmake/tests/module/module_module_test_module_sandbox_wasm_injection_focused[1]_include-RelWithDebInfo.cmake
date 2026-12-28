if(EXISTS "C:/Projects/ThemisDB/_artifacts/batch-c-review/bin/tests_by_module/module/RelWithDebInfo/module_module_test_module_sandbox_wasm_injection_focused.exe")
  if(NOT EXISTS "C:/Projects/ThemisDB/_artifacts/batch-c-review/cmake/tests/module/module_module_test_module_sandbox_wasm_injection_focused[1]_tests-RelWithDebInfo.cmake" OR
     NOT "C:/Projects/ThemisDB/_artifacts/batch-c-review/cmake/tests/module/module_module_test_module_sandbox_wasm_injection_focused[1]_tests-RelWithDebInfo.cmake" IS_NEWER_THAN "C:/Projects/ThemisDB/_artifacts/batch-c-review/bin/tests_by_module/module/RelWithDebInfo/module_module_test_module_sandbox_wasm_injection_focused.exe" OR
     NOT "C:/Projects/ThemisDB/_artifacts/batch-c-review/cmake/tests/module/module_module_test_module_sandbox_wasm_injection_focused[1]_tests-RelWithDebInfo.cmake" IS_NEWER_THAN "${CMAKE_CURRENT_LIST_FILE}")
    include("C:/Program Files/CMake/share/cmake-4.3/Modules/GoogleTestAddTests.cmake")
    gtest_discover_tests_impl(
      TEST_EXECUTABLE [==[C:/Projects/ThemisDB/_artifacts/batch-c-review/bin/tests_by_module/module/RelWithDebInfo/module_module_test_module_sandbox_wasm_injection_focused.exe]==]
      TEST_EXECUTOR [==[]==]
      TEST_WORKING_DIR [==[C:/Projects/ThemisDB/_artifacts/batch-c-review/bin/tests_by_module/module/RelWithDebInfo]==]
      TEST_EXTRA_ARGS [==[--gtest_color=yes;CONFIGURATIONS;Release;Debug]==]
      TEST_PROPERTIES [==[]==]
      TEST_PREFIX [==[]==]
      TEST_SUFFIX [==[]==]
      TEST_FILTER [==[]==]
      NO_PRETTY_TYPES [==[FALSE]==]
      NO_PRETTY_VALUES [==[FALSE]==]
      TEST_LIST [==[module_module_test_module_sandbox_wasm_injection_focused_TESTS]==]
      CTEST_FILE [==[C:/Projects/ThemisDB/_artifacts/batch-c-review/cmake/tests/module/module_module_test_module_sandbox_wasm_injection_focused[1]_tests-RelWithDebInfo.cmake]==]
      TEST_DISCOVERY_TIMEOUT [==[5]==]
      TEST_DISCOVERY_EXTRA_ARGS [==[]==]
      TEST_XML_OUTPUT_DIR [==[]==]
    )
  endif()
  include("C:/Projects/ThemisDB/_artifacts/batch-c-review/cmake/tests/module/module_module_test_module_sandbox_wasm_injection_focused[1]_tests-RelWithDebInfo.cmake")
else()
  add_test(module_module_test_module_sandbox_wasm_injection_focused_NOT_BUILT module_module_test_module_sandbox_wasm_injection_focused_NOT_BUILT)
endif()
