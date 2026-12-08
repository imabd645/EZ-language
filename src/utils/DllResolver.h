#ifndef EZ_DLL_RESOLVER_H
#define EZ_DLL_RESOLVER_H

#include <string>
#include <vector>

// ── Native library resolution for os_load_lib ────────────────────────────────
//
// os_load_lib("foo.dll") used to hand the name straight to LoadLibrary/dlopen,
// so a DLL had to be on the system search path and a bundled .exe could not
// carry its own. Resolution now goes through here. For a bare library name the
// search order is:
//
//   1. --dll-path <dir>   (repeatable; also baked in by `ez bundle --dll-path`)
//   2. EZ_DLL_PATH        (list of directories, ';' on Windows, ':' elsewhere)
//   3. DLLs embedded in the executable by `ez bundle --static`
//      (extracted once to a per-content cache directory in the temp folder)
//   4. the script's directory, and its dlls/ subfolder
//   5. the ez executable's directory, and its dlls/ subfolder
//   6. the name unchanged, so the OS loader's own rules still apply
//      (System32, PATH, ld.so cache ...)
//
// The current directory is deliberately NOT searched: a DLL planted next to
// whatever directory the user happened to launch from must not win.
//
// A name with a directory part is tried relative to the same locations; an
// absolute path is used as is. A missing extension is completed with the
// platform's (.dll / .so / .dylib).
namespace DllResolver {

// Directories from the command line (--dll-path). Relative entries are kept
// relative to the process working directory at the time they are added.
void addSearchDir(const std::string& dir);
const std::vector<std::string>& cliSearchDirs();

// Directory of the running script (or of the bundled exe).
void setScriptDir(const std::string& dir);

// Register a DLL carried inside a bundled executable.
void addEmbedded(const std::string& name, std::string bytes);
bool hasEmbedded();

// Resolve `name` to the string that should be passed to LoadLibrary/dlopen.
// Returns `name` itself when nothing better is found.
std::string resolve(const std::string& name);

// Does `name` look like a native library file name (foo.dll / libfoo.so.1 ...)?
bool looksLikeLibrary(const std::string& name);

// The directories a bundler should search for `name`, in resolution order,
// excluding the embedded set. `entryDir` is the entry script's directory.
std::string findOnDisk(const std::string& name, const std::string& entryDir,
                       const std::vector<std::string>& extraDirs);

} // namespace DllResolver

#endif // EZ_DLL_RESOLVER_H
