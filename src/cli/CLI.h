#include <cstdint>
#pragma once
#include <string>
#include <vector>
int cli_main(int argc, char* argv[]);
void runRepl(bool traceExecution = false);
void runFile(const std::string& path, bool traceExecution = false);
void runWatch(const std::string& scriptPath, const std::vector<std::string>& extraArgs = {});
bool patchPESubsystem(const std::string& exePath, uint16_t newSubsystem);

void compileFileToEzc(const std::string& path);
void dumpFileToEzasm(const std::string& path);
void showHelp();
void showVersion();
bool showBuiltinDoc(const std::string& name);
void showBuiltinDocList();
bool showDocTarget(const std::string& target, std::string& error);
// How `ez bundle` treats native libraries loaded through os_load_lib.
//   dynamic (default)  nothing is embedded; the exe finds its DLLs at run time
//                      (EZ_DLL_PATH, baked --dll-path dirs, next to the exe,
//                      its dlls/ folder, then the system loader).
//   embedDlls (--static) every library the program names that can be found on
//                      disk, plus each --dll file, is embedded in the exe and
//                      extracted to a temp cache on first use.
struct BundleDllOptions {
    bool embedDlls = false;
    std::vector<std::string> extraDlls;   // --dll <file>
    std::vector<std::string> searchDirs;  // --dll-path <dir>
};
bool bundleFile(const std::string& entryScript, const std::string& outputExe, bool isGui, const std::string& iconPath,
                const BundleDllOptions& dll = BundleDllOptions());
