#include <windows.h>
#include <mmsystem.h>
#include <d3d9.h>
#include <cstdint>
#include <cstring>
#include <algorithm>

static int g_FPSLimit = 120;
static bool g_VSync = true;
static HMODULE g_RealDInput8 = nullptr;
static uintptr_t g_ModuleBase = 0;

extern "C" {
    uintptr_t g_OrigPlayerPhysFn = 0, g_OrigBuildPPFn = 0, g_OrigFrameTickFn = 0, g_OrigPhysWorldFn = 0;
    D3DPRESENT_PARAMETERS* g_pGlobalPP = nullptr;
    float *g_pEngineFrameDt = nullptr, *g_pPhysicsTimeScale = nullptr, *g_pShowtimeTimeScale = nullptr;
    uintptr_t g_EngineWorldBase = 0;

    void hkMainLoopFrameTickStub();
    void hkCapturePhysWorldStub();
    void hkBuildPresentParamsStub();
    void hkPlayerPhysicsStub();
}

typedef HRESULT(WINAPI* DirectInput8Create_t)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
static DirectInput8Create_t oDirectInput8Create = nullptr;

void LoadOrCreateConfig() {
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (char* s = strrchr(path, '\\')) strcpy_s(s + 1, MAX_PATH - (s - path + 1), "dinput8.ini");
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) {
        WritePrivateProfileStringA("Settings", "FPSLimit", "120", path);
        WritePrivateProfileStringA("Settings", "VSync", "1", path);
    }
    g_FPSLimit = std::max(60, std::min(120, (int)GetPrivateProfileIntA("Settings", "FPSLimit", 120, path)));
    g_VSync = GetPrivateProfileIntA("Settings", "VSync", 1, path) != 0;
}

UINT GetMonitorRefreshRate() {
    DEVMODEA dm = {}; dm.dmSize = sizeof(dm);
    return (EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 0) ? dm.dmDisplayFrequency : 60;
}

extern "C" void __stdcall ConfigurePresentParams(D3DPRESENT_PARAMETERS* pp) {
    if (!pp) return;
    pp->FullScreen_RefreshRateInHz = pp->Windowed ? 0 : GetMonitorRefreshRate();
    pp->PresentationInterval = g_VSync ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
}

extern "C" void __stdcall PaceAndMeasureMainLoop(uintptr_t worldBase) {
    if (worldBase) g_EngineWorldBase = worldBase;
    static LARGE_INTEGER freq = {}, last = {};
    if (!freq.QuadPart) {
        QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&last);
        float initDt = 1.0f / static_cast<float>(g_FPSLimit);
        if (g_pEngineFrameDt) *g_pEngineFrameDt = initDt;
        if (g_EngineWorldBase) *reinterpret_cast<float*>(g_EngineWorldBase + 0x9F72EC) = initDt;
        return;
    }
    const double minTime = 1.0 / g_FPSLimit;
    const bool cap = !g_VSync || (GetMonitorRefreshRate() > static_cast<UINT>(g_FPSLimit));
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    double dt = double(now.QuadPart - last.QuadPart) / freq.QuadPart;
    if (cap) {
        while (dt < minTime) {
            if (minTime - dt > 0.0015) Sleep(1);
            QueryPerformanceCounter(&now);
            dt = double(now.QuadPart - last.QuadPart) / freq.QuadPart;
        }
    }
    last = now;
    float clampedDt = static_cast<float>(std::max(1.0 / 300.0, std::min(1.0 / 20.0, dt)));
    if (g_pEngineFrameDt) *g_pEngineFrameDt = clampedDt;
    if (g_EngineWorldBase) *reinterpret_cast<float*>(g_EngineWorldBase + 0x9F72EC) = clampedDt;
}

extern "C" int __stdcall PreparePlayerPhysicsTick(float* pDt) {
    static LARGE_INTEGER freq = {}, last = {};
    static double acc = 0.0;

    uintptr_t pPlayerCar = pDt ? *reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(pDt) - 8) : 0;
    uintptr_t w0 = pPlayerCar ? *reinterpret_cast<uintptr_t*>(pPlayerCar + 0x17DA0) : 0;
    bool isBike = w0 && (*reinterpret_cast<uintptr_t*>(w0) != (g_ModuleBase + 0x69C2C0));

    bool isSlowSpeed = false;
    if (w0) {
        const float* vel = reinterpret_cast<const float*>(w0 + 0x50);
        float speedSq = vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2];
        isSlowSpeed = (speedSq < 225.0f);
    }

    if (isBike ||
        isSlowSpeed ||
        (pPlayerCar && *reinterpret_cast<uint8_t*>(pPlayerCar + 0x35FA5) != 0) ||
        (g_pPhysicsTimeScale && *g_pPhysicsTimeScale < 0.999f) ||
        (g_pShowtimeTimeScale && *g_pShowtimeTimeScale < 0.999f)) {
        if (freq.QuadPart) {
            QueryPerformanceCounter(&last);
            acc = 0.0;
        }
        return 1;
    }

    const double STEP = 1.0 / 60.0;
    if (!freq.QuadPart) { QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&last); if (pDt) *pDt = float(STEP); return 1; }
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    double dt = double(now.QuadPart - last.QuadPart) / freq.QuadPart;
    last = now; acc += (dt > 0.25) ? 0.25 : dt;
    if (acc >= STEP - 0.0005) { acc = (acc >= STEP) ? (acc - STEP) : 0.0; if (pDt) *pDt = float(STEP); return 1; }
    return 0;
}

