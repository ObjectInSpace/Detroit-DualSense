/* SPDX-License-Identifier: GPL-3.0-or-later
 * Additional permission under GPLv3 section 7: see LICENSE.
 * Copyright (C) 2026 amock (GitHub ObjectInSpace) */
/*
 * DualSense fix for Detroit: Become Human - stand-in libScePad.dll.
 *
 * The game reads PlayStation pads through Sony's libScePad and sorts every
 * other pad with a DirectInput check that knows only the DualShock 4
 * (054C:05C4, 054C:09CC). Its bundled libScePad (1.0.4.1, 2016) does not
 * know the DualSense, so a DualSense falls to the game's generic DirectInput
 * pad, which reads its right stick and triggers from the wrong axes.
 *
 * This DLL takes the place of the game's libScePad.dll. At load it looks for
 * the newest libScePad that Sony's PlayStation PC runtime has installed on
 * this machine (version 1.9 or later, which knows the DualSense). If it finds
 * one, it replaces the game's DirectInput check so that the DualSense and
 * DualSense Edge count as PlayStation pads, and forwards the game's pad calls
 * to Sony's library. Otherwise it forwards them to the game's original
 * library, renamed libScePad_orig.dll, and changes nothing.
 *
 * No Sony code is included or redistributed.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define DSFIX_VERSION "1.0.0"
#define DSFIX_COUNT 19
#define MIN_SONY_VERSION_MS 0x00010009u /* 1.9 */

/* Functions the game's original libScePad 1.0.4.1 exports, in thunks.S order. */
static const char *const k_names[DSFIX_COUNT] = {
    "scePadClose",
    "scePadGetControllerInformation",
    "scePadGetJackState",
    "scePadGetParticularMode",
    "scePadInit",
    "scePadIsSupportedAudioFunction",
    "scePadOpen",
    "scePadRead",
    "scePadReadState",
    "scePadResetLightBar",
    "scePadResetOrientation",
    "scePadSetAngularVelocityDeadbandState",
    "scePadSetAudioOutPath",
    "scePadSetLightBar",
    "scePadSetMotionSensorState",
    "scePadSetParticularMode",
    "scePadSetTiltCorrectionState",
    "scePadSetVibration",
    "scePadSetVolumeGain",
};

/* Read by the thunks in thunks.S. */
void *dsfix_fn[DSFIX_COUNT];

/*
 * The game's check is recognised by a fingerprint, not by its bytes, so this
 * source carries no game code. The check starts 4 bytes before the DualShock 4
 * USB id 054C:05C4 it compares against (4C 05 C4 05, an immediate operand) and
 * is 147 bytes long. A candidate is accepted only if all 147 bytes have this
 * 64-bit FNV-1a hash, so any build where the check differs is left alone.
 * Demo build of 2021-10-25: one match, at +0x5D4360.
 */
#define CHECK_LEN 147
#define CHECK_ID_OFFSET 4
#define CHECK_FNV1A64 0xE240CFB2FA1EDF28ull
static const unsigned char k_ds4_id[4] = {0x4C, 0x05, 0xC4, 0x05};

static unsigned long long fnv1a64(const unsigned char *p, size_t n)
{
    unsigned long long h = 0xCBF29CE484222325ull;
    while (n--) h = (h ^ *p++) * 0x100000001B3ull;
    return h;
}

#define JMP_LEN 14 /* jmp qword ptr [rip+0] ; dq target */

static wchar_t g_dir[MAX_PATH];  /* this DLL's folder, with trailing backslash */
static wchar_t g_sony[MAX_PATH]; /* chosen Sony libScePad, or empty */
static DWORD g_sony_ms, g_sony_ls;
static unsigned char *g_patched_at;
static unsigned char g_saved[JMP_LEN];
static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
static HANDLE g_log = INVALID_HANDLE_VALUE;

static void log_line(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    int n;
    DWORD written;
    SYSTEMTIME t;
    if (g_log == INVALID_HANDLE_VALUE) return;
    GetLocalTime(&t);
    n = snprintf(buf, sizeof buf, "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute,
                 t.wSecond, t.wMilliseconds);
    va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof buf - (size_t)n - 2, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof buf - 2) n = (int)sizeof buf - 2;
    buf[n++] = '\r';
    buf[n++] = '\n';
    WriteFile(g_log, buf, (DWORD)n, &written, NULL);
}

