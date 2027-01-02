# Regression test for the `#ez-version` version requirement: scripts, modules, the
# --ignore-version escape hatch, and the .ezc round trip (EZC6 header).
if(NOT DEFINED EZ_EXECUTABLE OR NOT DEFINED SOURCE_DIR OR NOT DEFINED BUILD_DIR)
    message(FATAL_ERROR "EZ_EXECUTABLE, SOURCE_DIR and BUILD_DIR are required")
endif()

set(fx "${SOURCE_DIR}/Test/fixtures/version_pragma")
set(work "${BUILD_DIR}/version_pragma_work")
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${work}")

# run(<expected_exit> <regex-or-empty> <args...>)
function(run expected_exit expected_regex)
    execute_process(
        COMMAND "${EZ_EXECUTABLE}" ${ARGN}
        WORKING_DIRECTORY "${work}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    set(all "${out}\n${err}")
    if(NOT "${result}" STREQUAL "${expected_exit}")
        message(FATAL_ERROR "ez ${ARGN}: expected exit ${expected_exit}, got ${result}\n${all}")
    endif()
    if(NOT "${expected_regex}" STREQUAL "" AND NOT all MATCHES "${expected_regex}")
        message(FATAL_ERROR "ez ${ARGN}: expected output matching '${expected_regex}'\n${all}")
    endif()
    set(last_output "${all}" PARENT_SCOPE)
endfunction()

function(must_not_contain text)
    if(last_output MATCHES "${text}")
        message(FATAL_ERROR "Output must not contain '${text}'\n${last_output}")
    endif()
endfunction()

# Satisfied requirement runs normally; no pragma at all is unchanged.
run(0 "pragma-ok" "${fx}/ok.ez")

# Requirement above this interpreter: refused before the script runs.
run(65 "requires EZ \\^99.0" "${fx}/too_new_required.ez")
must_not_contain("must-not-run")
run(65 "older EZ release line" "${fx}/too_old_line.ez")
must_not_contain("must-not-run")
run(65 "invalid version requirement" "${fx}/malformed.ez")
# EZ block comments nest; the pragma after one is still found.
run(65 "requires EZ" "${fx}/nested_comment_header.ez")
must_not_contain("must-not-run")

# Escape hatch.
run(0 "ran-anyway" --ignore-version "${fx}/ignorable.ez")
run(0 "ran-anyway" "${fx}/ignorable.ez" --ignore-version)

# Ordinary comments that merely start with "#ez" are not pragmas, and a
# `#!` line is a shebang for tools, never a version requirement.
run(0 "plain-comment" "${fx}/plain_ez_comment.ez")
run(0 "old-form-is-just-a-comment" "${fx}/old_shebang_form.ez")

# A pragma after real code is just a comment.
run(0 "late" "${fx}/late_pragma_ignored.ez")

# Modules: a satisfied module loads; an unsatisfied one is refused at `use`.
run(0 "module-ok" "${fx}/use_ok.ez")
run(65 "VersionError" "${fx}/use_bad.ez")

# A transitive requirement must fail before the packager creates an executable.
file(COPY "${fx}/use_bad.ez" "${fx}/mod_bad.ez" DESTINATION "${work}")
file(WRITE "${work}/outer.ez" "use \"use_bad.ez\"\n")
run(1 "mod_bad.ez requires EZ" bundle outer.ez rejected.exe)
if(EXISTS "${work}/rejected.exe")
    message(FATAL_ERROR "Incompatible module produced an executable")
endif()

# Refuse to compile a script this interpreter cannot satisfy.
file(COPY "${fx}/ok.ez" "${fx}/too_new_required.ez" "${fx}/use_ok.ez" "${fx}/mod_ok.ez"
     DESTINATION "${work}")
run(65 "requires EZ" "${work}/too_new_required.ez" --compile)

# .ezc round trip: the requirement is stored in an EZC6 header and enforced.
run(0 "requires EZ \\^5.0" "${work}/ok.ez" --compile)
run(0 "pragma-ok" "${work}/ok.ezc")
file(READ "${work}/ok.ezc" magic LIMIT 4)
if(NOT magic STREQUAL "EZC6")
    message(FATAL_ERROR "Expected an EZC6 header, got '${magic}'")
endif()

# Module requirements travel with the bytecode.
run(0 "requires EZ \\^5.0" "${work}/use_ok.ez" --compile)
run(0 "module-ok" "${work}/use_ok.ezc")

# Tamper with the stored requirement (same length): the .ezc must be refused
# before any bytecode is read, unless --ignore-version is given.
file(READ "${work}/ok.ezc" hex HEX)
string(HEX "^5.0" want)
string(HEX "^9.0" patched)
string(REPLACE "${want}" "${patched}" hex_patched "${hex}")
if(hex STREQUAL hex_patched)
    message(FATAL_ERROR "Could not locate the stored requirement in ok.ezc")
endif()
file(WRITE "${work}/tamper.hex" "${hex_patched}")
# Rebuild the binary file from hex (CMake has no hex-write primitive).
set(py_script "${work}/patch.py")
file(WRITE "${py_script}"
"import sys\nopen(sys.argv[2],'wb').write(bytes.fromhex(open(sys.argv[1]).read().strip()))\n")
find_program(PYTHON3 NAMES python3 python)
if(PYTHON3)
    execute_process(COMMAND "${PYTHON3}" "${py_script}" "${work}/tamper.hex" "${work}/tamper.ezc"
                    RESULT_VARIABLE py_rc)
    if(py_rc EQUAL 0)
        run(65 "requires EZ \\^9.0" "${work}/tamper.ezc")
        must_not_contain("pragma-ok")
        run(0 "pragma-ok" --ignore-version "${work}/tamper.ezc")
    endif()
endif()

# Garbage after the magic must be rejected, never crash.
file(WRITE "${work}/short.ezc" "EZC6")
run(65 "Error decoding .ezc" "${work}/short.ezc")

message(STATUS "version pragma checks passed")
