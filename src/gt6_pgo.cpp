// [GT6 0132] Profile-guided optimisation, the instrumented build only (CMake GT6_PGO=GEN). A test run ends by stopping
// the process, and a stopped process writes no profile at exit - so this thread writes the counters to the profile
// file (default_*.profraw in the working directory, or LLVM_PROFILE_FILE) every 20 seconds.
#ifdef GT6_PGO_GEN
#include <windows.h>
#include <cstdlib>
#include <cstring>

extern "C" int __llvm_profile_write_file(void);
extern "C" void __llvm_profile_reset_counters(void);

namespace {
DWORD WINAPI pgoThread(void*)
{
    /* [GT6 0262b] Clang's default default_%m.profraw merges the existing disk
     * file into the live in-memory counters on every __llvm_profile_write_file().
     * Without resetting after a merge flush, early boot/prewarm counters double
     * every 20 s (2^15 = 32768x), starving mid-race hot paths in PGO. */
    const char* env = std::getenv("LLVM_PROFILE_FILE");
    const bool mergeMode = (!env || !*env || std::strstr(env, "%m") != nullptr);
    for (;;) {
        Sleep(20000);
        if (__llvm_profile_write_file() == 0 && mergeMode)
            __llvm_profile_reset_counters();
    }
}
struct PgoStart {
    PgoStart() { CloseHandle(CreateThread(nullptr, 0, pgoThread, nullptr, 0, nullptr)); }
} g_pgoStart;
}   // namespace
#endif
