execute_process(
    COMMAND "${EZ_EXECUTABLE}" "${SOURCE_DIR}/Test/test_iterators.ez"
    WORKING_DIRECTORY "${BUILD_DIR}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error_output
)

if(NOT result EQUAL 0)
    message(FATAL_ERROR "Iterator test failed with exit code ${result}\n${output}\n${error_output}")
endif()

if(output MATCHES "FAIL:" OR NOT output MATCHES "=== Iterator regressions complete ===")
    message(FATAL_ERROR "Iterator test did not complete successfully\n${output}\n${error_output}")
endif()

string(REGEX MATCHALL "PASS:" passes "${output}")
list(LENGTH passes pass_count)
if(NOT pass_count EQUAL 16)
    message(FATAL_ERROR "Expected 16 iterator checks to pass, saw ${pass_count}\n${output}\n${error_output}")
endif()