static void log_open(void)
{
    wchar_t path[MAX_PATH];
    if (_snwprintf(path, MAX_PATH, L"%lsDualSenseFix.log", g_dir) < 0) return;
    g_log = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, NULL);
}

/* Replacement for the game's check: DirectInput's DIDEVICEINSTANCEA in rcx. */
static unsigned char is_playstation_pad(const unsigned char *inst)
{
    static const unsigned char tail[12] = {0, 0, 0, 0, 0, 0, 'P', 'I', 'D', 'V', 'I', 'D'};
    DWORD vid_pid;
    memcpy(&vid_pid, inst + 0x14, sizeof vid_pid); /* guidProduct.Data1 = PID:VID */
    if (memcmp(inst + 0x18, tail, sizeof tail) != 0) return 0;
    switch (vid_pid) {
    case 0x05C4054Cu: /* DualShock 4 */
    case 0x09CC054Cu: /* DualShock 4, second model */
    case 0x0CE6054Cu: /* DualSense */
    case 0x0DF2054Cu: /* DualSense Edge */
        return 1;
    default:
        return 0;
    }
}

static int write_code(unsigned char *at, const unsigned char *bytes, size_t len)
{
    DWORD old, unused;
    if (!VirtualProtect(at, len, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy(at, bytes, len);
    VirtualProtect(at, len, old, &unused);
    FlushInstructionCache(GetCurrentProcess(), at, len);
    return 1;
}

static unsigned char *find_check(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    unsigned char *found = NULL;
    int hits = 0;
    WORD i;
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        unsigned char *p, *end;
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        p = base + sec->VirtualAddress;
        end = p + sec->Misc.VirtualSize;
        if ((size_t)(end - p) < CHECK_LEN) continue;
        end -= CHECK_LEN;
        for (; p <= end; ++p) {
            if (memcmp(p + CHECK_ID_OFFSET, k_ds4_id, sizeof k_ds4_id) == 0 &&
                fnv1a64(p, CHECK_LEN) == CHECK_FNV1A64) {
                found = p;
                ++hits;
            }
        }
    }
    if (hits != 1) {
        log_line("game check: %d matches; not patching", hits);
        return NULL;
    }
    return found;
}

static void patch(void)
{
    unsigned char jmp[JMP_LEN] = {0xFF, 0x25, 0, 0, 0, 0};
    unsigned char *at = find_check();
    void *target = (void *)is_playstation_pad;
    if (!at) return;
    memcpy(jmp + 6, &target, sizeof target);
    memcpy(g_saved, at, JMP_LEN);
    if (!write_code(at, jmp, JMP_LEN)) {
        log_line("game check at +0x%llX: write failed; not patching",
                 (unsigned long long)(at - (unsigned char *)GetModuleHandleW(NULL)));
        return;
    }
    g_patched_at = at;
    log_line("game check at +0x%llX patched: DualSense and DualSense Edge count as PlayStation pads",
             (unsigned long long)(at - (unsigned char *)GetModuleHandleW(NULL)));
}

static void unpatch(void)
{
    if (!g_patched_at) return;
    if (write_code(g_patched_at, g_saved, JMP_LEN)) {
        log_line("game check restored");
        g_patched_at = NULL;
    }
}

static int file_version(const wchar_t *path, DWORD *ms, DWORD *ls)
{
    DWORD handle = 0, size = GetFileVersionInfoSizeW(path, &handle);
    void *data;
    VS_FIXEDFILEINFO *ffi;
    UINT len;
    int ok = 0;
    if (!size) return 0;
    data = HeapAlloc(GetProcessHeap(), 0, size);
    if (!data) return 0;
    if (GetFileVersionInfoW(path, 0, size, data) &&
        VerQueryValueW(data, L"\\", (void **)&ffi, &len) && len >= sizeof *ffi) {
        *ms = ffi->dwFileVersionMS;
        *ls = ffi->dwFileVersionLS;
        ok = 1;
    }
    HeapFree(GetProcessHeap(), 0, data);
    return ok;
}

/* Newest libScePad under %ProgramData%\Sony Interactive Entertainment Inc\PSPC_SDK\*\*\ */
static void find_sony(void)
{
    wchar_t root[MAX_PATH], pattern[MAX_PATH], sub[MAX_PATH], candidate[MAX_PATH];
    WIN32_FIND_DATAW a, b;
    HANDLE ha, hb;
    DWORD n = GetEnvironmentVariableW(L"ProgramData", root, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    _snwprintf(pattern, MAX_PATH, L"%ls\\Sony Interactive Entertainment Inc\\PSPC_SDK\\*", root);
    ha = FindFirstFileW(pattern, &a);
    if (ha == INVALID_HANDLE_VALUE) {
        log_line("no PlayStation PC runtime found");
        return;
    }
    do {
        if (!(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || a.cFileName[0] == L'.') continue;
        _snwprintf(sub, MAX_PATH, L"%ls\\Sony Interactive Entertainment Inc\\PSPC_SDK\\%ls\\*",
                   root, a.cFileName);
        hb = FindFirstFileW(sub, &b);
        if (hb == INVALID_HANDLE_VALUE) continue;
        do {
            DWORD ms, ls;
            if (!(b.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || b.cFileName[0] == L'.') continue;
            _snwprintf(candidate, MAX_PATH,
                       L"%ls\\Sony Interactive Entertainment Inc\\PSPC_SDK\\%ls\\%ls\\libScePad.dll",
                       root, a.cFileName, b.cFileName);
            if (!file_version(candidate, &ms, &ls)) continue;
            log_line("found libScePad %u.%u.%u.%u in %ls\\%ls", HIWORD(ms), LOWORD(ms),
                     HIWORD(ls), LOWORD(ls), a.cFileName, b.cFileName);
            if (ms < MIN_SONY_VERSION_MS) continue;
            if (!g_sony[0] || ms > g_sony_ms || (ms == g_sony_ms && ls > g_sony_ls)) {
                wcsncpy(g_sony, candidate, MAX_PATH - 1);
                g_sony_ms = ms;
                g_sony_ls = ls;
            }
        } while (FindNextFileW(hb, &b));
        FindClose(hb);
    } while (FindNextFileW(ha, &a));
    FindClose(ha);
    if (g_sony[0])
        log_line("using libScePad %u.%u.%u.%u", HIWORD(g_sony_ms), LOWORD(g_sony_ms),
                 HIWORD(g_sony_ls), LOWORD(g_sony_ls));
    else
        log_line("no libScePad 1.9 or later found");
}

/* Stand-in for a function the loaded library lacks. */
static int missing_function(void)
{
    return (int)0x80920001; /* generic error */
}

static BOOL CALLBACK resolve_once(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    HMODULE lib = NULL;
    int i;
    (void)once; (void)param; (void)ctx;
    /* Sony's library only with the patch in place: without it the game would
       read a DualSense through both the library and its generic pad. */
    if (g_sony[0] && !g_patched_at)
        log_line("game check not patched; using the game's original libScePad");
    if (g_sony[0] && g_patched_at) {
        lib = LoadLibraryExW(g_sony, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (lib && !GetProcAddress(lib, "scePadReadState")) {
            FreeLibrary(lib);
            lib = NULL;
        }
        log_line(lib ? "Sony libScePad loaded" : "Sony libScePad failed to load (error %lu)",
                 GetLastError());
    }
    if (!lib) {
        wchar_t orig[MAX_PATH];
        unpatch();
        _snwprintf(orig, MAX_PATH, L"%lslibScePad_orig.dll", g_dir);
        lib = LoadLibraryW(orig);
        log_line(lib ? "game's original libScePad loaded" :
                       "game's original libScePad_orig.dll failed to load (error %lu); pads unavailable",
                 GetLastError());
    }
    for (i = 0; i < DSFIX_COUNT; ++i) {
        void *fn = lib ? (void *)GetProcAddress(lib, k_names[i]) : NULL;
        dsfix_fn[i] = fn ? fn : (void *)missing_function;
    }
    return TRUE;
}

/* Called by the thunks the first time any pad function is used. */
void dsfix_resolve(void)
{
    InitOnceExecuteOnce(&g_once, resolve_once, NULL, NULL);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        wchar_t *slash;
        DisableThreadLibraryCalls(inst);
        GetModuleFileNameW(inst, g_dir, MAX_PATH);
        slash = wcsrchr(g_dir, L'\\');
        if (slash) slash[1] = L'\0';
        log_open();
        log_line("DualSense fix " DSFIX_VERSION " loaded");
        find_sony();
        if (g_sony[0]) patch();
    }
    return TRUE;
}
