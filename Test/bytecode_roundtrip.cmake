# Run self-contained, deterministic scripts in isolated build directories.
file(MAKE_DIRECTORY "${WORK}")
configure_file("${SCRIPT}" "${WORK}/case.ez" COPYONLY)
function(run output)
    execute_process(COMMAND "${EZ_EXECUTABLE}" ${ARGN}
        WORKING_DIRECTORY "${WORK}" TIMEOUT 30
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT "${status}" STREQUAL "0")
        message(FATAL_ERROR "${SCRIPT} ${ARGN} failed (${status})\n${stdout}\n${stderr}")
    endif()
    set(${output} "${stdout}" PARENT_SCOPE)
endfunction()

run(expected case.ez)
file(REMOVE "${WORK}/case.ezc")
run(compiler_output case.ez --compile)
run(actual case.ezc)
if(NOT "${actual}" STREQUAL "${expected}")
    message(FATAL_ERROR "${SCRIPT} output differs\nSource: ${expected}\nBytecode: ${actual}")
endif()
