cmake_minimum_required(VERSION 3.10)
project(EZLanguage CXX)
include(CTest)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED True)

# Embed the builtin catalog so `ez doc` works from an installed executable
# without depending on the caller's working directory or a separate data file.
set(EZ_BUILTINS_DOC_FILE "${CMAKE_SOURCE_DIR}/BUILTINS.md")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${EZ_BUILTINS_DOC_FILE}")
file(READ "${EZ_BUILTINS_DOC_FILE}" EZ_BUILTINS_DOC)
string(SHA256 EZ_BUILTINS_DOC_HASH "${EZ_BUILTINS_DOC}")
string(SUBSTRING "${EZ_BUILTINS_DOC_HASH}" 0 14 EZ_BUILTINS_DOC_HASH_SHORT)
set(EZ_BUILTINS_DOC_DELIMITER "EZ${EZ_BUILTINS_DOC_HASH_SHORT}")
set(EZ_GENERATED_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${EZ_GENERATED_INCLUDE_DIR}")
file(WRITE "${EZ_GENERATED_INCLUDE_DIR}/BuiltinDocs.h"
    "#pragma once\ninline constexpr char EZ_BUILTINS_DOC[] = R\"${EZ_BUILTINS_DOC_DELIMITER}(${EZ_BUILTINS_DOC})${EZ_BUILTINS_DOC_DELIMITER}\";\n")

# Optimization flags.
#
# -flto and -fomit-frame-pointer were REMOVED, and -fasynchronous-unwind-tables
# added, to make C++ exception unwinding reliable.
#
# Symptom: an EZ runtime error (e.g. indexing nil) inside an FFI callback that
# runs via the libuv event loop -- exactly how every ezweb request handler is
# invoked -- crashed the process with an access violation, even though the error
# was caught in EZ. gdb showed the C++ exception thrown by runtimeError()
# unwinding straight past run()'s and callFunction()'s catch handlers (both were
# skipped) up to a null landing pad, with LTO clones ('.lto_priv.0') on the
# stack. LTO had produced private clones of the exception path with broken
# unwind/landing-pad tables, so the personality routine could not find the
# handler when the throw originated deep in the computed-goto dispatch under the
# event-loop call chain. It worked synchronously only because that path used the
# un-cloned functions.
#
# -O3 -funroll-loops still applies; the measured throughput difference from
# dropping LTO here is small, and correct exception handling is not optional
# for a language with try/catch.

# CPU baseline for the produced binary.
#
# This was -march=native, which tunes for the CPU of the machine running the
# build and emits instructions older CPUs lack. Such a binary runs locally and
# dies with an illegal-instruction crash on any older machine, before main()
# and with no diagnostic -- invisible until a user reports it. The default is
# therefore a baseline, not the build host.
#
# x86-64-v2 = SSE3/SSSE3/SSE4.1/SSE4.2/POPCNT: Intel Nehalem (2008) and AMD
# Bulldozer (2011) onward, covering every machine that runs Windows 10 or 11.
#
# For a local, non-distributed build:  cmake -DEZ_ARCH=native ..
set(EZ_ARCH "x86-64-v2" CACHE STRING
    "Target CPU for -march. Use 'native' only for builds you will not distribute.")

if(CMAKE_SYSTEM_PROCESSOR MATCHES "(x86_64|AMD64|amd64)")
    message(STATUS "Building for -march=${EZ_ARCH}")
    set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=${EZ_ARCH} -funroll-loops -fasynchronous-unwind-tables")
else()
    message(STATUS "Building for ${CMAKE_SYSTEM_PROCESSOR} (skipping -march=${EZ_ARCH})")
    set(CMAKE_CXX_FLAGS_RELEASE "-O3 -funroll-loops -fasynchronous-unwind-tables")
endif()

# Defines
add_definitions(-DCURL_STATICLIB)

# Include directories
include_directories(src)

if(WIN32)
    if(NOT DEFINED MSYS2_PREFIX)
        if(DEFINED ENV{MSYS2_PREFIX})
            set(MSYS2_PREFIX $ENV{MSYS2_PREFIX})
        else()
            set(MSYS2_PREFIX "C:/msys64/mingw64")
        endif()
    endif()
    if(EXISTS "${MSYS2_PREFIX}/include")
        include_directories("${MSYS2_PREFIX}/include")
        link_directories("${MSYS2_PREFIX}/lib")
        message(STATUS "Using MinGW prefix: ${MSYS2_PREFIX}")
    else()
        message(WARNING "MSYS2_PREFIX '${MSYS2_PREFIX}' has no include/ directory; "
                        "set -DMSYS2_PREFIX=<path-to>/mingw64 if the build cannot find libffi/libuv/curl.")
    endif()
endif()

if(APPLE)
    if(EXISTS "/opt/homebrew/include")
        include_directories("/opt/homebrew/include")
        link_directories("/opt/homebrew/lib")
    endif()
    if(EXISTS "/usr/local/include")
        include_directories("/usr/local/include")
        link_directories("/usr/local/lib")
    endif()
    # Keg-only packages (Homebrew on ARM)
    if(EXISTS "/opt/homebrew/opt/libffi/include")
        include_directories("/opt/homebrew/opt/libffi/include")
        link_directories("/opt/homebrew/opt/libffi/lib")
    endif()
    if(EXISTS "/opt/homebrew/opt/curl/include")
        include_directories("/opt/homebrew/opt/curl/include")
        link_directories("/opt/homebrew/opt/curl/lib")
    endif()
    # Keg-only packages (Homebrew on Intel)
    if(EXISTS "/usr/local/opt/libffi/include")
        include_directories("/usr/local/opt/libffi/include")
        link_directories("/usr/local/opt/libffi/lib")
    endif()
    if(EXISTS "/usr/local/opt/curl/include")
        include_directories("/usr/local/opt/curl/include")
        link_directories("/usr/local/opt/curl/lib")
    endif()
endif()
# Gather all source files explicitly
set(SOURCES
    src/main.cpp
    src/testing/TestRunner.cpp
    src/builtins/Builtins.cpp
    src/builtins/buffer/Buffer.cpp
    src/builtins/core/Concurrency.cpp
    src/builtins/io/Console.cpp
    src/builtins/core/Core.cpp
    src/builtins/data/Array.cpp
    src/builtins/data/CSV.cpp
    src/builtins/data/Dict.cpp
    src/builtins/data/FP.cpp
    src/builtins/data/JSON.cpp
    src/builtins/data/Type.cpp
    src/builtins/FFI/FFI.cpp
    src/builtins/FFI/FFINamespaces.cpp
    src/builtins/FFI/FFISupport.cpp
    src/builtins/FFI/FFIMemory.cpp
    src/builtins/FFI/FFICall.cpp
    src/builtins/FFI/FFICallback.cpp
    src/builtins/FFI/FFIStruct.cpp
    src/builtins/core/GC.cpp
    src/builtins/core/VM.cpp
    src/builtins/core/Process.cpp
    src/builtins/core/Exceptions.cpp
    src/builtins/time/Time.cpp
    src/builtins/net/Http.cpp
    src/builtins/io/IO.cpp
    src/builtins/io/File.cpp
    src/builtins/math/Math.cpp
    src/builtins/net/Net.cpp
    src/builtins/net/Sockets.cpp
    src/builtins/string/String.cpp
    src/builtins/string/Regex.cpp
    src/builtins/string/Encoding.cpp
    src/builtins/time/DateTime.cpp
    src/builtins/time/Timer.cpp
    src/bytecode/Bytecode.cpp
    src/bytecode/serializer/BytecodeSerializer.cpp
    src/cli/CLI.cpp
    src/cli/Packager.cpp
    src/cli/PermissionScanner.cpp
    src/cli/REPL.cpp
    src/compiler/BytecodeCompiler.cpp
    src/compiler/BytecodeCompilerExpr.cpp
    src/compiler/BytecodeCompilerStmt.cpp
    src/eventloop/EventLoop.cpp
    src/gc/CycleCollector.cpp
    src/lexer/Lexer.cpp
    src/parser/Parser.cpp
    src/parser/ParserExpr.cpp
    src/parser/ParserStmt.cpp
    src/runtime/Runtime.cpp
    src/runtime/SecurityPolicy.cpp
    src/typechecker/TypeChecker.cpp
    src/typechecker/TypeCheckerExpr.cpp
    src/typechecker/TypeCheckerStmt.cpp
    src/utils/DllResolver.cpp
    src/utils/EzLibPath.cpp
    src/vm/BytecodeVM.cpp
    src/vm/BytecodeVMExecute.cpp
    src/vm/BytecodeVMObjects.cpp
)

# Create the executable
add_executable(ez ${SOURCES})
target_include_directories(ez PRIVATE "${EZ_GENERATED_INCLUDE_DIR}")

if(WIN32)
    # Static linking flags
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static -static-libgcc -static-libstdc++ -Wl,--subsystem,console")

    # Link directories
    link_directories(C:/msys64/mingw64/lib)

    # Basic libraries
    target_link_libraries(ez PRIVATE ffi uv)

    # Static libraries (curl and dependencies)
    target_link_libraries(ez PRIVATE
        -Wl,-Bstatic curl ssh2 nghttp2 ngtcp2 ngtcp2_crypto_ossl nghttp3 brotlidec brotlicommon zstd idn2 psl iconv unistring ssl crypto z
    )

    # Dynamic Windows libraries (Windows only)
    target_link_libraries(ez PRIVATE
        # Newer static libuv builds use WaitOnAddress/WakeByAddressSingle.
        # MinGW provides these through its Synchronization import library.
        -Wl,-Bdynamic synchronization ws2_32 wldap32 bcrypt crypt32 secur32 iphlpapi userenv psapi dbghelp
        dwmapi uxtheme gdi32 user32 comdlg32 comctl32 ole32
    )
    
    # Add GUI sources
    target_sources(ez PRIVATE
        src/gui/GUI_Core.cpp
        src/gui/GUI_Dialogs.cpp
        src/gui/GUI_Drawing.cpp
        src/gui/GUI_Menu.cpp
        src/gui/GUI_Widgets.cpp
    )

    # MUST STAY LAST. g++ appends libstdc++ and libwinpthread after everything
    # listed here, so whichever -B mode the link line ends in decides how they
    # resolve. Ending on the -Wl,-Bdynamic block above silently defeated the
    # -static-libstdc++ in CMAKE_EXE_LINKER_FLAGS, and ez.exe imported
    # libstdc++-6.dll and libwinpthread-1.dll -- so every built .exe, bundled ones
    # included, needed those two DLLs beside it to start.
    # Verify after changing anything here:
    #   objdump -p ez.exe | grep -i "DLL Name"
    # Only Windows system DLLs should be listed.
    target_link_libraries(ez PRIVATE
        -Wl,-Bstatic stdc++ winpthread
    )
else()
    target_link_libraries(ez PRIVATE ffi uv curl ssl crypto dl pthread)
endif()

# Copy standard library (lib/) directory next to the built interpreter executable
add_custom_command(TARGET ez POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/lib"
        "$<TARGET_FILE_DIR:ez>/lib"
    COMMENT "Copying standard library (lib/) directory next to ez binary"
)

if(BUILD_TESTING)
    function(add_bytecode_roundtrip script)
        get_filename_component(name "${script}" NAME_WE)
        add_test(NAME "bytecode_${name}"
            COMMAND "${CMAKE_COMMAND}"
                "-DEZ_EXECUTABLE=$<TARGET_FILE:ez>"
                "-DSCRIPT=${CMAKE_SOURCE_DIR}/Test/${script}"
                "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/roundtrip/${name}"
                -P "${CMAKE_SOURCE_DIR}/Test/bytecode_roundtrip.cmake")
    endfunction()
    add_bytecode_roundtrip(test_gc_dispatch_temporaries.ez)
    add_bytecode_roundtrip(test_constant_pool.ez)
    add_bytecode_roundtrip(test_worker_inline_caches.ez)
    add_bytecode_roundtrip(test_default_initializer_exception_edges.ez)
    add_bytecode_roundtrip(test_default_parameter_order_edges.ez)
    add_bytecode_roundtrip(test_tco_tail_arguments.ez)
    add_bytecode_roundtrip(HandwrittenTests/call_kwarg_defaults.ez)
    add_bytecode_roundtrip(HandwrittenTests/oop_62_nil_default_field.ez)
    add_bytecode_roundtrip(HandwrittenTests/oop_62_structs_enums.ez)

    add_bytecode_roundtrip(HandwrittenTests/bug_cached.ez)
    add_bytecode_roundtrip(HandwrittenTests/bug_cached_inherited.ez)
    add_bytecode_roundtrip(HandwrittenTests/decorator_56_builtins.ez)
    add_bytecode_roundtrip(HandwrittenTests/decorator_57_cached_edge.ez)
    add_bytecode_roundtrip(HandwrittenTests/oop_63_decorators.ez)
    add_bytecode_roundtrip(HandwrittenTests/oop_64_method_shadow_cache.ez)

    function(add_cli_smoke_test name mode)
        add_test(NAME ${name}
            COMMAND "${CMAKE_COMMAND}"
                "-DEZ_EXECUTABLE=$<TARGET_FILE:ez>"
                "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
                "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}"
                "-DMODE=${mode}"
                -P "${CMAKE_SOURCE_DIR}/Test/cli_smoke.cmake")
    endfunction()

    add_cli_smoke_test(cli_help help)
    add_cli_smoke_test(cli_command_help command_help)
    add_cli_smoke_test(cli_builtin_doc doc)
    add_cli_smoke_test(cli_builtin_doc_alias doc_alias)
    add_cli_smoke_test(cli_builtin_class_doc doc_class)
    add_cli_smoke_test(cli_builtin_file_class_doc doc_file_class)
    add_cli_smoke_test(cli_ffi_namespaced_doc doc_ffi_namespace)
    add_cli_smoke_test(cli_buffer_namespace_doc doc_buffer_namespace)
    add_cli_smoke_test(cli_ffi_namespace_permissions ffi_permissions)
    add_cli_smoke_test(cli_help_builtin_doc help_builtin)
    add_cli_smoke_test(cli_builtin_doc_list doc_list)
    add_cli_smoke_test(cli_ffi_namespaces_attributes ffi_migration)
    add_cli_smoke_test(cli_unknown_builtin_doc unknown_doc)
    add_cli_smoke_test(cli_user_task_doc user_doc)
    add_cli_smoke_test(cli_missing_task_doc missing_user_doc)
    add_cli_smoke_test(cli_doctor doctor)
    add_cli_smoke_test(cli_error_explanation explain)
    add_cli_smoke_test(cli_module_error_explanation module_explain)
    add_cli_smoke_test(cli_error_explanation_list explain_list)
    add_cli_smoke_test(cli_unknown_error_explanation unknown_explain)
    add_cli_smoke_test(cli_global_options_before_command shifted_arguments)
    add_cli_smoke_test(cli_test_command_global_options shifted_test)
    add_cli_smoke_test(cli_unknown_option unknown_option)
    add_cli_smoke_test(cli_command_suggestion command_suggestion)
    add_cli_smoke_test(cli_piped_repl_commands repl)
    add_test(NAME iterator_protocol
        COMMAND "${CMAKE_COMMAND}"
            "-DEZ_EXECUTABLE=$<TARGET_FILE:ez>"
            "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
            "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_SOURCE_DIR}/Test/iterator_smoke.cmake")
    add_test(NAME module_typecheck
        COMMAND "${CMAKE_COMMAND}"
            "-DEZ_EXECUTABLE=$<TARGET_FILE:ez>"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/module_typecheck"
            -P "${CMAKE_SOURCE_DIR}/Test/module_typecheck.cmake")
    add_test(NAME version_pragma
        COMMAND "${CMAKE_COMMAND}"
            "-DEZ_EXECUTABLE=$<TARGET_FILE:ez>"
            "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
            "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_SOURCE_DIR}/Test/version_pragma_smoke.cmake")
    add_test(NAME iterator_collection_edges
        COMMAND "$<TARGET_FILE:ez>" "${CMAKE_SOURCE_DIR}/Test/test_iterator_collection_edges.ez")
    add_test(NAME iterator_model_protocol
        COMMAND "$<TARGET_FILE:ez>" "${CMAKE_SOURCE_DIR}/Test/test_iterator_model_protocol.ez")
    set_tests_properties(iterator_collection_edges iterator_model_protocol
        PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME tail_call_argument_handling
        COMMAND "$<TARGET_FILE:ez>" "${CMAKE_SOURCE_DIR}/Test/test_tco_tail_arguments.ez")
    set_tests_properties(tail_call_argument_handling
        PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    set(iterator_edge_test_scripts
        test_iterator_array_nested.ez
        test_iterator_array_control.ez
        test_iterator_range_directions.ez
        test_iterator_range_large.ez
        test_iterator_range_materialize_cap.ez
        test_iterator_string_codepoints.ez
        test_iterator_dictionary_nil_values.ez
        test_iterator_dictionary_mutation.ez
        test_iterator_model_async_iter.ez
        test_iterator_model_stop_sentinel.ez
        test_iterator_model_iter_validation.ez
        test_iterator_model_async_rejected.ez
        test_iterator_nested_async.ez
    )
    foreach(script IN LISTS iterator_edge_test_scripts)
        get_filename_component(test_name "${script}" NAME_WE)
        add_test(NAME "${test_name}"
            COMMAND "$<TARGET_FILE:ez>" "${CMAKE_SOURCE_DIR}/Test/${script}")
        set_tests_properties("${test_name}"
            PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    endforeach()
endif()