asm(
    "_hkMainLoopFrameTickStub:\n\tpush eax\n\tpush ecx\n\tpush edx\n\tpush edi\n\tcall _PaceAndMeasureMainLoop@4\n\tpop edx\n\tpop ecx\n\tpop eax\n\tjmp dword ptr [_g_OrigFrameTickFn]\n\t"
    "_hkCapturePhysWorldStub:\n\tlea eax, [esi + 0x4FCA0]\n\tmov dword ptr [_g_pPhysicsTimeScale], eax\n\tlea eax, [esi + 0x4FC88]\n\tmov dword ptr [_g_pShowtimeTimeScale], eax\n\tjmp dword ptr [_g_OrigPhysWorldFn]\n\t"
    "_hkBuildPresentParamsStub:\n\tcall dword ptr [_g_OrigBuildPPFn]\n\tpush eax\n\tpush ecx\n\tpush edx\n\tpush dword ptr [_g_pGlobalPP]\n\tcall _ConfigurePresentParams@4\n\tpop edx\n\tpop ecx\n\tpop eax\n\tret\n\t"
    "_hkPlayerPhysicsStub:\n\tpush eax\n\tpush ecx\n\tpush edx\n\tlea eax, [esp + 24]\n\tpush eax\n\tcall _PreparePlayerPhysicsTick@4\n\ttest eax, eax\n\tpop edx\n\tpop ecx\n\tpop eax\n\tjz 1f\n\tjmp dword ptr [_g_OrigPlayerPhysFn]\n\t1:\n\tret 48\n\t"
);

void PatchByte(uintptr_t addr, BYTE val) {
    DWORD old; VirtualProtect((void*)addr, 1, PAGE_EXECUTE_READWRITE, &old);
    *(BYTE*)addr = val; VirtualProtect((void*)addr, 1, old, &old);
}

void PatchCallRel32(uintptr_t site, void* stub) {
    if (*(BYTE*)site == 0xE8) {
        DWORD old; VirtualProtect((void*)site, 5, PAGE_EXECUTE_READWRITE, &old);
        *(int32_t*)(site + 1) = int32_t((uintptr_t)stub - (site + 5));
        VirtualProtect((void*)site, 5, old, &old);
    }
}

void InitializeHooks() {
    g_ModuleBase = (uintptr_t)GetModuleHandleA(nullptr);
    uintptr_t base = g_ModuleBase;
    BYTE hz = static_cast<BYTE>(std::min<UINT>(255, GetMonitorRefreshRate()));
    if (*(BYTE*)(base + 0x43A1DC) == 0x75) PatchByte(base + 0x43A1DC, 0xEB);
    if (*(BYTE*)(base + 0x11A468 + 6) == 0x3C) PatchByte(base + 0x11A468 + 6, hz);
    if (*(BYTE*)(base + 0x3CD1E2 + 2) == 0x3C) PatchByte(base + 0x3CD1E2 + 2, hz);
    if (*(BYTE*)(base + 0x13E1A0 + 2) == 0x3C) PatchByte(base + 0x13E1A0 + 2, hz);
    if (*(BYTE*)(base + 0x1403B5 + 2) == 0x3C) PatchByte(base + 0x1403B5 + 2, hz);

    g_pEngineFrameDt = reinterpret_cast<float*>(base + 0x65D36C);
    DWORD old; VirtualProtect(g_pEngineFrameDt, sizeof(float), PAGE_READWRITE, &old);
    *g_pEngineFrameDt = 1.0f / static_cast<float>(g_FPSLimit);

    g_OrigFrameTickFn = base + 0x43A1B0; PatchCallRel32(base + 0x11AADA, (void*)&hkMainLoopFrameTickStub);
    g_OrigPhysWorldFn = base + 0x289F30; PatchCallRel32(base + 0x289410, (void*)&hkCapturePhysWorldStub);
    g_OrigPlayerPhysFn = base + 0x295C30; PatchCallRel32(base + 0x2896CF, (void*)&hkPlayerPhysicsStub);
    g_pGlobalPP = reinterpret_cast<D3DPRESENT_PARAMETERS*>(base + 0xCF75BC);
    g_OrigBuildPPFn = base + 0x547B70;
    PatchCallRel32(base + 0x3CE177, (void*)&hkBuildPresentParamsStub);
    PatchCallRel32(base + 0x547F31, (void*)&hkBuildPresentParamsStub);
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst); timeBeginPeriod(1);
        char sys[MAX_PATH]; GetSystemDirectoryA(sys, MAX_PATH); strcat_s(sys, "\\dinput8.dll");
        if ((g_RealDInput8 = LoadLibraryA(sys))) oDirectInput8Create = reinterpret_cast<DirectInput8Create_t>((void*)GetProcAddress(g_RealDInput8, "DirectInput8Create"));
        LoadOrCreateConfig(); InitializeHooks();
    } else if (reason == DLL_PROCESS_DETACH) { timeEndPeriod(1); if (g_RealDInput8) FreeLibrary(g_RealDInput8); }
    return TRUE;
}

extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE h, DWORD v, REFIID r, LPVOID* out, LPUNKNOWN u) {
    return oDirectInput8Create ? oDirectInput8Create(h, v, r, out, u) : E_FAIL;
}
