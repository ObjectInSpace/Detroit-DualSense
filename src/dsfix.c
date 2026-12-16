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
 * this machine, whatever its version, and forwards the game's pad calls to it.
 * It also hides the DualSense and DualSense Edge from the game's DirectInput,
 * so the game reads them only through Sony's library, as it does a DualShock 4.
 * The hiding goes through the game's DirectInput8Create import, so it does not
 * depend on the game's own code. (Hiding the pad from DirectInput this way was
 * first done by iamwill221's dualsense-support-detroit-become-human.)
 * Without a Sony runtime it forwards to the game's original library, renamed
 * libScePad_orig.dll, and hides nothing.
 *
 * No Sony code is included or redistributed.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define DSFIX_VERSION "1.0.1"
#define DSFIX_COUNT 31

/*
 * Every function name in the game's libScePad 1.0.4.1 (the first 19) and in
 * Sony's libScePad 1.10 (the other 12), in thunks.S order, so a game build that
 * uses any of them can start. A name the loaded library lacks returns an error.
 */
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
    "scePadGetContainerIdInformation",
    "scePadGetControllerBusType",
    "scePadGetControllerType",
    "scePadGetHandle",
    "scePadGetTriggerEffectState",
    "scePadInit2",
    "scePadInit3",
    "scePadIsControllerUpdateRequired",
    "scePadSetAngularVelocityBiasCorrectionState",
    "scePadSetTriggerEffect",
    "scePadSetVibrationMode",
    "scePadTerminate",
};

/* Read by the thunks in thunks.S. */
void *dsfix_fn[DSFIX_COUNT];

static wchar_t g_dir[MAX_PATH];  /* this DLL's folder, with trailing backslash */
static wchar_t g_sony[MAX_PATH]; /* chosen Sony libScePad, or empty */
static DWORD g_sony_ms, g_sony_ls;
static volatile LONG g_using_sony; /* Sony's library is loaded: hide the DualSense */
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

/* DualSense or DualSense Edge, from DirectInput's guidProduct ("PIDVID" form). */
static int is_dualsense(const GUID *product)
{
    static const unsigned char tail[8] = {0, 0, 'P', 'I', 'D', 'V', 'I', 'D'};
    if (memcmp(product->Data4, tail, sizeof tail) != 0 || product->Data2 || product->Data3)
        return 0;
    return product->Data1 == 0x0CE6054Cu || product->Data1 == 0x0DF2054Cu;
}

/*
 * DirectInput hiding. IDirectInput8 (A and W share the layout): vtable slot 3
 * is CreateDevice, slot 4 EnumDevices. DIDEVICEINSTANCE (A and W): guidInstance
 * at +4, guidProduct at +20.
 */
typedef HRESULT (WINAPI *create_di_t)(HINSTANCE, DWORD, REFIID, void **, void *);
typedef BOOL (CALLBACK *enum_cb_t)(const void *inst, void *ref);
typedef HRESULT (STDMETHODCALLTYPE *enum_devices_t)(void *self, DWORD type, enum_cb_t cb,
                                                    void *ref, DWORD flags);
typedef HRESULT (STDMETHODCALLTYPE *create_device_t)(void *self, REFGUID guid, void **dev,
                                                     void *outer);
#define DIERR_DEVICENOTREG_ ((HRESULT)0x80040154)

static create_di_t g_create_di;
static struct {
    void **vt;
    enum_devices_t enum_devices;
    create_device_t create_device;
} g_vt[2];
static GUID g_hidden[8];
static int g_hidden_count;

static int vt_index(void *self)
{
    void **vt = *(void ***)self;
    int i;
    for (i = 0; i < 2; ++i)
        if (g_vt[i].vt == vt) return i;
    return -1;
}

struct enum_ctx { enum_cb_t cb; void *ref; };

static BOOL CALLBACK enum_filter(const void *inst, void *ref)
{
    struct enum_ctx *ctx = ref;
    const GUID *instance = (const GUID *)((const unsigned char *)inst + 4);
    const GUID *product = (const GUID *)((const unsigned char *)inst + 20);
    if (g_using_sony && is_dualsense(product)) {
        int i, known = 0;
        for (i = 0; i < g_hidden_count; ++i)
            if (IsEqualGUID(&g_hidden[i], instance)) known = 1;
        if (!known && g_hidden_count < 8) {
            g_hidden[g_hidden_count++] = *instance;
            log_line("DirectInput: DualSense hidden (read through Sony's libScePad)");
        }
        return TRUE; /* DIENUM_CONTINUE: skip it */
    }
    return ctx->cb(inst, ctx->ref);
}

static HRESULT STDMETHODCALLTYPE enum_devices_hook(void *self, DWORD type, enum_cb_t cb,
                                                   void *ref, DWORD flags)
{
    struct enum_ctx ctx = {cb, ref};
    int i = vt_index(self);
    if (i < 0) return E_FAIL;
    if (!cb) return g_vt[i].enum_devices(self, type, cb, ref, flags);
    return g_vt[i].enum_devices(self, type, enum_filter, &ctx, flags);
}

