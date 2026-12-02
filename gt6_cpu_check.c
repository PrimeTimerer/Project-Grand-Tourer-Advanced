/* [GT6 0232] The executable's real entry point: asks the CPU and the OS whether this build can run at all, before any
 * code of the port runs.
 *
 * Everything else in GT6Recomp.exe is compiled for x86-64-v3 (AVX2, FMA, BMI1/2, LZCNT, MOVBE, POPCNT, F16C; see
 * GT6_PPU_ARCH in CMakeLists.txt), and the compiler may put such an instruction anywhere - also into a static initializer
 * that runs before main(). On a CPU without them the process died with 0xC000001D (STATUS_ILLEGAL_INSTRUCTION) and no
 * word of explanation (public issue #26). So the linker's /ENTRY points here: this file is the one source compiled WITHOUT
 * those instruction sets (per-file options in CMakeLists.txt), it uses no C library, and only when the CPU has everything
 * does it hand over to the CRT's own start-up (mainCRTStartup: the exe is a console program).
 *
 * Missing something: a message box naming it (not with GT6_CPU_CHECK_QUIET=1, which the launcher sets - it shows its own
 * message), a line on stderr, and the exit code GT6_CPU_EXIT. GT6_CPU_CHECK=0 skips the check (for a CPU that the check
 * misjudges; then a real missing instruction still ends as 0xC000001D).
 *
 * Keep this file free of anything that needs the CRT: no printf, no memcpy of structs (clang may call it), no arrays
 * with initializers that become memcpy, no stack protector. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>

#define GT6_CPU_EXIT 0xC0475401u   /* "GT" 5401: the launcher knows this code (Diagnosis, setup) */

extern unsigned long mainCRTStartup(void);

static unsigned long long gt6_xgetbv0(void)
{
    unsigned int lo, hi;
    __asm__ volatile(".byte 0x0f, 0x01, 0xd0" : "=a"(lo), "=d"(hi) : "c"(0));   /* xgetbv, without needing -mxsave */
    return ((unsigned long long)hi << 32) | lo;
}

static char* gt6_put(char* p, const char* s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

static void gt6_add(char** p, int* n, const char* name)
{
    if (*n)
        *p = gt6_put(*p, ", ");
    *p = gt6_put(*p, name);
    (*n)++;
}

/* the names of what is missing, ", "-separated, into out; returns how many */
static int gt6_missing(char* out)
{
    int r1[4], r7[4], re[4], top, topext, n = 0, osavx = 0;
    char* p = out;
    r7[0] = r7[1] = r7[2] = r7[3] = 0;
    re[0] = re[1] = re[2] = re[3] = 0;
    __cpuid(r1, 0);
    top = r1[0];
    __cpuid(r1, 0x80000000);
    topext = r1[0];
    __cpuid(r1, 1);
    if (top >= 7)
        __cpuidex(r7, 7, 0);
    if (topext >= (int)0x80000001)
        __cpuid(re, 0x80000001);
    if (r1[2] & (1 << 27))   /* OSXSAVE: XGETBV may be used */
        osavx = (gt6_xgetbv0() & 6u) == 6u;   /* the OS saves XMM + YMM state */
    if (!(r1[2] & (1 << 28)))
        gt6_add(&p, &n, "AVX");
    else if (!osavx)
        gt6_add(&p, &n, "AVX (not enabled by the operating system)");
    if (!(r7[1] & (1 << 5)))  gt6_add(&p, &n, "AVX2");
    if (!(r1[2] & (1 << 12))) gt6_add(&p, &n, "FMA");
    if (!(r7[1] & (1 << 3)))  gt6_add(&p, &n, "BMI1");
    if (!(r7[1] & (1 << 8)))  gt6_add(&p, &n, "BMI2");
    if (!(re[2] & (1 << 5)))  gt6_add(&p, &n, "LZCNT");
    if (!(r1[2] & (1 << 22))) gt6_add(&p, &n, "MOVBE");
    if (!(r1[2] & (1 << 29))) gt6_add(&p, &n, "F16C");
    if (!(r1[2] & (1 << 23))) gt6_add(&p, &n, "POPCNT");
    *p = 0;
    return n;
}

static int gt6_env_is(const wchar_t* name, wchar_t want)
{
    wchar_t v[4];
    DWORD n = GetEnvironmentVariableW(name, v, 4);
    return n == 1 && v[0] == want;
}

static void gt6_ascii_to_wide(wchar_t* w, const char* a)
{
    while ((*w++ = (wchar_t)(unsigned char)*a++)) {}
}

unsigned long gt6_cpu_entry(void)
{
    char list[256];
    if (!gt6_env_is(L"GT6_CPU_CHECK", L'0') && gt6_missing(list) > 0)
    {
        char line[512];
        wchar_t wide[768];
        char* p = line;
        DWORD wrote;
        HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
        p = gt6_put(p, "GT6 CPU check: this CPU or operating system lacks: ");
        p = gt6_put(p, list);
        p = gt6_put(p, "\r\n");
        if (err != NULL && err != INVALID_HANDLE_VALUE)
            WriteFile(err, line, (DWORD)(p - line), &wrote, NULL);
        if (!gt6_env_is(L"GT6_CPU_CHECK_QUIET", L'1'))
        {
            char text[768];
            char* q = text;
            q = gt6_put(q, "This build of the GT6 PC port needs a CPU of about 2013 or newer (Intel Core 4th generation \"Haswell\" "
                           "or later, AMD Ryzen or later) with AVX2 and the instructions that come with it.\r\n\r\nMissing here: ");
            q = gt6_put(q, list);
            q = gt6_put(q, "\r\n\r\nThe game cannot run on this PC.");
            *q = 0;
            gt6_ascii_to_wide(wide, text);
            MessageBoxW(NULL, wide, L"GT6 - this CPU is not supported", MB_OK | MB_ICONERROR);
        }
        ExitProcess(GT6_CPU_EXIT);
    }
    return mainCRTStartup();
}
