#ifndef EZLIB_PATH_H
#define EZLIB_PATH_H

#include <string>

// ── Interpreter-relative path resolution ─────────────────────────────────────
//
// Python-style: the standard library and globally installed packages live in
// a `lib/` directory next to the interpreter executable. Projects can also
// have their own local `lib/` directory (created by `ez install --local`);
// when resolving `use "name"`, the local project library takes priority over
// the global interpreter library so two apps can depend on different versions
// of the same package.
//
//     <exe_dir>/
//     ├── ez.exe          (or ez on POSIX)
//     └── lib/            (global packages + standard library)
//
//     <app_dir>/
//     ├── app.ez
//     ├── package.ez
//     └── lib/            (local packages, searched before global lib)

// Return the directory containing the running ez executable.
// Result always ends with a '/'.
std::string ezExeDir();

// Resolve the standard-library base directory: <exe_dir>/lib/
// The result always ends in a '/'.
std::string ezLibBase();

// Same as ezLibBase() but without the trailing separator, for callers that
// build their own paths (e.g. baseDir + "/.cache").
std::string ezLibBaseNoSlash();

// Resolve the project-local library directory: <current_working_dir>/lib/
// The result always ends in a '/'. Unlike ezLibBase(), this is computed on
// each call because the process may change its current directory. It is not
// guaranteed to exist; callers should check before installing into it.
std::string ezLocalLibBase();

// Same as ezLocalLibBase() but without the trailing separator.
std::string ezLocalLibBaseNoSlash();

#endif // EZLIB_PATH_H