static HRESULT STDMETHODCALLTYPE create_device_hook(void *self, REFGUID guid, void **dev,
                                                    void *outer)
{
    int i = vt_index(self), j;
    if (i < 0) return E_FAIL;
    for (j = 0; guid && g_using_sony && j < g_hidden_count; ++j) {
        if (IsEqualGUID(&g_hidden[j], guid)) {
            if (dev) *dev = NULL;
            return DIERR_DEVICENOTREG_;
        }
    }
    return g_vt[i].create_device(self, guid, dev, outer);
}

static void dsfix_resolve_internal(void);

static HRESULT WINAPI create_di_hook(HINSTANCE inst, DWORD version, REFIID riid, void **out,
                                     void *outer)
{
    HRESULT hr;
    dsfix_resolve_internal(); /* decide now whether Sony's library is in use */
    hr = g_create_di(inst, version, riid, out, outer);
    if (SUCCEEDED(hr) && out && *out && g_using_sony) {
        void **vt = **(void ****)out;
        int i, slot = -1;
        for (i = 0; i < 2; ++i) {
            if (g_vt[i].vt == vt) { slot = -2; break; }
            if (!g_vt[i].vt && slot == -1) slot = i;
        }
        if (slot >= 0) {
            DWORD old, unused;
            if (VirtualProtect(&vt[3], 2 * sizeof(void *), PAGE_READWRITE, &old)) {
                g_vt[slot].create_device = (create_device_t)vt[3];
                g_vt[slot].enum_devices = (enum_devices_t)vt[4];
                g_vt[slot].vt = vt;
                vt[3] = (void *)create_device_hook;
                vt[4] = (void *)enum_devices_hook;
                VirtualProtect(&vt[3], 2 * sizeof(void *), old, &unused);
                log_line("DirectInput: device list filtered");
            } else {
                log_line("DirectInput: could not filter the device list (error %lu)",
                         GetLastError());
            }
        }
    }
    return hr;
}

/* Point the game's DirectInput8Create import at create_di_hook. */
static void hook_dinput_import(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *imp;
    if (!dir.VirtualAddress) return;
    for (imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress); imp->Name; ++imp) {
        IMAGE_THUNK_DATA *names, *iat;
        if (_stricmp((const char *)(base + imp->Name), "DINPUT8.dll") != 0) continue;
        if (!imp->OriginalFirstThunk) continue;
        names = (IMAGE_THUNK_DATA *)(base + imp->OriginalFirstThunk);
        iat = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++iat) {
            IMAGE_IMPORT_BY_NAME *ibn;
            DWORD old, unused;
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            ibn = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
            if (strcmp((const char *)ibn->Name, "DirectInput8Create") != 0) continue;
            if (!VirtualProtect(&iat->u1.Function, sizeof(void *), PAGE_READWRITE, &old)) break;
            g_create_di = (create_di_t)iat->u1.Function;
            iat->u1.Function = (ULONG_PTR)create_di_hook;
            VirtualProtect(&iat->u1.Function, sizeof(void *), old, &unused);
            log_line("DirectInput8Create import hooked");
            return;
        }
    }
    log_line("no DirectInput8Create import found; DualSense not hidden from DirectInput");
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
        log_line("no Sony libScePad found");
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
    if (g_sony[0]) {
        lib = LoadLibraryExW(g_sony, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (lib && !GetProcAddress(lib, "scePadReadState")) {
            FreeLibrary(lib);
            lib = NULL;
        }
        log_line(lib ? "Sony libScePad loaded" : "Sony libScePad failed to load (error %lu)",
                 GetLastError());
        if (lib) InterlockedExchange(&g_using_sony, 1);
    }
    if (!lib) {
        wchar_t orig[MAX_PATH];
        _snwprintf(orig, MAX_PATH, L"%lslibScePad_orig.dll", g_dir);
        lib = LoadLibraryW(orig);
        log_line(lib ? "game's original libScePad loaded; DualSense not hidden" :
                       "game's original libScePad_orig.dll failed to load (error %lu); pads unavailable",
                 GetLastError());
    }
    for (i = 0; i < DSFIX_COUNT; ++i) {
        void *fn = lib ? (void *)GetProcAddress(lib, k_names[i]) : NULL;
        dsfix_fn[i] = fn ? fn : (void *)missing_function;
    }
    return TRUE;
}

static void dsfix_resolve_internal(void)
{
    InitOnceExecuteOnce(&g_once, resolve_once, NULL, NULL);
}

/* Called by the thunks the first time any pad function is used. */
void dsfix_resolve(void)
{
    dsfix_resolve_internal();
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
        if (g_sony[0]) hook_dinput_import();
    }
    return TRUE;
}
