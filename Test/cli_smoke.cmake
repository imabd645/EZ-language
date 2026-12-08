if(NOT DEFINED EZ_EXECUTABLE OR NOT DEFINED SOURCE_DIR OR
   NOT DEFINED BUILD_DIR OR NOT DEFINED MODE)
    message(FATAL_ERROR "EZ_EXECUTABLE, SOURCE_DIR, BUILD_DIR, and MODE are required")
endif()

set(expected_exit 0)
set(expected_output "")
set(input_file_args)
set(working_directory "${SOURCE_DIR}")

if(MODE STREQUAL "help")
    set(args --help)
    set(expected_output "Usage:")
elseif(MODE STREQUAL "command_help")
    set(args bundle --help)
    set(expected_output "Usage: ez bundle")
elseif(MODE STREQUAL "doc")
    set(args doc os_alloc)
    set(expected_output "Signature.*os_alloc.*integer")
elseif(MODE STREQUAL "help_builtin")
    set(args help os_alloc)
    set(expected_output "Signature.*os_alloc.*integer")
elseif(MODE STREQUAL "doc_list")
    set(args doc --list)
    set(expected_output "os_ffi_resource_stats")
elseif(MODE STREQUAL "unknown_doc")
    set(args doc no_such_builtin)
    set(expected_exit 1)
    set(expected_output "No builtin documentation found for 'no_such_builtin'")
elseif(MODE STREQUAL "shifted_arguments")
    set(args --trace --no-typecheck permissions Test/test_modules.ez)
    set(expected_output "Permissions Analysis")
elseif(MODE STREQUAL "shifted_test")
    set(args --no-typecheck test Test/test_integers.ez)
    set(expected_output "4 passed")
elseif(MODE STREQUAL "unknown_option")
    set(args --invalid-cli-option)
    set(expected_exit 2)
    set(expected_output "Unknown option: --invalid-cli-option")
elseif(MODE STREQUAL "command_suggestion")
    set(args instlal)
    set(expected_exit 2)
    set(expected_output "Did you mean 'install'")
elseif(MODE STREQUAL "repl")
    set(args)
    set(input_file "${BUILD_DIR}/cli_repl_smoke.in")
    file(WRITE "${input_file}"
        ":help\n:doc os_alloc\nx = 10\nout x\n:reset\nout x\n:quit\n")
    set(expected_output "Signature.*os_alloc.*integer")
    set(input_file_args INPUT_FILE "${input_file}")
else()
    message(FATAL_ERROR "Unknown CLI smoke test mode: ${MODE}")
endif()

if(MODE STREQUAL "doc" OR MODE STREQUAL "help_builtin" OR
   MODE STREQUAL "doc_list" OR MODE STREQUAL "unknown_doc" OR MODE STREQUAL "repl")
    set(working_directory "${BUILD_DIR}")
endif()

execute_process(
    COMMAND "${EZ_EXECUTABLE}" ${args}
    WORKING_DIRECTORY "${working_directory}"
    ${input_file_args}
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
)

if(NOT "${result}" STREQUAL "${expected_exit}")
    message(FATAL_ERROR
        "Expected exit ${expected_exit}, got ${result}\nstdout:\n${stdout}\nstderr:\n${stderr}")
endif()

set(output "${stdout}\n${stderr}")
if(NOT output MATCHES "${expected_output}")
    message(FATAL_ERROR "Expected output matching '${expected_output}'\n${output}")
endif()

if(MODE STREQUAL "repl")
    if(NOT stdout MATCHES "10")
        message(FATAL_ERROR "Piped REPL did not evaluate input\n${stdout}")
    endif()
    if(NOT output MATCHES "used before it is defined")
        message(FATAL_ERROR "REPL :reset did not clear variables\n${output}")
    endif()
    if(stdout MATCHES ">>>")
        message(FATAL_ERROR "Piped REPL unexpectedly printed prompts\n${stdout}")
    endif()
    file(REMOVE "${input_file}")
endif()
