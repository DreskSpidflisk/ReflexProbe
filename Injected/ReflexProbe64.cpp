#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <wchar.h>
#include <string.h>
#include <winver.h>
#include <intrin.h>
#include <atomic>

#include <sl.h>
#include <sl_reflex.h>
#include <sl_dlss_g.h>

#include "../Common/Protocol.h"
#include "PresentationDxgi.h"
#include "ExperimentalZeroMotion.h"
#include "ExperimentalDeadzone.h"

#pragma comment(lib, "version.lib")

#define RP_WIDEN_INNER(x) L##x
#define RP_WIDEN(x) RP_WIDEN_INNER(x)

namespace {

constexpr wchar_t kInjectedBuildStamp[] = RP_WIDEN(__DATE__) L" " RP_WIDEN(__TIME__);

// Streamline 1.x configured Reflex through ReflexConstants. The public app-facing API
// changed over the lifetime of SL1, but the sl.reflex plugin itself consumes this stable
// payload through its private slSetConstants function.
constexpr uint32_t kLegacyFeatureReflex = 3;

// Native D3D Reflex predates Streamline. NVAPI applications resolve entry points through
// nvapi_QueryInterface. NVIDIA's public interface table assigns SetSleepMode ID 0xac1ca9e0.
// We keep only the stable prefix we actually inspect/modify and copy the caller's complete
// versioned structure byte-for-byte before forwarding it.
constexpr uint32_t kNvapiD3DSetSleepModeId = 0xac1ca9e0u;
constexpr uint32_t kNvapiD3DSleepId = 0x852cd1d2u;
constexpr size_t kNvapiSleepModeMaxBytes = 256;

struct NvapiSleepModePrefix {
    uint32_t version;
    uint8_t lowLatencyMode;
    uint8_t lowLatencyBoost;
    uint8_t alignment[2];
    uint32_t minimumIntervalUs;
};

static_assert(offsetof(NvapiSleepModePrefix, version) == 0);
static_assert(offsetof(NvapiSleepModePrefix, lowLatencyMode) == 4);
static_assert(offsetof(NvapiSleepModePrefix, lowLatencyBoost) == 5);
static_assert(offsetof(NvapiSleepModePrefix, minimumIntervalUs) == 8);
static_assert(sizeof(NvapiSleepModePrefix) == 12);

struct LegacyReflexConstants {
    int32_t mode;
    uint32_t frameLimitUs;
    bool useMarkersToOptimize;
    uint16_t virtualKey;
    void* ext;
};

static_assert(offsetof(LegacyReflexConstants, mode) == 0);
static_assert(offsetof(LegacyReflexConstants, frameLimitUs) == 4);
static_assert(offsetof(LegacyReflexConstants, useMarkersToOptimize) == 8);
static_assert(offsetof(LegacyReflexConstants, virtualKey) == 10);
static_assert(offsetof(LegacyReflexConstants, ext) == 16);
static_assert(sizeof(LegacyReflexConstants) == 24);

using PFunLegacySetFeatureConstants = bool(uint32_t feature, const void* constants,
                                           uint32_t frameIndex, uint32_t id);
using PFunLegacyPluginGetFunction = void* (const char* functionName);
using PFunLegacyPluginSetConstants = bool(const void* constants, uint32_t frameIndex, uint32_t id);
using PFunGetProcAddress = FARPROC (WINAPI)(HMODULE module, LPCSTR procName);
using PFunNvapiQueryInterface = void* (__cdecl)(uint32_t interfaceId);
using PFunNvapiD3DSetSleepMode = int32_t (__cdecl)(void* device, void* params);
using PFunNvapiD3DSleep = int32_t (__cdecl)(void* device);

HANDLE g_mapping = nullptr;
ReflexProbeProtocol::SharedState* g_shared = nullptr;

// Remember successful native Auto/On requests, including their original frame
// count (even zero). In Always mode, a first successful forced Off -> On may
// establish history, but no later Off request may overwrite it. A full table
// fails closed for new viewports.
constexpr size_t kVerifiedFgViewportCapacity = 64;
struct VerifiedFgRequest {
    uint32_t viewport = 0;
    uint32_t requestedMode = 0;
    uint32_t requestedFrames = 0;
    bool used = false;
};
SRWLOCK g_verifiedFgLock = SRWLOCK_INIT;
VerifiedFgRequest g_verifiedFgRequests[kVerifiedFgViewportCapacity]{};

bool GetVerifiedFgRequest(uint32_t viewport, uint32_t& mode, uint32_t& frames)
{
    bool found = false;
    AcquireSRWLockShared(&g_verifiedFgLock);
    for (const VerifiedFgRequest& entry : g_verifiedFgRequests) {
        if (entry.used && entry.viewport == viewport) {
            mode = entry.requestedMode;
            frames = entry.requestedFrames;
            found = true;
            break;
        }
    }
    ReleaseSRWLockShared(&g_verifiedFgLock);
    return found;
}

void RememberVerifiedFgRequest(uint32_t viewport,
    const ReflexProbeProtocol::FgEventData& data, sl::Result result,
    bool allowOffBootstrap)
{
    if (result != sl::Result::eOk)
        return;

    const bool nativeActive =
        data.mode == static_cast<uint32_t>(sl::DLSSGMode::eAuto) ||
        data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOn);
    const bool forwardedActive =
        data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eAuto) ||
        data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eOn);
    const bool firstForcedOn = allowOffBootstrap &&
        data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOff) &&
        data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eOn);
    if (!forwardedActive || (!nativeActive && !firstForcedOn))
        return;

    AcquireSRWLockExclusive(&g_verifiedFgLock);
    VerifiedFgRequest* available = nullptr;
    bool alreadyVerified = false;
    for (VerifiedFgRequest& entry : g_verifiedFgRequests) {
        if (entry.used && entry.viewport == viewport) {
            available = &entry;
            alreadyVerified = true;
            break;
        }
        if (!entry.used && !available)
            available = &entry;
    }
    // A native Auto/On success refreshes history. A successful forced Off
    // call bootstraps it only if no record exists, even with concurrent calls.
    if (available && (nativeActive || !alreadyVerified)) {
        available->viewport = viewport;
        available->requestedMode = nativeActive
            ? data.mode : static_cast<uint32_t>(sl::DLSSGMode::eOn);
        // Preserve what the game submitted, including zero; never our override.
        available->requestedFrames = data.generatedFrames;
        available->used = true;
    }
    ReleaseSRWLockExclusive(&g_verifiedFgLock);
}

// The selected feature families are immutable for the acquired target.
// Resolver interception is shared plumbing; disabled feature functions are untouched.
bool IsReflexProbingEnabled()
{
    return g_shared && g_shared->probeReflexEnabled != 0;
}

bool IsPresentationProbingEnabled()
{
    return g_shared && g_shared->probePresentationEnabled != 0;
}

bool IsFgProbingEnabled()
{
    return g_shared && g_shared->probeDlssFgEnabled != 0;
}

bool IsFgInputTraceEnabled()
{
    return IsFgProbingEnabled() && g_shared->traceFgInputs != 0;
}

PFun_slGetFeatureFunction* g_realGetFeatureFunction = nullptr;
PFun_slReflexSetOptions* g_realReflexSetOptions = nullptr;
PFun_slReflexSleep* g_realReflexSleep = nullptr;
PFun_slDLSSGSetOptions* g_realFgSetOptions = nullptr;
PFun_slDLSSGGetState* g_realFgGetState = nullptr;
PFunLegacySetFeatureConstants* g_realLegacySetFeatureConstants = nullptr;
PFunLegacyPluginGetFunction* g_realLegacyPluginGetFunction = nullptr;
PFunLegacyPluginSetConstants* g_realLegacyPluginSetConstants = nullptr;
PFunGetProcAddress* g_realGetProcAddress = nullptr;
PFunNvapiQueryInterface* g_realNvapiQueryInterface = nullptr;
PFunNvapiD3DSetSleepMode* g_realNvapiD3DSetSleepMode = nullptr;
PFunNvapiD3DSleep* g_realNvapiD3DSleep = nullptr;
volatile LONG g_modernReflexCaptured = 0;
volatile LONG g_nativeNvapiCaptured = 0;
volatile LONG g_legacyPluginGatewayArmed = 0;

// A Streamline Reflex gateway selected by the application is already an
// interception path. Continuing DXGI/FG module discovery must not acquire an
// additional native NVAPI Reflex path merely because another probe is active.
// This is deliberately not a global "NVAPI unsupported" rule: native-only
// games still discover and use their normal NVAPI boundary.
bool HasStreamlineReflexBoundary()
{
    return InterlockedCompareExchange(&g_legacyPluginGatewayArmed, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_modernReflexCaptured, 0, 0) != 0 ||
        g_realLegacySetFeatureConstants != nullptr ||
        g_realLegacyPluginSetConstants != nullptr;
}
wchar_t g_modernInterceptionMethodStorage[256]{};
const wchar_t* g_modernInterceptionMethod = L"modern slGetFeatureFunction";
const wchar_t* g_nvapiQueryInterceptionMethod =
    L"native NVAPI D3D SetSleepMode via application nvapi_QueryInterface IAT";

void BuildMappingName(DWORD processId, wchar_t* out, size_t outCount)
{
    swprintf_s(out, outCount, L"%s%lu", ReflexProbeProtocol::kMappingPrefix, processId);
}

const wchar_t* PathFileName(const wchar_t* path)
{
    if (!path)
        return L"";

    const wchar_t* slash = wcsrchr(path, L'\\');
    const wchar_t* slash2 = wcsrchr(path, L'/');
    if (!slash || (slash2 && slash2 > slash))
        slash = slash2;
    return slash ? slash + 1 : path;
}

void SetSharedError(const wchar_t* text)
{
    if (g_shared) {
        wcsncpy_s(g_shared->lastError, _countof(g_shared->lastError), text ? text : L"", _TRUNCATE);
            InterlockedExchange(&g_shared->hookState, ReflexProbeProtocol::HookStateError);
    }

    if (text) {
        OutputDebugStringW(L"ReflexProbe64: ");
        OutputDebugStringW(text);
        OutputDebugStringW(L"\n");
    }
}

bool ConnectSharedState()
{
    wchar_t mappingName[128]{};
    BuildMappingName(GetCurrentProcessId(), mappingName, _countof(mappingName));

    for (int attempt = 0; attempt < 1000; ++attempt) {
        g_mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, mappingName);
        if (g_mapping)
            break;
        Sleep(10);
    }

    if (!g_mapping) {
        OutputDebugStringW(L"ReflexProbe64: controller shared memory was not found.\n");
        return false;
    }

    g_shared = reinterpret_cast<ReflexProbeProtocol::SharedState*>(
        MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ReflexProbeProtocol::SharedState)));
    if (!g_shared) {
        CloseHandle(g_mapping);
        g_mapping = nullptr;
        OutputDebugStringW(L"ReflexProbe64: MapViewOfFile failed.\n");
        return false;
    }

    if (g_shared->magic != ReflexProbeProtocol::kMagic ||
        g_shared->version != ReflexProbeProtocol::kVersion ||
        g_shared->structSize != sizeof(ReflexProbeProtocol::SharedState)) {
        OutputDebugStringW(L"ReflexProbe64: shared-memory protocol mismatch.\n");
        UnmapViewOfFile(g_shared);
        CloseHandle(g_mapping);
        g_shared = nullptr;
        g_mapping = nullptr;
        return false;
    }

    wcsncpy_s(g_shared->injectedBuild, _countof(g_shared->injectedBuild),
        kInjectedBuildStamp, _TRUNCATE);
    MemoryBarrier();
    return true;
}

void GetFileVersionString(const wchar_t* path, wchar_t* out, size_t outCount)
{
    if (!out || !outCount)
        return;
    out[0] = 0;

    DWORD ignored = 0;
    DWORD bytes = GetFileVersionInfoSizeW(path, &ignored);
    if (!bytes)
        return;

    void* data = HeapAlloc(GetProcessHeap(), 0, bytes);
    if (!data)
        return;

    if (GetFileVersionInfoW(path, 0, bytes, data)) {
        VS_FIXEDFILEINFO* fixed = nullptr;
        UINT fixedBytes = 0;
        if (VerQueryValueW(data, L"\\", reinterpret_cast<void**>(&fixed), &fixedBytes) &&
            fixed && fixedBytes >= sizeof(VS_FIXEDFILEINFO)) {
            swprintf_s(out, outCount, L"%u.%u.%u.%u",
                HIWORD(fixed->dwFileVersionMS), LOWORD(fixed->dwFileVersionMS),
                HIWORD(fixed->dwFileVersionLS), LOWORD(fixed->dwFileVersionLS));
        }
    }

    HeapFree(GetProcessHeap(), 0, data);
}

bool GetModulePath(HMODULE module, wchar_t* out, size_t outCount)
{
    if (!module || !out || !outCount)
        return false;

    const DWORD count = GetModuleFileNameW(module, out, static_cast<DWORD>(outCount));
    if (!count || count >= outCount) {
        out[0] = 0;
        return false;
    }
    return true;
}

void SetModernInterceptionMethod(HMODULE callerModule, const wchar_t* route)
{
    wchar_t callerPath[ReflexProbeProtocol::kPathChars]{};
    const wchar_t* callerName = L"unknown module";
    if (callerModule && GetModulePath(callerModule, callerPath, _countof(callerPath)))
        callerName = PathFileName(callerPath);

    swprintf_s(g_modernInterceptionMethodStorage,
        L"modern slGetFeatureFunction via %s %s", callerName, route);
    g_modernInterceptionMethod = g_modernInterceptionMethodStorage;
}

void SetModernInterceptionMethodFromAddress(void* address, const wchar_t* route)
{
    HMODULE callerModule = nullptr;
    if (address) {
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(address), &callerModule);
    }

    SetModernInterceptionMethod(callerModule, route);
}

bool IsLegacyStreamlineInterposer(HMODULE interposer)
{
    if (!interposer)
        return false;

    wchar_t path[ReflexProbeProtocol::kPathChars]{};
    wchar_t version[ReflexProbeProtocol::kVersionChars]{};
    if (GetModulePath(interposer, path, _countof(path))) {
        GetFileVersionString(path, version, _countof(version));
        if (version[0]) {
            wchar_t* end = nullptr;
            const unsigned long major = wcstoul(version, &end, 10);
            if (end != version && major == 1)
                return true;
            if (end != version && major >= 2)
                return false;
        }
    }

    // Some shipped Streamline DLLs carry unhelpful product file versions. The modern
    // public feature resolver is a stronger discriminator when version metadata is absent.
    return GetProcAddress(interposer, "slGetFeatureFunction") == nullptr;
}

void SetBackend(ReflexProbeProtocol::ReflexBackend backend)
{
    if (g_shared)
        InterlockedExchange(&g_shared->backend, static_cast<LONG>(backend));
}

uint32_t ApplyConfiguredOverride(uint32_t requestedUs)
{
    if (!g_shared || ReadAcquire(&g_shared->overrideEnabled) == 0)
        return requestedUs;

    const LONG configured = ReadAcquire(&g_shared->overrideUs);
    return static_cast<uint32_t>(configured);
}

LONG ApplyConfiguredModeOverride(LONG requestedMode)
{
    if (!g_shared || ReadAcquire(&g_shared->forceBoostWhenOn) == 0)
        return requestedMode;

    return requestedMode == 1 ? 2 : requestedMode;
}

void PublishSettingsEvent(ReflexProbeProtocol::ReflexBackend backend,
                          LONG requestedMode, LONG effectiveMode,
                          uint32_t requestedUs, uint32_t effectiveUs, LONG result)
{
    if (!g_shared)
        return;

    const LONG callSequence = InterlockedIncrement(&g_shared->settingsCallSerial);
    const LONG serial = InterlockedIncrement(&g_shared->eventSerial);
    const uint32_t index = static_cast<uint32_t>(serial - 1) % ReflexProbeProtocol::kEventCapacity;
    ReflexProbeProtocol::ReflexEvent& event = g_shared->events[index];

    InterlockedExchange(&event.sequence, 0);

    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    event.qpc = qpc.QuadPart;
    event.kind = ReflexProbeProtocol::ReflexEventSettings;
    event.callSequence = callSequence;
    event.backend = backend;
    event.requestedMode = requestedMode;
    event.effectiveMode = effectiveMode;
    event.requestedUs = requestedUs;
    event.effectiveUs = effectiveUs;
    event.result = result;

    InterlockedExchange(&event.sequence, serial);
}

void PublishSleepEvent(ReflexProbeProtocol::ReflexBackend backend, LONG result)
{
    if (!g_shared)
        return;

    const LONG sleepSequence = InterlockedIncrement(&g_shared->sleepCallSerial);
    const LONG serial = InterlockedIncrement(&g_shared->eventSerial);
    const uint32_t index =
        static_cast<uint32_t>(serial - 1) % ReflexProbeProtocol::kEventCapacity;
    ReflexProbeProtocol::ReflexEvent& event = g_shared->events[index];

    InterlockedExchange(&event.sequence, 0);

    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    event.qpc = qpc.QuadPart;
    event.kind = ReflexProbeProtocol::ReflexEventSleep;
    event.callSequence = sleepSequence;
    event.backend = backend;
    event.requestedMode = 0;
    event.effectiveMode = 0;
    event.requestedUs = 0;
    event.effectiveUs = 0;
    event.result = result;

    InterlockedExchange(&event.sequence, serial);
}

// FG events record both requested and forwarded options, independently of Reflex.
void PublishFgEvent(LONG kind, const ReflexProbeProtocol::FgEventData& data, LONG result)
{
    if (!g_shared)
        return;

    const LONG callSequence = kind == ReflexProbeProtocol::FgEventSetOptions
        ? InterlockedIncrement(&g_shared->fgSetCallSerial)
        : InterlockedIncrement(&g_shared->fgGetCallSerial);
    const LONG serial = InterlockedIncrement(&g_shared->eventSerial);
    const uint32_t index = static_cast<uint32_t>(serial - 1) % ReflexProbeProtocol::kEventCapacity;
    ReflexProbeProtocol::ReflexEvent& event = g_shared->events[index];
    InterlockedExchange(&event.sequence, 0);

    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    event.qpc = qpc.QuadPart;
    event.kind = kind;
    event.callSequence = callSequence;
    event.backend = ReflexProbeProtocol::ReflexBackendUnknown;
    event.requestedMode = 0;
    event.effectiveMode = 0;
    event.requestedUs = 0;
    event.effectiveUs = 0;
    event.result = result;
    event.fg = data;
    event.fgTraceThreadId = IsFgInputTraceEnabled() && ExperimentalDeadzone::Enabled()
        ? GetCurrentThreadId() : 0;

    InterlockedExchange(&event.sequence, serial);
}

// Core SL2 exports. Explicit legacy signature avoids deprecated alias warnings.
using FgInputTagFn = sl::Result(const sl::ViewportHandle&, const sl::ResourceTag*,
    uint32_t, sl::CommandBuffer*);
using FgInputTagForFrameFn = sl::Result(const sl::FrameToken&, const sl::ViewportHandle&,
    const sl::ResourceTag*, uint32_t, sl::CommandBuffer*);
// Only the discovery worker classifies Streamline versions. Never query
// file version information from the application GetProcAddress hook:
// version APIs can reenter it through overlays and exhaust the stack.
// Unknown/unclassified modules pass through unchanged.
std::atomic<HMODULE> g_fgInputModernInterposer{nullptr};
std::atomic<FARPROC> g_fgInputVerifiedExports[ReflexProbeProtocol::FgInputApiCount]{};

// Recursion here is an invalid forwarding chain, not a successful FG call.
// Never call the same predecessor again on this thread. Report the fault
// explicitly instead of exhausting the stack or fabricating success.
thread_local uint32_t g_fgInputActiveMask = 0;
volatile LONG g_fgInputRecursionReported = 0;
struct FgInputCallScope {
    const uint32_t bit;
    const bool entered;
    explicit FgInputCallScope(uint32_t api)
        : bit(1u << api), entered((g_fgInputActiveMask & bit) == 0)
    {
        if (entered)
            g_fgInputActiveMask |= bit;
        else if (InterlockedCompareExchange(&g_fgInputRecursionReported, 1, 0) == 0)
            SetSharedError(L"Experimental FG input forwarding recursed; nested call rejected.");
    }
    ~FgInputCallScope()
    {
        if (entered)
            g_fgInputActiveMask &= ~bit;
    }
};
std::atomic<PFun_slSetConstants*> g_realInputConstants{nullptr};
std::atomic<FgInputTagFn*> g_realInputTag{nullptr};
std::atomic<FgInputTagForFrameFn*> g_realInputTagForFrame{nullptr};
std::atomic<PFun_slGetNewFrameToken*> g_realInputFrameToken{nullptr};
std::atomic<PFun_slSetFeatureLoaded*> g_realInputFeatureLoaded{nullptr};
// Positive control: substitute only while viewport 0 has a successful native
// On request and forwarded On. Never substitute during the forced-Off path.
std::atomic<bool> g_zeroMotionNativeOn{false};
std::atomic<bool> g_hudlessReady{false};
std::atomic<bool> g_continuityFaulted{false};
std::atomic<uint32_t> g_continuityCalls{0};
std::atomic<bool> g_continuityEverSubmitted{false};
SRWLOCK g_continuityLock = SRWLOCK_INIT;
bool g_continuityNativePhase = false; // Protected by g_continuityLock.

void UpdateZeroMotionGate(const ReflexProbeProtocol::FgEventData& data, sl::Result result)
{
    if (data.viewport == 0)
        g_zeroMotionNativeOn.store(result == sl::Result::eOk &&
            data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOn) &&
            data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eOn),
            std::memory_order_release);
}

ReflexProbeProtocol::FgInputData NewFgInput(uint32_t api)
{
    ReflexProbeProtocol::FgInputData d{};
    d.api = api;
    d.viewport = d.frame = d.reset = d.cameraMotion = d.depthInverted =
        ReflexProbeProtocol::kFgInputUnknown;
    return d;
}

void PublishFgInput(const ReflexProbeProtocol::FgInputData& data, sl::Result result)
{
    if (!IsFgInputTraceEnabled())
        return;
    const LONG callSequence = InterlockedIncrement(&g_shared->fgInputCallSerial);
    const LONG serial = InterlockedIncrement(&g_shared->eventSerial);
    const uint32_t index = static_cast<uint32_t>(serial - 1) % ReflexProbeProtocol::kEventCapacity;
    auto& event = g_shared->events[index];
    InterlockedExchange(&event.sequence, 0);
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    event.qpc = qpc.QuadPart;
    event.kind = ReflexProbeProtocol::FgInputEvent;
    event.callSequence = callSequence;
    event.backend = ReflexProbeProtocol::ReflexBackendUnknown;
    event.requestedMode = event.effectiveMode = 0;
    event.requestedUs = event.effectiveUs = 0;
    event.result = static_cast<LONG>(result);
    event.fgInput = data;
    event.fgTraceThreadId = ExperimentalDeadzone::Enabled() ? GetCurrentThreadId() : 0;
    InterlockedExchange(&event.sequence, serial);
}

uint32_t FgTagBit(sl::BufferType type)
{
    // Streamline stable buffer IDs; UIAlpha (69) arrived in newer SDKs.
    switch (type) {
    case 0: return 0x01;  // depth
    case 1: return 0x02;  // motion vectors
    case 2: return 0x04;  // HUDless
    case 23: return 0x08; // UI color and alpha
    case 49: return 0x10; // linear depth
    case 48: return 0x20; // high-res depth
    case 53: return 0x40; // backbuffer
    case 69: return 0x80; // UI alpha
    default: return 0;
    }
}

// Deadzone .61 provided plausible candidate native pointers and states.
 // Probe only the first eligible object per known tag type, not every frame.
 // No native object is retained or written, and no GPU work is submitted.
struct DeadzoneNativeSample {
    SRWLOCK lock = SRWLOCK_INIT;
    ReflexProbeProtocol::FgNativeDesc desc{};
};
DeadzoneNativeSample g_deadzoneNativeSamples[5]{};

void ReleaseDeadzoneSampleResource(ID3D12Resource* resource)
{
    __try {
        if (resource)
            resource->Release();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Diagnostic-only, bounded to the first sample of each type.
    }
}

void QueryDeadzoneNativeDesc(ReflexProbeProtocol::FgNativeDesc& out, void* native)
{
    using namespace ReflexProbeProtocol;
    ID3D12Resource* resource = nullptr;
    __try {
        const HRESULT hr = reinterpret_cast<IUnknown*>(native)->QueryInterface(
            IID_PPV_ARGS(&resource));
        out.hr = static_cast<uint32_t>(hr);
        if (FAILED(hr) || !resource) {
            out.status = FgNativeDescQueryFailed;
        } else {
            const auto desc = resource->GetDesc();
            out.dimension = static_cast<uint32_t>(desc.Dimension);
            out.format = static_cast<uint32_t>(desc.Format);
            out.width = desc.Width <= UINT32_MAX ? static_cast<uint32_t>(desc.Width) : 0;
            out.height = desc.Height;
            out.arraySize = desc.DepthOrArraySize;
            out.mipLevels = desc.MipLevels;
            out.samples = desc.SampleDesc.Count;
            out.sampleQuality = desc.SampleDesc.Quality;
            out.flags = static_cast<uint32_t>(desc.Flags);
            out.status = FgNativeDescVerified;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        out.status = FgNativeDescException;
    }
    ReleaseDeadzoneSampleResource(resource);
}

void SampleDeadzoneNativeDesc(ReflexProbeProtocol::FgTagDetail& out,
                              const sl::Resource* resource)
{
    using namespace ReflexProbeProtocol;
    if (out.nativePresent != 1)
        return;
    unsigned index;
    switch (out.type) {
    case 0: index = 0; break;
    case 1: index = 1; break;
    case 2: index = 2; break;
    case 53: index = 3; break;
    case 23: index = 4; break;
    default: return;
    }
    auto& slot = g_deadzoneNativeSamples[index];
    if (!TryAcquireSRWLockExclusive(&slot.lock))
        return;
    if (slot.desc.status == FgNativeDescNone) {
        // This is the known D3D12 game, and the descriptor header and
        // scalar reads have already passed the preceding checks.
        // Reject Vulkan-style descriptors and nontexture resource types.
        __try {
            if (resource->type == sl::ResourceType::eTex2d &&
                !resource->memory && !resource->view && resource->native)
                QueryDeadzoneNativeDesc(slot.desc, resource->native);
            else
                slot.desc.status = FgNativeDescRejected;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            slot.desc = {};
            slot.desc.status = FgNativeDescException;
        }
    }
    out.firstNativeDesc = slot.desc;
    ReleaseSRWLockExclusive(&slot.lock);
}

// The public v1 Resource layout is a candidate for the zero-header
// descriptors seen in Deadzone. Keep scalar reads separate from the
// bounded native-interface probe; neither authorizes substitution.
void ReadDeadzoneResourceDetails(ReflexProbeProtocol::FgTagDetail& out,
                                 const sl::Resource* resource)
{
    __try {
        out.resourceVersion = static_cast<uint32_t>(resource->structVersion);
        out.resourceGuidFirst = resource->structType.data1;
        const bool verified = resource->structVersion == sl::kStructVersion1 &&
            resource->structType == sl::Resource::s_structType;
        const sl::StructType zeroGuid{};
        const bool zeroHeader = resource->structVersion == 0 &&
            resource->structType == zeroGuid && !resource->next;
        if (!verified && !zeroHeader)
            return;
        // Publish the candidate payload as a unit only after every read
        // succeeds. No pointer value is retained or transferred.
        auto sample = out;
        sample.nativePresent = resource->native ? 1u : 0u;
        sample.format = resource->nativeFormat;
        sample.width = resource->width;
        sample.height = resource->height;
        sample.state = resource->state;
        out = sample;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Preserve the unknown payload if the descriptor cannot be read.
    }
}

// Deadzone-only observation. Do not guess array stride from an unknown
// tag version. Native sampling is limited to five first observations. The two public SDKs
// (2.9.0 and 2.14.1) use the same v1 ResourceTag layout.
void InspectDeadzoneTagDetails(ReflexProbeProtocol::FgInputData& d,
                               const sl::ResourceTag* tags, uint32_t count)
{
    using namespace ReflexProbeProtocol;
    static const bool enabled = g_shared &&
        _wcsicmp(PathFileName(g_shared->targetPath), L"DeadzoneSteam-Win64-Shipping.exe") == 0;
    if (!enabled || !tags)
        return;
    const uint32_t limit = count < kFgTagDetailLimit ? count : kFgTagDetailLimit;
    for (uint32_t i = 0; i < limit; ++i) {
        auto& out = d.details[i];
        out.tagVersion = out.tagGuidFirst = out.type = out.lifecycle = kFgInputUnknown;
        out.resourceVersion = out.resourceGuidFirst = out.nativePresent = kFgInputUnknown;
        out.format = out.width = out.height = out.state = kFgInputUnknown;
        out.extentWidth = out.extentHeight = kFgInputUnknown;
        ++d.detailCount;
        const auto& tag = tags[i];
        out.tagVersion = static_cast<uint32_t>(tag.structVersion);
        out.tagGuidFirst = tag.structType.data1;
        if (tag.structType != sl::ResourceTag::s_structType ||
            tag.structVersion != sl::kStructVersion1)
            break;
        out.type = static_cast<uint32_t>(tag.type);
        out.lifecycle = static_cast<uint32_t>(tag.lifecycle);
        out.extentWidth = tag.extent.width;
        out.extentHeight = tag.extent.height;
        if (!tag.resource) {
            out.nativePresent = 0;
            continue;
        }
        ReadDeadzoneResourceDetails(out, tag.resource);
        SampleDeadzoneNativeDesc(out, tag.resource);
    }
}

void InspectFgTags(ReflexProbeProtocol::FgInputData& d, const sl::ResourceTag* tags,
                   uint32_t count)
{
    d.count = count;
    d.uninspected = count;
    InspectDeadzoneTagDetails(d, tags, count);
    if (!tags)
        return;
    constexpr uint32_t maxTags = 256;
    const uint32_t limit = count < maxTags ? count : maxTags;
    for (uint32_t i = 0; i < limit; ++i) {
        const auto& tag = tags[i];
        // Stop at unknown array version; never walk an unknown stride.
        if (tag.structVersion != sl::kStructVersion1)
            break;
        const uint32_t bit = FgTagBit(tag.type);
        if (!bit || (tag.resource && tag.resource->structVersion != sl::kStructVersion1))
            continue;
        --d.uninspected;
        d.tagMask |= bit;
        if (tag.resource && tag.resource->native)
            d.nonNullMask |= bit;
        else
            d.nullMask |= bit;
        switch (tag.lifecycle) {
        case sl::ResourceLifecycle::eOnlyValidNow: d.nowMask |= bit; break;
        case sl::ResourceLifecycle::eValidUntilEvaluate: d.evaluateMask |= bit; break;
        case sl::ResourceLifecycle::eValidUntilPresent: d.presentMask |= bit; break;
        default: break;
        }
    }
}

// Bounded forced-Off intervals, rearmed by fresh native observations. The private textures
// are immutable and fence-complete. SL permits a null command list for
// eValidUntilPresent tags; do not borrow a volatile game command list.
void ContinueFgInputs(const sl::ViewportHandle& viewport,
                      const ReflexProbeProtocol::FgEventData& data, sl::Result result)
{
    if (!ExperimentalZeroMotion::ContinueInputsEnabled() || !IsFgInputTraceEnabled() ||
        data.viewport != 0 || g_continuityFaulted.load(std::memory_order_acquire))
        return;
    if (!TryAcquireSRWLockExclusive(&g_continuityLock))
        return;
    const ExperimentalZeroMotion::LockScope lock{&g_continuityLock};
    if (g_continuityFaulted.load(std::memory_order_acquire))
        return;
    const bool acceptedOn = result == sl::Result::eOk &&
        data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eOn) &&
        data.forwardedGeneratedFrames > 0;
    const bool nativeOn = acceptedOn &&
        data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOn);
    if (nativeOn) {
        if (!g_continuityNativePhase) {
            g_continuityNativePhase = true;
            // A new native interval must prove its own compatible inputs.
            // Keep the immutable allocation, discard only learned readiness.
            g_continuityCalls.store(0, std::memory_order_relaxed);
            g_hudlessReady.store(false, std::memory_order_release);
            ExperimentalZeroMotion::RecordAccepted(false, nullptr);
            ExperimentalZeroMotion::RecordAccepted(true, nullptr);
        }
        return;
    }
    g_continuityNativePhase = false;
    const bool eligible = acceptedOn &&
        data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOff);
    if (!eligible) {
        // An unsupported mode or unsuccessful setter cannot authorize a
        // later forced-On interval without another native observation.
        g_hudlessReady.store(false, std::memory_order_release);
        if (result != sl::Result::eOk &&
            g_continuityEverSubmitted.load(std::memory_order_acquire))
            g_continuityFaulted.store(true, std::memory_order_release);
        return;
    }
    const auto calls = g_continuityCalls.load(std::memory_order_relaxed);
    if (calls >= 1800)
        return;
    if (!g_hudlessReady.load(std::memory_order_acquire))
        return;
    ExperimentalZeroMotion::PreparedInput motion, depth;
    if (!ExperimentalZeroMotion::Snapshot(false, motion) ||
        !ExperimentalZeroMotion::Snapshot(true, depth) ||
        motion.device != depth.device ||
        motion.width != depth.width || motion.height != depth.height)
        return;
    // Deliberately restrict this experiment to the demonstrated Cyberpunk
    // resource formats. Do not extrapolate across resolutions.
    if (motion.width != 1280 || motion.height != 720 ||
        motion.format != DXGI_FORMAT_R16G16B16A16_FLOAT ||
        depth.format != DXGI_FORMAT_R32_TYPELESS)
        return;
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputTag);
    auto* real = g_realInputTag.load();
    if (!scope.entered || !real)
        return;

    sl::Resource mv(sl::ResourceType::eTex2d, motion.texture, nullptr, nullptr,
        static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
    mv.width = motion.width;
    mv.height = motion.height;
    mv.nativeFormat = motion.format;
    mv.mipLevels = mv.arrayLayers = 1;
    mv.flags = 0;
    sl::Resource z(sl::ResourceType::eTex2d, depth.texture, nullptr, nullptr,
        static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
    z.width = depth.width;
    z.height = depth.height;
    z.nativeFormat = depth.format;
    z.mipLevels = z.arrayLayers = 1;
    z.flags = 0;
    sl::ResourceTag tags[] = {
        sl::ResourceTag(&mv, sl::kBufferTypeMotionVectors,
            sl::ResourceLifecycle::eValidUntilPresent, &motion.extent),
        sl::ResourceTag(&z, sl::kBufferTypeDepth,
            sl::ResourceLifecycle::eValidUntilPresent, &depth.extent),
        sl::ResourceTag(nullptr, sl::kBufferTypeHUDLessColor,
            sl::ResourceLifecycle::eValidUntilPresent)
    };
    g_continuityEverSubmitted.store(true, std::memory_order_release);
    const auto tagResult = real(viewport, tags, 3, nullptr);
    g_continuityCalls.store(calls + 1, std::memory_order_relaxed);
    auto d = NewFgInput(ReflexProbeProtocol::FgInputTag);
    d.viewport = data.viewport;
    InspectFgTags(d, tags, 3);
    d.zeroMotionStatus = ReflexProbeProtocol::ZeroMotionSynthetic;
    PublishFgInput(d, tagResult);
    if (tagResult != sl::Result::eOk)
        g_continuityFaulted.store(true, std::memory_order_release);
}

// First Deadzone continuity control: use an observed current render-side
// index, never a setter ordinal or the other thread's last token.
void ContinueDeadzoneInputs(const sl::ViewportHandle& viewport,
                            const ReflexProbeProtocol::FgEventData& data, sl::Result result)
{
    using namespace ReflexProbeProtocol;
    if (data.viewport != 1 || !IsFgInputTraceEnabled() || !ExperimentalDeadzone::ContinueEnabled())
        return;
    namespace dz = ExperimentalDeadzone;
    auto& f = dz::g_frame;
    const bool fresh = f.fresh;
    const bool nativeConstants = f.nativeConstants;
    const bool nativeTags = f.nativeTags;
    dz::EndFrameObservation();
    if (dz::g_faulted.load(std::memory_order_acquire))
        return;
    const bool accepted = result == sl::Result::eOk &&
        data.forwardedMode == static_cast<uint32_t>(sl::DLSSGMode::eOn) &&
        data.forwardedGeneratedFrames > 0;
    if (!accepted) {
        f.armed = false;
        if (result != sl::Result::eOk)
            dz::g_faulted.store(true, std::memory_order_release);
        return;
    }
    if (data.mode == static_cast<uint32_t>(sl::DLSSGMode::eOn) ||
        data.mode == static_cast<uint32_t>(sl::DLSSGMode::eAuto)) {
        f.armed = fresh && nativeConstants && nativeTags && f.frame == f.constantsFrame;
        if (f.armed)
            f.lastSubmittedFrame = f.constantsFrame;
        dz::LearnOtherThread(f);
        return;
    }
    if (!f.armed || nativeConstants || nativeTags ||
        data.mode != static_cast<uint32_t>(sl::DLSSGMode::eOff) ||
        dz::g_attempts.load(std::memory_order_relaxed) >= dz::kAttemptLimit)
        return;

    // A fresh same-thread observation always takes precedence. Otherwise,
    // try only the exact next index actually observed on the second thread.
    // Its association with this presentation is an experimental hypothesis,
    // not an established Streamline/UE API contract.
    uint32_t index = f.frame;
    const bool otherThread = !fresh;
    if (otherThread && !dz::OtherThreadNextFrame(f, index))
        return;
    if (index <= f.lastSubmittedFrame)
        return;

    auto* tokenFn = g_realInputFrameToken.load();
    auto* constantsFn = g_realInputConstants.load();
    auto* tagFn = g_realInputTag.load();
    ID3D12Resource* depth = nullptr;
    ID3D12Resource* motion = nullptr;
    if (!tokenFn || !constantsFn || !tagFn || !dz::PreparedTextures(depth, motion))
        return;
    const FgInputCallScope tokenScope(FgInputFrameToken);
    const FgInputCallScope constantsScope(FgInputConstants);
    const FgInputCallScope tagScope(FgInputTag);
    if (!tokenScope.entered || !constantsScope.entered || !tagScope.entered)
        return;
    if (dz::g_attempts.fetch_add(1, std::memory_order_relaxed) >= dz::kAttemptLimit)
        return;

    sl::FrameToken* token = nullptr;
    const auto tokenResult = tokenFn(token, &index);
    auto td = NewFgInput(FgInputFrameToken);
    td.explicitFrameIndex = 1;
    td.requestedFrame = index;
    if (tokenResult == sl::Result::eOk && token)
        td.frame = static_cast<uint32_t>(*token);
    td.zeroMotionStatus = ZeroMotionSynthetic;
    td.count = otherThread ? 1u : 0u; // token event: alternative source marker
    PublishFgInput(td, tokenResult);
    if (tokenResult != sl::Result::eOk || !token || td.frame != index) {
        dz::g_faulted.store(true, std::memory_order_release);
        return;
    }

    const auto values = dz::SyntheticConstants(f, index);
    const auto constantsResult = constantsFn(values, *token, viewport);
    auto cd = NewFgInput(FgInputConstants);
    cd.viewport = data.viewport;
    cd.frame = index;
    cd.version = static_cast<uint32_t>(values.structVersion);
    cd.reset = static_cast<uint32_t>(values.reset);
    cd.cameraMotion = static_cast<uint32_t>(values.cameraMotionIncluded);
    cd.depthInverted = static_cast<uint32_t>(values.depthInverted);
    cd.zeroMotionStatus = ZeroMotionSynthetic;
    PublishFgInput(cd, constantsResult);
    if (constantsResult != sl::Result::eOk) {
        dz::g_faulted.store(true, std::memory_order_release);
        return;
    }

    sl::Resource z(sl::ResourceType::eTex2d, depth, nullptr, nullptr,
        static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
    z.width = 1536; z.height = 864; z.nativeFormat = DXGI_FORMAT_R32G8X24_TYPELESS;
    z.mipLevels = z.arrayLayers = 1;
    z.flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    sl::Resource mv(sl::ResourceType::eTex2d, motion, nullptr, nullptr,
        static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
    mv.width = 1536; mv.height = 864; mv.nativeFormat = DXGI_FORMAT_R16G16_FLOAT;
    mv.mipLevels = mv.arrayLayers = 1;
    mv.flags = 0;
    sl::ResourceTag tags[] = {
        sl::ResourceTag(&z, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilPresent, &f.depthExtent),
        sl::ResourceTag(&mv, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilPresent, &f.motionExtent),
        sl::ResourceTag(nullptr, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent)
    };
    const auto tagResult = tagFn(viewport, tags, _countof(tags), nullptr);
    auto d = NewFgInput(FgInputTag);
    d.viewport = data.viewport;
    d.frame = index; // association recorded by probe; legacy slSetTag has no token parameter
    // These are our own known resources: avoid the Deadzone first-native
    // description sampler for this synthetic event.
    d.count = _countof(tags);
    d.tagMask = d.presentMask = 0x07u;
    d.nonNullMask = 0x03u;
    d.nullMask = 0x04u;
    d.zeroMotionStatus = ZeroMotionSynthetic;
    PublishFgInput(d, tagResult);
    f.lastSubmittedFrame = index;
    if (tagResult != sl::Result::eOk)
        dz::g_faulted.store(true, std::memory_order_release);
}

sl::Result HookFgInputConstants(const sl::Constants& values, const sl::FrameToken& frame,
                               const sl::ViewportHandle& viewport)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputConstants);
    if (!scope.entered)
        return sl::Result::eErrorInvalidState;
    auto* real = g_realInputConstants.load();
    if (!real)
        return sl::Result::eErrorInvalidState;
    auto d = NewFgInput(ReflexProbeProtocol::FgInputConstants);
    d.viewport = static_cast<uint32_t>(viewport);
    d.frame = static_cast<uint32_t>(frame);
    d.version = static_cast<uint32_t>(values.structVersion);
    if (values.structVersion == sl::kStructVersion1 ||
        values.structVersion == sl::kStructVersion2) {
        d.reset = static_cast<uint32_t>(values.reset);
        d.cameraMotion = static_cast<uint32_t>(values.cameraMotionIncluded);
        d.depthInverted = static_cast<uint32_t>(values.depthInverted);
    }
    const auto result = real(values, frame, viewport);
    if (d.viewport == 1 && IsFgInputTraceEnabled() && ExperimentalDeadzone::ContinueEnabled())
        ExperimentalDeadzone::ObserveConstants(values, d.frame, result == sl::Result::eOk);
    PublishFgInput(d, result);
    return result;
}

sl::Result HookFgInputTag(const sl::ViewportHandle& viewport, const sl::ResourceTag* tags,
                         uint32_t count, sl::CommandBuffer* cmd)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputTag);
    if (!scope.entered)
        return sl::Result::eErrorInvalidState;
    auto* real = g_realInputTag.load();
    if (!real)
        return sl::Result::eErrorInvalidState;
    auto d = NewFgInput(ReflexProbeProtocol::FgInputTag);
    d.viewport = static_cast<uint32_t>(viewport);
    InspectFgTags(d, tags, count);
    if (d.viewport == 1 && IsFgInputTraceEnabled() && ExperimentalDeadzone::Enabled()) {
        ExperimentalDeadzone::Prepare(tags, count, cmd, d);
        const auto result = real(viewport, tags, count, cmd);
        if (ExperimentalDeadzone::ContinueEnabled())
            ExperimentalDeadzone::ObserveTags(tags, count, d, result == sl::Result::eOk);
        PublishFgInput(d, result);
        return result;
    }
    // Continuity mode learns from native tags without altering them.
    // Positive controls remain available separately (without CONTINUE_INPUTS).
    if (ExperimentalZeroMotion::ContinueInputsEnabled()) {
        const bool learn = d.viewport == 0 &&
            !g_continuityFaulted.load(std::memory_order_acquire) &&
            g_zeroMotionNativeOn.load(std::memory_order_acquire);
        const bool depth = d.tagMask == 0x01u;
        const bool motion = d.tagMask == 0x02u;
        bool prepared = false;
        bool hudless = false;
        if (learn && (depth || motion)) {
            prepared = ExperimentalZeroMotion::Select(tags, count, cmd, d, depth) != nullptr;
            if (prepared)
                d.zeroMotionStatus = ReflexProbeProtocol::ZeroMotionPrepared;
        } else if (learn && d.tagMask == 0x04u) {
            hudless = tags && count == 1 &&
                tags[0].structVersion == sl::kStructVersion1 &&
                tags[0].type == sl::kBufferTypeHUDLessColor && !tags[0].next &&
                tags[0].lifecycle == sl::ResourceLifecycle::eOnlyValidNow &&
                tags[0].resource && tags[0].resource->structVersion == sl::kStructVersion1 &&
                !tags[0].resource->next && tags[0].resource->native;
            d.zeroMotionStatus = hudless ? ReflexProbeProtocol::ZeroMotionPrepared
                                        : ReflexProbeProtocol::ZeroMotionUnsupported;
        }
        // Always forward exactly the application's original pointer, count,
        // and command buffer. No replacement or clearing on any native tag.
        const auto result = real(viewport, tags, count, cmd);
        if (learn && (depth || motion))
            ExperimentalZeroMotion::RecordAccepted(depth,
                prepared && result == sl::Result::eOk ? &tags[0].extent : nullptr);
        else if (learn && d.tagMask == 0x04u)
            g_hudlessReady.store(hudless && result == sl::Result::eOk,
                std::memory_order_release);
        PublishFgInput(d, result);
        return result;
    }
    // Third positive control: explicitly remove the optional HUDless tag.
    // Preserve the application's native On gate and never invent a successful
    // call. The original metadata is logged alongside the actual SL result.
    if (d.viewport == 0 && d.tagMask == 0x04u &&
        g_zeroMotionNativeOn.load(std::memory_order_acquire) &&
        ExperimentalZeroMotion::ClearHudlessEnabled()) {
        d.zeroMotionStatus = ReflexProbeProtocol::ZeroMotionUnsupported;
        g_hudlessReady.store(false, std::memory_order_release);
        if (tags && count == 1 && tags[0].structVersion == sl::kStructVersion1 &&
            tags[0].type == sl::kBufferTypeHUDLessColor && !tags[0].next &&
            tags[0].lifecycle == sl::ResourceLifecycle::eOnlyValidNow &&
            tags[0].resource && tags[0].resource->structVersion == sl::kStructVersion1 &&
            !tags[0].resource->next && tags[0].resource->native) {
            sl::ResourceTag clear(nullptr, sl::kBufferTypeHUDLessColor,
                sl::ResourceLifecycle::eValidUntilPresent);
            const auto result = real(viewport, &clear, 1, cmd);
            g_hudlessReady.store(result == sl::Result::eOk, std::memory_order_release);
            d.zeroMotionStatus = ReflexProbeProtocol::ZeroMotionApplied;
            PublishFgInput(d, result);
            return result;
        }
    }
    const bool motion = d.tagMask == 0x02u;
    const bool depth = d.tagMask == 0x01u;
    if (d.viewport == 0 &&
        g_zeroMotionNativeOn.load(std::memory_order_acquire) &&
        ((motion && ExperimentalZeroMotion::Enabled()) ||
         (depth && ExperimentalZeroMotion::DepthEnabled()))) {
        if (auto* texture = ExperimentalZeroMotion::Select(tags, count, cmd, d, depth)) {
            sl::Resource replacement(sl::ResourceType::eTex2d, texture, nullptr, nullptr,
                static_cast<uint32_t>(D3D12_RESOURCE_STATE_COPY_SOURCE));
            replacement.width = d.zeroMotionWidth;
            replacement.height = d.zeroMotionHeight;
            replacement.nativeFormat = d.zeroMotionFormat;
            replacement.mipLevels = replacement.arrayLayers = 1;
            replacement.flags = 0;
            sl::ResourceTag tag(&replacement, tags[0].type,
                sl::ResourceLifecycle::eOnlyValidNow, &tags[0].extent);
            const auto result = real(viewport, &tag, 1, cmd);
            // Report the original metadata plus substitution status and the real
            // SL result. Do not retry the tag: the first call may have side effects.
            PublishFgInput(d, result);
            return result;
        }
    }
    const auto result = real(viewport, tags, count, cmd);
    PublishFgInput(d, result);
    return result;
}

sl::Result HookFgInputTagForFrame(const sl::FrameToken& frame, const sl::ViewportHandle& viewport,
                                 const sl::ResourceTag* tags, uint32_t count, sl::CommandBuffer* cmd)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputTagForFrame);
    if (!scope.entered)
        return sl::Result::eErrorInvalidState;
    auto* real = g_realInputTagForFrame.load();
    if (!real)
        return sl::Result::eErrorInvalidState;
    auto d = NewFgInput(ReflexProbeProtocol::FgInputTagForFrame);
    d.viewport = static_cast<uint32_t>(viewport);
    d.frame = static_cast<uint32_t>(frame);
    InspectFgTags(d, tags, count);
    const auto result = real(frame, viewport, tags, count, cmd);
    PublishFgInput(d, result);
    return result;
}

sl::Result HookFgInputFrameToken(sl::FrameToken*& token, const uint32_t* frameIndex)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputFrameToken);
    if (!scope.entered)
        return sl::Result::eErrorInvalidState;
    auto* real = g_realInputFrameToken.load();
    if (!real)
        return sl::Result::eErrorInvalidState;
    auto d = NewFgInput(ReflexProbeProtocol::FgInputFrameToken);
    if (IsFgInputTraceEnabled() && ExperimentalDeadzone::Enabled()) {
        d.explicitFrameIndex = frameIndex ? 1u : 0u;
        d.requestedFrame = frameIndex ? *frameIndex : 0u;
    }
    const auto result = real(token, frameIndex);
    if (result == sl::Result::eOk && token)
        d.frame = static_cast<uint32_t>(*token);
    if (IsFgInputTraceEnabled() && ExperimentalDeadzone::ContinueEnabled())
        ExperimentalDeadzone::ObserveToken(d.requestedFrame, d.frame,
            d.explicitFrameIndex && token && result == sl::Result::eOk);
    PublishFgInput(d, result);
    return result;
}

sl::Result HookFgInputFeatureLoaded(sl::Feature feature, bool loaded)
{
    const FgInputCallScope scope(ReflexProbeProtocol::FgInputFeatureLoaded);
    if (!scope.entered)
        return sl::Result::eErrorInvalidState;
    auto* real = g_realInputFeatureLoaded.load();
    if (!real)
        return sl::Result::eErrorInvalidState;
    const auto result = real(feature, loaded);
    if (feature == sl::kFeatureDLSS_G) {
        if (!loaded && result == sl::Result::eOk) {
            if (ExperimentalDeadzone::ContinueEnabled())
                ExperimentalDeadzone::g_faulted.store(true, std::memory_order_release);
            g_zeroMotionNativeOn.store(false, std::memory_order_release);
            g_hudlessReady.store(false, std::memory_order_release);
            if (g_continuityEverSubmitted.load(std::memory_order_acquire))
                g_continuityFaulted.store(true, std::memory_order_release);
        }
        auto d = NewFgInput(ReflexProbeProtocol::FgInputFeatureLoaded);
        d.loaded = loaded ? 1u : 0u;
        PublishFgInput(d, result);
    }
    return result;
}

struct FgInputExport { const char* name; const wchar_t* wideName; };
constexpr FgInputExport kFgInputExports[] = {
    {"slSetConstants", L"slSetConstants"},
    {"slSetTag", L"slSetTag"},
    {"slSetTagForFrame", L"slSetTagForFrame"},
    {"slGetNewFrameToken", L"slGetNewFrameToken"},
    {"slSetFeatureLoaded", L"slSetFeatureLoaded"}
};
static_assert(_countof(kFgInputExports) == ReflexProbeProtocol::FgInputApiCount);

volatile LONG g_fgInputDiscoverySeen[ReflexProbeProtocol::FgInputApiCount]{};

void NoteFgInputDiscovery(uint32_t api, LONG bit)
{
    if (!IsFgInputTraceEnabled() || api >= ReflexProbeProtocol::FgInputApiCount)
        return;
    if (!(InterlockedOr(&g_fgInputDiscoverySeen[api], bit) & bit))
        InterlockedOr(&g_shared->fgInputDiscoveryPending[api], bit);
}

int FindFgInputExport(const char* name)
{
    if (IsFgInputTraceEnabled()) {
        for (uint32_t i = 0; i < ReflexProbeProtocol::FgInputApiCount; ++i)
            if (strcmp(name, kFgInputExports[i].name) == 0)
                return static_cast<int>(i);
    }
    return -1;
}

// Read an already mapped PE64 export table without invoking GetProcAddress,
// version APIs, LoadLibrary, or modifying any export or code bytes.
// Return only a direct named export in an executable image section.
// The exception guard is limited to reading loader-owned image metadata.
FARPROC FindDirectImageExport(HMODULE module, const char* name)
{
    if (!module || !name)
        return nullptr;
    __try {
        const auto* base = reinterpret_cast<const unsigned char*>(module);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 ||
            dos->e_lfanew > 0x100000)
            return nullptr;
        const size_t ntOffset = static_cast<size_t>(dos->e_lfanew);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + ntOffset);
        if (nt->Signature != IMAGE_NT_SIGNATURE ||
            nt->FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER64) ||
            nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT)
            return nullptr;
        const size_t imageSize = nt->OptionalHeader.SizeOfImage;
        const size_t headerSize = nt->OptionalHeader.SizeOfHeaders;
        const size_t sectionOffset = ntOffset + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
            nt->FileHeader.SizeOfOptionalHeader;
        if (headerSize > imageSize || sectionOffset > headerSize ||
            nt->FileHeader.NumberOfSections >
                (headerSize - sectionOffset) / sizeof(IMAGE_SECTION_HEADER))
            return nullptr;

        const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        const size_t exportRva = dir.VirtualAddress;
        const size_t exportSize = dir.Size;
        if (!exportRva || exportRva >= imageSize ||
            exportSize < sizeof(IMAGE_EXPORT_DIRECTORY) || exportSize > imageSize - exportRva)
            return nullptr;
        const auto* exports = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(base + exportRva);
        const size_t namesRva = exports->AddressOfNames;
        const size_t ordinalsRva = exports->AddressOfNameOrdinals;
        const size_t functionsRva = exports->AddressOfFunctions;
        if (!namesRva || !ordinalsRva || !functionsRva ||
            namesRva >= imageSize || ordinalsRva >= imageSize || functionsRva >= imageSize ||
            exports->NumberOfNames > (imageSize - namesRva) / sizeof(DWORD) ||
            exports->NumberOfNames > (imageSize - ordinalsRva) / sizeof(WORD) ||
            exports->NumberOfFunctions > (imageSize - functionsRva) / sizeof(DWORD))
            return nullptr;
        const auto* names = reinterpret_cast<const DWORD*>(base + namesRva);
        const auto* ordinals = reinterpret_cast<const WORD*>(base + ordinalsRva);
        const auto* functions = reinterpret_cast<const DWORD*>(base + functionsRva);
        const size_t bytes = strlen(name) + 1;
        for (DWORD i = 0; i < exports->NumberOfNames; ++i) {
            const size_t rva = names[i];
            if (!rva || rva >= imageSize || bytes > imageSize - rva ||
                memcmp(base + rva, name, bytes))
                continue;
            const WORD ordinal = ordinals[i];
            if (ordinal >= exports->NumberOfFunctions)
                return nullptr;
            const size_t functionRva = functions[ordinal];
            // RVAs into the export directory are forwarded export strings.
            if (!functionRva || functionRva >= imageSize ||
                (functionRva >= exportRva && functionRva - exportRva < exportSize))
                return nullptr;
            const auto* sections = reinterpret_cast<const IMAGE_SECTION_HEADER*>(base + sectionOffset);
            for (WORD j = 0; j < nt->FileHeader.NumberOfSections; ++j) {
                const auto& section = sections[j];
                const size_t start = section.VirtualAddress;
                const size_t length = section.Misc.VirtualSize;
                if ((section.Characteristics & IMAGE_SCN_MEM_EXECUTE) &&
                    functionRva >= start && functionRva - start < length)
                    return reinterpret_cast<FARPROC>(const_cast<unsigned char*>(base + functionRva));
            }
            return nullptr;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    return nullptr;
}

bool VerifyEarlyDeadzoneInput(HMODULE module, const char* name, FARPROC result)
{
    // First correct the demonstrated race in this specific modern SL title.
    // Do not change the working Cyberpunk or legacy Streamline paths.
    if (!g_shared ||
        _wcsicmp(PathFileName(g_shared->targetPath), L"DeadzoneSteam-Win64-Shipping.exe") != 0)
        return false;
    // Require the modern feature resolver and frame-tag API as additional
    // ABI-family checks, not as a substitute for exact pointer verification.
    return FindDirectImageExport(module, "slGetFeatureFunction") &&
        FindDirectImageExport(module, "slSetTagForFrame") &&
        FindDirectImageExport(module, name) == result;
}

template<typename T>
FARPROC BindFgInputOriginal(std::atomic<T*>& original, FARPROC address, T* hook)
{
    auto* target = reinterpret_cast<T*>(address);
    T* expected = nullptr;
    if (target == hook)
        return address;
    if (!original.compare_exchange_strong(expected, target) && expected != target)
        return address;
    return reinterpret_cast<FARPROC>(hook);
}

FARPROC ResolveFgInputExport(uint32_t api, FARPROC address)
{
    using namespace ReflexProbeProtocol;
    switch (api) {
    case FgInputConstants: return BindFgInputOriginal(g_realInputConstants, address, &HookFgInputConstants);
    case FgInputTag: return BindFgInputOriginal(g_realInputTag, address, &HookFgInputTag);
    case FgInputTagForFrame: return BindFgInputOriginal(g_realInputTagForFrame, address, &HookFgInputTagForFrame);
    case FgInputFrameToken: return BindFgInputOriginal(g_realInputFrameToken, address, &HookFgInputFrameToken);
    case FgInputFeatureLoaded: return BindFgInputOriginal(g_realInputFeatureLoaded, address, &HookFgInputFeatureLoaded);
    default: return address;
    }
}

void CaptureFgOptions(const sl::DLSSGOptions& options, ReflexProbeProtocol::FgEventData& out)
{
    out.optionsPresent = 1;
    out.optionsVersion = static_cast<uint32_t>(options.structVersion);
    out.mode = static_cast<uint32_t>(options.mode);
    out.generatedFrames = options.numFramesToGenerate;
    out.forwardedGeneratedFrames = options.numFramesToGenerate;
    out.flags = static_cast<uint32_t>(options.flags);
    out.dynamicWidth = options.dynamicResWidth;
    out.dynamicHeight = options.dynamicResHeight;
    out.numBackBuffers = options.numBackBuffers;
    out.motionDepthWidth = options.mvecDepthWidth;
    out.motionDepthHeight = options.mvecDepthHeight;
    out.colorWidth = options.colorWidth;
    out.colorHeight = options.colorHeight;
    out.colorBufferFormat = options.colorBufferFormat;
    out.motionBufferFormat = options.mvecBufferFormat;
    out.depthBufferFormat = options.depthBufferFormat;
    out.hudlessBufferFormat = options.hudLessBufferFormat;
    out.uiBufferFormat = options.uiBufferFormat;
    out.errorCallbackPresent = options.onErrorCallback ? 1u : 0u;
    // Members are appended by version. Never read newer fields from an older
    // caller allocation, even though this observer was compiled with a newer SDK.
    if (options.structVersion >= 3)
        out.parallelism = static_cast<uint32_t>(options.queueParallelismMode);
    if (options.structVersion >= 4)
        out.uiRecomposition = static_cast<uint32_t>(options.enableUserInterfaceRecomposition);
    if (options.structVersion >= 5)
        memcpy(&out.targetFrameRateBits, &options.dynamicTargetFrameRate,
            sizeof(out.targetFrameRateBits));
}

sl::Result HookFgSetOptions(const sl::ViewportHandle& viewport, const sl::DLSSGOptions& options)
{
    PFun_slDLSSGSetOptions* real = g_realFgSetOptions;
    if (!real)
        return sl::Result::eErrorNotInitialized;

    ReflexProbeProtocol::FgEventData data{};
    data.viewport = static_cast<uint32_t>(viewport);
    CaptureFgOptions(options, data);

    const uint32_t version = static_cast<uint32_t>(options.structVersion);
    const bool knownVersion = version >= 1 && version <= 5;
    const bool forceAuto = g_shared &&
        ReadAcquire(&g_shared->fgForceOnWhenAuto) != 0;
    const bool forceOffAfterOn = g_shared &&
        ReadAcquire(&g_shared->fgForceOffAfterOn) != 0;
    const bool forceOffAlways = g_shared &&
        ReadAcquire(&g_shared->fgOffOverrideAlways) != 0;
    const bool overrideMultiplier = g_shared &&
        ReadAcquire(&g_shared->fgMultiplierOverrideEnabled) != 0;
    const bool overrideMenu = g_shared &&
        ReadAcquire(&g_shared->fgMenuOverrideEnabled) != 0;
    const bool menuOn = g_shared &&
        ReadAcquire(&g_shared->fgMenuOverrideOn) != 0;
    const bool overrideRetention = g_shared &&
        ReadAcquire(&g_shared->fgRetentionOverrideEnabled) != 0;
    const bool retainResources = g_shared &&
        ReadAcquire(&g_shared->fgRetentionOverrideOn) != 0;
    uint32_t mode = data.mode;
    uint32_t flags = data.flags;
    uint32_t frames = data.generatedFrames;
    if (knownVersion) {
        if (forceOffAfterOn && options.mode == sl::DLSSGMode::eOff) {
            uint32_t verifiedMode = 0;
            uint32_t verifiedFrames = 0;
            if (GetVerifiedFgRequest(data.viewport, verifiedMode, verifiedFrames)) {
                // Both policies reuse the same last successful active request.
                mode = verifiedMode;
                frames = verifiedFrames;
            } else if (forceOffAlways) {
                // No history yet: force On with the game's current frame count,
                // including zero. The multiplier policy below still takes priority.
                mode = static_cast<uint32_t>(sl::DLSSGMode::eOn);
            }
        }
        // Apply Auto -> On also when an Off request reused a verified Auto mode.
        if (forceAuto && mode == static_cast<uint32_t>(sl::DLSSGMode::eAuto))
            mode = static_cast<uint32_t>(sl::DLSSGMode::eOn);
        // Only change the numeric count for fixed modes. An Off request is
        // otherwise kept Off; Dynamic MFG and unknown modes are never changed.
        if (overrideMultiplier &&
            (options.mode == sl::DLSSGMode::eOff ||
             options.mode == sl::DLSSGMode::eOn ||
             options.mode == sl::DLSSGMode::eAuto)) {
            const LONG selected = ReadAcquire(&g_shared->fgMultiplierFrames);
            if (selected >= 1 && selected <= 5)
                frames = static_cast<uint32_t>(selected);
        }
        if (overrideMenu)
            flags = menuOn ? (flags | 0x10u) : (flags & ~0x10u);
        if (overrideRetention)
            flags = retainResources ? (flags | 0x08u) : (flags & ~0x08u);
    }
    data.forwardedMode = mode;
    data.forwardedFlags = flags;
    data.forwardedGeneratedFrames = frames;
    const bool allowOffBootstrap = knownVersion && forceOffAfterOn &&
        forceOffAlways && options.mode == sl::DLSSGMode::eOff &&
        mode == static_cast<uint32_t>(sl::DLSSGMode::eOn);

    if (mode == data.mode && frames == data.generatedFrames &&
        flags == data.flags) {
        // The ordinary observational path remains a direct pass-through.
        const sl::Result result = real(viewport, options);
        RememberVerifiedFgRequest(data.viewport, data, result, allowOffBootstrap);
        UpdateZeroMotionGate(data, result);
        PublishFgEvent(ReflexProbeProtocol::FgEventSetOptions, data, static_cast<LONG>(result));
        ContinueFgInputs(viewport, data, result);
        ContinueDeadzoneInputs(viewport, data, result);
        return result;
    }

    // Version-aware local copy. Do not read members appended after the
    // caller's version; unknown future versions always pass through above.
    sl::DLSSGOptions forwarded{};
    forwarded.next = options.next;
    forwarded.structType = options.structType;
    forwarded.structVersion = options.structVersion;
    forwarded.mode = static_cast<sl::DLSSGMode>(mode);
    forwarded.numFramesToGenerate = frames;
    forwarded.flags = static_cast<sl::DLSSGFlags>(flags);
    forwarded.dynamicResWidth = options.dynamicResWidth;
    forwarded.dynamicResHeight = options.dynamicResHeight;
    forwarded.numBackBuffers = options.numBackBuffers;
    forwarded.mvecDepthWidth = options.mvecDepthWidth;
    forwarded.mvecDepthHeight = options.mvecDepthHeight;
    forwarded.colorWidth = options.colorWidth;
    forwarded.colorHeight = options.colorHeight;
    forwarded.colorBufferFormat = options.colorBufferFormat;
    forwarded.mvecBufferFormat = options.mvecBufferFormat;
    forwarded.depthBufferFormat = options.depthBufferFormat;
    forwarded.hudLessBufferFormat = options.hudLessBufferFormat;
    forwarded.uiBufferFormat = options.uiBufferFormat;
    forwarded.onErrorCallback = options.onErrorCallback;
    if (version >= 2)
        forwarded.bReserved15 = options.bReserved15;
    if (version >= 3)
        forwarded.queueParallelismMode = options.queueParallelismMode;
    if (version >= 4)
        forwarded.enableUserInterfaceRecomposition = options.enableUserInterfaceRecomposition;
    if (version >= 5)
        forwarded.dynamicTargetFrameRate = options.dynamicTargetFrameRate;

    const sl::Result result = real(viewport, forwarded);
    RememberVerifiedFgRequest(data.viewport, data, result, allowOffBootstrap);
    UpdateZeroMotionGate(data, result);
    PublishFgEvent(ReflexProbeProtocol::FgEventSetOptions, data, static_cast<LONG>(result));
    ContinueFgInputs(viewport, data, result);
    ContinueDeadzoneInputs(viewport, data, result);
    return result;
}

sl::Result HookFgGetState(const sl::ViewportHandle& viewport, sl::DLSSGState& state,
                          const sl::DLSSGOptions* options)
{
    PFun_slDLSSGGetState* real = g_realFgGetState;
    if (!real)
        return sl::Result::eErrorNotInitialized;

    ReflexProbeProtocol::FgEventData data{};
    data.viewport = static_cast<uint32_t>(viewport);
    // Record the version before forwarding; the game owns this output buffer.
    data.stateVersion = static_cast<uint32_t>(state.structVersion);
    if (options)
        CaptureFgOptions(*options, data);

    const sl::Result result = real(viewport, state, options);
    if (result == sl::Result::eOk) {
        data.stateValid = 1;
        data.status = static_cast<uint32_t>(state.status);
        data.minDimension = state.minWidthOrHeight;
        data.framesPresented = state.numFramesActuallyPresented;
        if (data.stateVersion >= 2) {
            data.maxGeneratedFrames = state.numFramesToGenerateMax;
            data.vsyncAvailable = static_cast<uint32_t>(state.bIsVsyncSupportAvailable);
        }
        if (data.stateVersion >= 4)
            data.dynamicMfgAvailable = static_cast<uint32_t>(state.bIsDynamicMFGSupported);
    }
    if (data.viewport == 0 && IsFgInputTraceEnabled() && ExperimentalDeadzone::ContinueEnabled())
        ExperimentalDeadzone::EndFrameObservation();
    PublishFgEvent(ReflexProbeProtocol::FgEventGetState, data, static_cast<LONG>(result));
    return result;
}

void PublishFgFunction(void* function, LONG bit)
{
    if (!g_shared || !function)
        return;

    MEMORY_BASIC_INFORMATION memory{};
    wchar_t modulePath[ReflexProbeProtocol::kPathChars]{};
    if (VirtualQuery(function, &memory, sizeof(memory)) &&
        GetModulePath(reinterpret_cast<HMODULE>(memory.AllocationBase),
            modulePath, _countof(modulePath))) {
        wcsncpy_s(g_shared->fgPath, _countof(g_shared->fgPath), modulePath, _TRUNCATE);
        GetFileVersionString(modulePath, g_shared->fgVersion, _countof(g_shared->fgVersion));
    }
    wcsncpy_s(g_shared->fgMethod, _countof(g_shared->fgMethod),
        g_modernInterceptionMethod, _TRUNCATE);
    InterlockedOr(&g_shared->fgHookBits, bit);
}

void PublishReflexModule(HMODULE module, ReflexProbeProtocol::HookState state,
                         const wchar_t* interceptionMethod)
{
    if (!g_shared || !module)
        return;

    const wchar_t* method =
        interceptionMethod && *interceptionMethod ? interceptionMethod : L"unknown";

    wchar_t modulePath[ReflexProbeProtocol::kPathChars]{};
    if (!GetModulePath(module, modulePath, _countof(modulePath)))
        wcscpy_s(modulePath, L"Reflex module");

    GetFileVersionString(modulePath, g_shared->reflexVersion,
        _countof(g_shared->reflexVersion));
    _snwprintf_s(g_shared->reflexPath, _countof(g_shared->reflexPath), _TRUNCATE,
        L"%s\r\nInterception method: %s", modulePath, method);

    InterlockedExchange(&g_shared->hookState, static_cast<LONG>(state));
}

void PublishReflexFunction(void* function, const wchar_t* interceptionMethod)
{
    if (!g_shared || !function)
        return;

    const wchar_t* method =
        interceptionMethod && *interceptionMethod ? interceptionMethod : L"unknown";

    MEMORY_BASIC_INFORMATION memory{};
    if (VirtualQuery(function, &memory, sizeof(memory))) {
        PublishReflexModule(reinterpret_cast<HMODULE>(memory.AllocationBase),
            ReflexProbeProtocol::HookStateHooked, method);
    } else {
        _snwprintf_s(g_shared->reflexPath, _countof(g_shared->reflexPath), _TRUNCATE,
            L"Reflex module\r\nInterception method: %s", method);
        g_shared->reflexVersion[0] = 0;
            InterlockedExchange(&g_shared->hookState, ReflexProbeProtocol::HookStateHooked);
    }
}

LONG NvapiModeFromSleepParams(const NvapiSleepModePrefix& params)
{
    if (!params.lowLatencyMode)
        return 0;
    return params.lowLatencyBoost ? 2 : 1;
}

int32_t __cdecl HookNvapiD3DSetSleepMode(void* device, void* params)
{
    PFunNvapiD3DSetSleepMode* real = g_realNvapiD3DSetSleepMode;
    if (!real)
        return -4; // NVAPI_API_NOT_INITIALIZED

    if (!params)
        return real(device, params);

    const auto* requested = static_cast<const NvapiSleepModePrefix*>(params);
    const uint32_t structSize = requested->version & 0xffffu;
    if (structSize < sizeof(NvapiSleepModePrefix) || structSize > kNvapiSleepModeMaxBytes) {
        OutputDebugStringW(
            L"ReflexProbe64: NVAPI SetSleepMode structure size is outside the supported copy range; forwarding unchanged.\n");
        return real(device, params);
    }

    alignas(8) unsigned char forwardedBytes[kNvapiSleepModeMaxBytes]{};
    memcpy(forwardedBytes, params, structSize);
    auto* forwarded = reinterpret_cast<NvapiSleepModePrefix*>(forwardedBytes);

    const LONG requestedMode = NvapiModeFromSleepParams(*requested);
    if (g_shared &&
        ReadAcquire(&g_shared->forceBoostWhenOn) != 0 &&
        forwarded->lowLatencyMode && !forwarded->lowLatencyBoost) {
        forwarded->lowLatencyBoost = 1;
    }

    const LONG effectiveMode = NvapiModeFromSleepParams(*forwarded);
    const uint32_t effectiveUs = ApplyConfiguredOverride(requested->minimumIntervalUs);
    forwarded->minimumIntervalUs = effectiveUs;

    const int32_t result = real(device, forwarded);
    PublishSettingsEvent(ReflexProbeProtocol::ReflexBackendNativeNvapiD3D,
        requestedMode, effectiveMode, requested->minimumIntervalUs,
        effectiveUs, static_cast<LONG>(result));

    InterlockedExchange(&g_nativeNvapiCaptured, 1);
    return result;
}

int32_t __cdecl HookNvapiD3DSleep(void* device)
{
    PFunNvapiD3DSleep* real = g_realNvapiD3DSleep;
    if (!real)
        return -4; // NVAPI_API_NOT_INITIALIZED

    const int32_t result = real(device);
    PublishSleepEvent(ReflexProbeProtocol::ReflexBackendNativeNvapiD3D,
        static_cast<LONG>(result));
    return result;
}

void* __cdecl HookNvapiQueryInterface(uint32_t interfaceId)
{
    PFunNvapiQueryInterface* real = g_realNvapiQueryInterface;
    if (!real)
        return nullptr;

    void* function = real(interfaceId);
    if (!function)
        return function;

    if (interfaceId == kNvapiD3DSetSleepModeId && IsReflexProbingEnabled() &&
        !HasStreamlineReflexBoundary()) {
        g_realNvapiD3DSetSleepMode =
            reinterpret_cast<PFunNvapiD3DSetSleepMode*>(function);
        SetBackend(ReflexProbeProtocol::ReflexBackendNativeNvapiD3D);
        PublishReflexFunction(function, g_nvapiQueryInterceptionMethod);
        InterlockedExchange(&g_nativeNvapiCaptured, 1);
        return reinterpret_cast<void*>(&HookNvapiD3DSetSleepMode);
    }

    if (interfaceId == kNvapiD3DSleepId && IsReflexProbingEnabled() &&
        g_shared->countReflexSleepCalls) {
        g_realNvapiD3DSleep = reinterpret_cast<PFunNvapiD3DSleep*>(function);
        return reinterpret_cast<void*>(&HookNvapiD3DSleep);
    }

    return function;
}

sl::Result HookReflexSleep(const sl::FrameToken& frame)
{
    PFun_slReflexSleep* real = g_realReflexSleep;
    if (!real)
        return sl::Result::eErrorNotInitialized;

    const sl::Result result = real(frame);
    PublishSleepEvent(ReflexProbeProtocol::ReflexBackendModernSetOptions,
        static_cast<LONG>(result));
    return result;
}

sl::Result HookReflexSetOptions(const sl::ReflexOptions& options)
{
    PFun_slReflexSetOptions* real = g_realReflexSetOptions;
    if (!real)
        return sl::Result::eErrorNotInitialized;

    sl::ReflexOptions forwarded = options;
    const LONG requestedMode = static_cast<LONG>(options.mode);
    const bool keepReflex = IsFgInputTraceEnabled() && ExperimentalDeadzone::KeepReflexEnabled();
    const bool retain = keepReflex && requestedMode == 0 &&
        ExperimentalDeadzone::g_reflexWasActive.load(std::memory_order_acquire);
    const LONG effectiveMode = ApplyConfiguredModeOverride(retain ? 1 : requestedMode);
    const uint32_t effectiveUs = ApplyConfiguredOverride(options.frameLimitUs);
    forwarded.mode = static_cast<sl::ReflexMode>(effectiveMode);
    forwarded.frameLimitUs = effectiveUs;

    const sl::Result result = real(forwarded);
    if (keepReflex) {
        if (result != sl::Result::eOk)
            ExperimentalDeadzone::g_reflexWasActive.store(false, std::memory_order_release);
        else if (requestedMode == 1 || requestedMode == 2)
            ExperimentalDeadzone::g_reflexWasActive.store(true, std::memory_order_release);
    }
    PublishSettingsEvent(ReflexProbeProtocol::ReflexBackendModernSetOptions,
        requestedMode, effectiveMode, options.frameLimitUs, effectiveUs,
        static_cast<LONG>(result));
    return result;
}

bool HookLegacySetFeatureConstants(uint32_t feature, const void* constants,
                                   uint32_t frameIndex, uint32_t id)
{
    PFunLegacySetFeatureConstants* real = g_realLegacySetFeatureConstants;
    if (!real)
        return false;

    if (!IsReflexProbingEnabled() || feature != kLegacyFeatureReflex || !constants)
        return real(feature, constants, frameIndex, id);

    const auto* requested = static_cast<const LegacyReflexConstants*>(constants);
    LegacyReflexConstants forwarded = *requested;
    const LONG requestedMode = static_cast<LONG>(requested->mode);
    const LONG effectiveMode = ApplyConfiguredModeOverride(requestedMode);
    const uint32_t effectiveUs = ApplyConfiguredOverride(requested->frameLimitUs);
    forwarded.mode = static_cast<int32_t>(effectiveMode);
    forwarded.frameLimitUs = effectiveUs;

    const bool result = real(feature, &forwarded, frameIndex, id);
    PublishSettingsEvent(ReflexProbeProtocol::ReflexBackendLegacyFeatureConstants,
        requestedMode, effectiveMode, requested->frameLimitUs,
        effectiveUs, result ? 0 : 1);
    return result;
}

bool HookLegacyPluginSetConstants(const void* constants, uint32_t frameIndex, uint32_t id)
{
    PFunLegacyPluginSetConstants* real = g_realLegacyPluginSetConstants;
    if (!real)
        return false;

    if (!constants)
        return real(constants, frameIndex, id);

    const auto* requested = static_cast<const LegacyReflexConstants*>(constants);
    LegacyReflexConstants forwarded = *requested;
    const LONG requestedMode = static_cast<LONG>(requested->mode);
    const LONG effectiveMode = ApplyConfiguredModeOverride(requestedMode);
    const uint32_t effectiveUs = ApplyConfiguredOverride(requested->frameLimitUs);
    forwarded.mode = static_cast<int32_t>(effectiveMode);
    forwarded.frameLimitUs = effectiveUs;

    const bool result = real(&forwarded, frameIndex, id);
    PublishSettingsEvent(ReflexProbeProtocol::ReflexBackendLegacyPluginConstants,
        requestedMode, effectiveMode, requested->frameLimitUs,
        effectiveUs, result ? 0 : 1);
    return result;
}

void* HookLegacyPluginGetFunction(const char* functionName)
{
    PFunLegacyPluginGetFunction* real = g_realLegacyPluginGetFunction;
    if (!real)
        return nullptr;

    void* function = real(functionName);
    if (!functionName || !function)
        return function;

    if (IsReflexProbingEnabled() && strcmp(functionName, "slSetConstants") == 0) {
        g_realLegacyPluginSetConstants =
            reinterpret_cast<PFunLegacyPluginSetConstants*>(function);
        SetBackend(ReflexProbeProtocol::ReflexBackendLegacyPluginConstants);
        PublishReflexFunction(function,
            L"SL1 slGetPluginFunction via interposer GetProcAddress IAT");
        return reinterpret_cast<void*>(&HookLegacyPluginSetConstants);
    }

    return function;
}

FARPROC WINAPI HookInterposerGetProcAddress(HMODULE module, LPCSTR procName)
{
    PFunGetProcAddress* real = g_realGetProcAddress;
    if (!real)
        return nullptr;

    FARPROC result = real(module, procName);
    if (!result || !module || !procName)
        return result;

    // GetProcAddress also accepts ordinals encoded as small pointer values.
    if (reinterpret_cast<uintptr_t>(procName) <= 0xFFFFu)
        return result;

    if (!IsReflexProbingEnabled() || strcmp(procName, "slGetPluginFunction") != 0)
        return result;

    wchar_t modulePath[ReflexProbeProtocol::kPathChars]{};
    if (!GetModulePath(module, modulePath, _countof(modulePath)) ||
        _wcsicmp(PathFileName(modulePath), L"sl.reflex.dll") != 0) {
        return result;
    }

    g_realLegacyPluginGetFunction = reinterpret_cast<PFunLegacyPluginGetFunction*>(result);
    SetBackend(ReflexProbeProtocol::ReflexBackendLegacyPluginConstants);
    PublishReflexModule(module, ReflexProbeProtocol::HookStateReflexFound,
        L"SL1 slGetPluginFunction via interposer GetProcAddress IAT");
    return reinterpret_cast<FARPROC>(&HookLegacyPluginGetFunction);
}

sl::Result HookGetFeatureFunction(sl::Feature feature, const char* functionName, void*& function)
{
    PFun_slGetFeatureFunction* real = g_realGetFeatureFunction;
    if (!real)
        return sl::Result::eErrorNotInitialized;

    const sl::Result result = real(feature, functionName, function);
    if (functionName) {
        const int api = FindFgInputExport(functionName);
        if (api >= 0)
            NoteFgInputDiscovery(static_cast<uint32_t>(api),
                ReflexProbeProtocol::FgDiscoveryFeatureResolver);
    }
    if (result != sl::Result::eOk || !functionName || !function)
        return result;

    if (IsFgProbingEnabled() && feature == sl::kFeatureDLSS_G &&
        strcmp(functionName, "slDLSSGSetOptions") == 0) {
        g_realFgSetOptions = reinterpret_cast<PFun_slDLSSGSetOptions*>(function);
        PublishFgFunction(function, 1);
        function = reinterpret_cast<void*>(&HookFgSetOptions);
    } else if (IsFgProbingEnabled() && g_shared->wrapFgGetState &&
               feature == sl::kFeatureDLSS_G &&
               strcmp(functionName, "slDLSSGGetState") == 0) {
        g_realFgGetState = reinterpret_cast<PFun_slDLSSGGetState*>(function);
        PublishFgFunction(function, 2);
        function = reinterpret_cast<void*>(&HookFgGetState);
    } else if (IsReflexProbingEnabled() && strcmp(functionName, "slReflexSetOptions") == 0) {
        g_realReflexSetOptions = reinterpret_cast<PFun_slReflexSetOptions*>(function);
        SetBackend(ReflexProbeProtocol::ReflexBackendModernSetOptions);
        PublishReflexFunction(function, g_modernInterceptionMethod);
        function = reinterpret_cast<void*>(&HookReflexSetOptions);
        InterlockedExchange(&g_modernReflexCaptured, 1);
    } else if (IsReflexProbingEnabled() && strcmp(functionName, "slReflexSleep") == 0 &&
               g_shared->countReflexSleepCalls) {
        g_realReflexSleep = reinterpret_cast<PFun_slReflexSleep*>(function);
        function = reinterpret_cast<void*>(&HookReflexSleep);
    }

    return result;
}

FARPROC WINAPI HookApplicationGetProcAddress(HMODULE module, LPCSTR procName)
{
    PFunGetProcAddress* real = g_realGetProcAddress;
    if (!real)
        return nullptr;

    FARPROC result = real(module, procName);
    if (!module || !procName || reinterpret_cast<uintptr_t>(procName) <= 0xFFFFu)
        return result;

    const int inputApi = FindFgInputExport(procName);
    if (inputApi >= 0) {
        const auto api = static_cast<uint32_t>(inputApi);
        NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryResolverSeen);
        if (!result)
            NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryResolverNull);
    }
    if (!result)
        return result;

    // Most GetProcAddress calls are unrelated to Reflex/FG/DXGI. Do not
    // query loader paths or caller modules until an interesting name appears.
    // Presentation-only users asked us to observe DXGI, not to substitute
    // any Streamline resolver pointer. The generic GetProcAddress IAT hook
    // is shared plumbing; individual feature substitution is NOT shared.
    const bool streamlineName = (IsReflexProbingEnabled() || IsFgProbingEnabled()) &&
        strcmp(procName, "slGetFeatureFunction") == 0;
    // Reject unrelated exports before consulting the Streamline backend state.
    // GetProcAddress can be common even when no NVAPI function is requested.
    const bool nvapiName = IsReflexProbingEnabled() &&
        (strcmp(procName, "nvapi_QueryInterface") == 0 ||
         (g_shared->countReflexSleepCalls &&
          strcmp(procName, "NvAPI_D3D_Sleep") == 0)) &&
        !HasStreamlineReflexBoundary();
    const bool presentationName = IsPresentationProbingEnabled() &&
        PresentationDxgi::IsDynamicExportName(procName);
    if (!streamlineName && !nvapiName && !presentationName && inputApi < 0)
        return result;

    wchar_t modulePath[ReflexProbeProtocol::kPathChars]{};
    if (!GetModulePath(module, modulePath, _countof(modulePath)))
        return result;

    const wchar_t* moduleName = PathFileName(modulePath);

    if (IsPresentationProbingEnabled() &&
        PresentationDxgi::IsApplicationCaller(_ReturnAddress())) {
        FARPROC presentation = PresentationDxgi::ResolveDynamic(module, procName, result);
        if (presentation != result)
            return presentation;
    }

    if (IsReflexProbingEnabled() && strcmp(procName, "nvapi_QueryInterface") == 0 &&
        _wcsicmp(moduleName, L"nvapi64.dll") == 0) {
        g_realNvapiQueryInterface = reinterpret_cast<PFunNvapiQueryInterface*>(result);
        g_nvapiQueryInterceptionMethod =
            L"native NVAPI D3D SetSleepMode via application GetProcAddress IAT";
        return reinterpret_cast<FARPROC>(&HookNvapiQueryInterface);
    }

    if (IsReflexProbingEnabled() && strcmp(procName, "NvAPI_D3D_Sleep") == 0 &&
        _wcsicmp(moduleName, L"nvapi64.dll") == 0 &&
        g_shared->countReflexSleepCalls) {
        g_realNvapiD3DSleep = reinterpret_cast<PFunNvapiD3DSleep*>(result);
        return reinterpret_cast<FARPROC>(&HookNvapiD3DSleep);
    }

    if (inputApi >= 0 && _wcsicmp(moduleName, L"sl.interposer.dll") != 0)
        NoteFgInputDiscovery(static_cast<uint32_t>(inputApi),
            ReflexProbeProtocol::FgDiscoveryOtherModule);

    if (inputApi >= 0 && _wcsicmp(moduleName, L"sl.interposer.dll") == 0) {
        // Preserve strict pointer identity and caller ownership. Deadzone
        // resolves these exports before the worker can publish verification.
        const uint32_t api = static_cast<uint32_t>(inputApi);
        if (g_fgInputModernInterposer.load(std::memory_order_acquire) != module) {
            NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryBeforeVerification);
            if (!VerifyEarlyDeadzoneInput(module, procName, result)) {
                NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryEarlyExportRejected);
                return result;
            }
            NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryEarlyExportVerified);
        } else if (g_fgInputVerifiedExports[api].load(std::memory_order_acquire) != result) {
            NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryPointerMismatch);
            return result;
        }
        if (!PresentationDxgi::IsApplicationCaller(_ReturnAddress())) {
            NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryCallerRejected);
            return result;
        }
        const FARPROC hook = ResolveFgInputExport(api, result);
        if (hook != result) {
            InterlockedOr(&g_shared->fgHookBits, ReflexProbeProtocol::kFgInputFirstHookBit << api);
            NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryDynamicArmed);
        } else {
            NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryBindingRejected);
        }
        return hook;
    }

    if (!streamlineName || _wcsicmp(moduleName, L"sl.interposer.dll") != 0) {
        return result;
    }

    g_realGetFeatureFunction = reinterpret_cast<PFun_slGetFeatureFunction*>(result);
    SetModernInterceptionMethodFromAddress(_ReturnAddress(), L"GetProcAddress IAT");
    if (IsReflexProbingEnabled()) {
        SetBackend(ReflexProbeProtocol::ReflexBackendModernSetOptions);
        PublishReflexModule(module, ReflexProbeProtocol::HookStateReflexFound,
            g_modernInterceptionMethod);
    }
    return reinterpret_cast<FARPROC>(&HookGetFeatureFunction);
}

bool PatchImportSlot(IMAGE_THUNK_DATA64* thunk, void* replacement, const wchar_t* functionName)
{
    DWORD oldProtect = 0;
    if (!VirtualProtect(&thunk->u1.Function, sizeof(thunk->u1.Function), PAGE_READWRITE, &oldProtect)) {
        wchar_t error[224]{};
        swprintf_s(error, L"VirtualProtect failed while patching the %s IAT slot (%lu).",
            functionName, GetLastError());
        SetSharedError(error);
        return false;
    }

    InterlockedExchangePointer(
        reinterpret_cast<PVOID volatile*>(&thunk->u1.Function), replacement);

    DWORD ignored = 0;
    if (!VirtualProtect(&thunk->u1.Function, sizeof(thunk->u1.Function), oldProtect, &ignored)) {
        wchar_t error[224]{};
        swprintf_s(error, L"VirtualProtect failed restoring the %s IAT slot (%lu).",
            functionName, GetLastError());
        SetSharedError(error);
        return false;
    }

    return true;
}

bool PatchApplicationNvapiResolver(bool& armedAny)
{
    armedAny = false;

    HMODULE module = GetModuleHandleW(nullptr);
    if (!module)
        return true;

    auto* base = reinterpret_cast<unsigned char*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return true;

    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return true;
    }

    const IMAGE_DATA_DIRECTORY& imports =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress || !imports.Size)
        return true;

    HMODULE nvapi = GetModuleHandleW(L"nvapi64.dll");
    void* expectedQuery = nvapi
        ? reinterpret_cast<void*>(GetProcAddress(nvapi, "nvapi_QueryInterface"))
        : nullptr;
    void* expectedSetSleepMode = nvapi
        ? reinterpret_cast<void*>(GetProcAddress(nvapi, "NvAPI_D3D_SetSleepMode"))
        : nullptr;
    void* expectedSleep = nvapi
        ? reinterpret_cast<void*>(GetProcAddress(nvapi, "NvAPI_D3D_Sleep"))
        : nullptr;

    auto* descriptor = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
        base + imports.VirtualAddress);
    for (; descriptor->Name; ++descriptor) {
        if (!descriptor->FirstThunk)
            continue;

        const char* dllName = reinterpret_cast<const char*>(base + descriptor->Name);
        if (_stricmp(dllName, "nvapi64.dll") != 0)
            continue;

        auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + descriptor->FirstThunk);
        auto* names = descriptor->OriginalFirstThunk
            ? reinterpret_cast<IMAGE_THUNK_DATA64*>(base + descriptor->OriginalFirstThunk)
            : nullptr;

        for (size_t index = 0; thunk[index].u1.Function; ++index) {
            void* current =
                reinterpret_cast<void*>(static_cast<uintptr_t>(thunk[index].u1.Function));
            const char* importedName = nullptr;

            if (names && names[index].u1.AddressOfData &&
                !IMAGE_SNAP_BY_ORDINAL64(names[index].u1.Ordinal)) {
                auto* imported = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
                    base + names[index].u1.AddressOfData);
                importedName = reinterpret_cast<const char*>(imported->Name);
            }

            const bool queryMatches =
                (importedName && strcmp(importedName, "nvapi_QueryInterface") == 0) ||
                (expectedQuery && current == expectedQuery);
            if (queryMatches) {
                armedAny = true;
                if (current != reinterpret_cast<void*>(&HookNvapiQueryInterface)) {
                    g_realNvapiQueryInterface =
                        reinterpret_cast<PFunNvapiQueryInterface*>(current);
                    g_nvapiQueryInterceptionMethod =
                        L"native NVAPI D3D SetSleepMode via application nvapi_QueryInterface IAT";
                    if (!PatchImportSlot(&thunk[index],
                            reinterpret_cast<void*>(&HookNvapiQueryInterface),
                            L"nvapi_QueryInterface (native NVAPI Reflex resolver)")) {
                        return false;
                    }
                }
                continue;
            }

            const bool setSleepModeMatches =
                (importedName && strcmp(importedName, "NvAPI_D3D_SetSleepMode") == 0) ||
                (expectedSetSleepMode && current == expectedSetSleepMode);
            if (setSleepModeMatches) {
                armedAny = true;
                if (current != reinterpret_cast<void*>(&HookNvapiD3DSetSleepMode)) {
                    g_realNvapiD3DSetSleepMode =
                        reinterpret_cast<PFunNvapiD3DSetSleepMode*>(current);
                    if (!PatchImportSlot(&thunk[index],
                            reinterpret_cast<void*>(&HookNvapiD3DSetSleepMode),
                            L"NvAPI_D3D_SetSleepMode")) {
                        return false;
                    }
                    SetBackend(ReflexProbeProtocol::ReflexBackendNativeNvapiD3D);
                    PublishReflexFunction(current,
                        L"native NVAPI D3D SetSleepMode via application IAT");
                }
            }

            const bool sleepMatches =
                (importedName && strcmp(importedName, "NvAPI_D3D_Sleep") == 0) ||
                (expectedSleep && current == expectedSleep);
            if (sleepMatches && g_shared && g_shared->countReflexSleepCalls) {
                armedAny = true;
                if (current != reinterpret_cast<void*>(&HookNvapiD3DSleep)) {
                    g_realNvapiD3DSleep =
                        reinterpret_cast<PFunNvapiD3DSleep*>(current);
                    if (!PatchImportSlot(&thunk[index],
                            reinterpret_cast<void*>(&HookNvapiD3DSleep),
                            L"NvAPI_D3D_Sleep")) {
                        return false;
                    }
                }
            }
        }
    }

    return true;
}

// Loaded once by the discovery worker; the Windows directory does not change
// within the lifetime of the injected process. No hot-path initialization.
wchar_t g_windowsDirectory[MAX_PATH]{};
size_t g_windowsDirectoryLength = 0;

bool IsPathUnderWindowsDirectory(const wchar_t* path)
{
    if (!path || !path[0] || !g_windowsDirectoryLength)
        return false;

    const wchar_t* windowsDirectory = g_windowsDirectory;
    const size_t length = g_windowsDirectoryLength;
    if (_wcsnicmp(path, windowsDirectory, length) != 0)
        return false;

    const wchar_t boundary = path[length];
    return boundary == 0 || boundary == L'\\' || boundary == L'/';
}

bool ShouldPatchGetProcAddressResolver(HMODULE module)
{
    wchar_t modulePath[ReflexProbeProtocol::kPathChars]{};
    if (!GetModulePath(module, modulePath, _countof(modulePath)))
        return false;

    const wchar_t* moduleName = PathFileName(modulePath);

    // The SL1 interposer has its own plugin-gateway hook. Do not replace that
    // GetProcAddress slot with the modern/application resolver hook.
    if (_wcsicmp(moduleName, L"sl.interposer.dll") == 0 ||
        _wcsicmp(moduleName, L"ReflexProbe64.dll") == 0) {
        return false;
    }

    // System DLLs do not originate application Streamline feature lookups. Keeping
    // their IATs untouched also limits this discovery hook to game/engine/plugin code.
    if (IsPathUnderWindowsDirectory(modulePath))
        return false;

    return true;
}

bool PatchGetProcAddressResolverInModule(HMODULE module)
{
    if (!module || !ShouldPatchGetProcAddressResolver(module))
        return true;

    auto* base = reinterpret_cast<unsigned char*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return true;

    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return true;
    }

    const IMAGE_DATA_DIRECTORY& imports =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress || !imports.Size)
        return true;

    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    void* expectedGetProcAddress = kernel32
        ? reinterpret_cast<void*>(GetProcAddress(kernel32, "GetProcAddress"))
        : nullptr;
    if (!expectedGetProcAddress)
        return true;

    auto* descriptor = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
        base + imports.VirtualAddress);
    for (; descriptor->Name; ++descriptor) {
        if (!descriptor->FirstThunk)
            continue;

        auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + descriptor->FirstThunk);
        for (size_t index = 0; thunk[index].u1.Function; ++index) {
            void* current =
                reinterpret_cast<void*>(static_cast<uintptr_t>(thunk[index].u1.Function));
            // The canonical function pointer, not the import-name hint,
            // decides ownership. Never replace another injector's trampoline.
            if (current != expectedGetProcAddress &&
                current != reinterpret_cast<void*>(&HookApplicationGetProcAddress)) {
                continue;
            }

            if (current == reinterpret_cast<void*>(&HookApplicationGetProcAddress))
                continue;

            // Do not trample another injector/overlay that already replaced this import.
            // All slots we own should still contain the canonical Kernel32 resolver.
            if (current != expectedGetProcAddress)
                continue;

            if (!g_realGetProcAddress) {
                g_realGetProcAddress =
                    reinterpret_cast<PFunGetProcAddress*>(expectedGetProcAddress);
            }

            if (!PatchImportSlot(&thunk[index],
                    reinterpret_cast<void*>(&HookApplicationGetProcAddress),
                    L"GetProcAddress (Reflex resolver)")) {
                return false;
            }
        }
    }

    return true;
}

struct StreamlineScanContext {
    HMODULE interposer = nullptr;
    void* modernResolver = nullptr;
    void* legacySetConstants = nullptr;
    bool legacy = false;
    FARPROC inputExports[ReflexProbeProtocol::FgInputApiCount]{};
};

bool PatchLegacyPluginGatewayResolver(HMODULE module, bool& sawTarget,
                                      const StreamlineScanContext& context)
{
    sawTarget = false;

    if (!IsReflexProbingEnabled() || !context.interposer ||
        module != context.interposer || !context.legacy)
        return true;

    auto* base = reinterpret_cast<unsigned char*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return true;

    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        return true;

    const IMAGE_DATA_DIRECTORY& imports =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress || !imports.Size)
        return true;

    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    void* expectedGetProcAddress = kernel32
        ? reinterpret_cast<void*>(GetProcAddress(kernel32, "GetProcAddress"))
        : nullptr;

    auto* descriptor = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress);
    for (; descriptor->Name; ++descriptor) {
        if (!descriptor->FirstThunk)
            continue;

        auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + descriptor->FirstThunk);
        auto* names = descriptor->OriginalFirstThunk
            ? reinterpret_cast<IMAGE_THUNK_DATA64*>(base + descriptor->OriginalFirstThunk)
            : nullptr;

        for (size_t index = 0; thunk[index].u1.Function; ++index) {
            void* current = reinterpret_cast<void*>(static_cast<uintptr_t>(thunk[index].u1.Function));
            bool nameMatches = false;

            if (names && names[index].u1.AddressOfData &&
                !IMAGE_SNAP_BY_ORDINAL64(names[index].u1.Ordinal)) {
                auto* imported = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
                    base + names[index].u1.AddressOfData);
                nameMatches = strcmp(reinterpret_cast<const char*>(imported->Name), "GetProcAddress") == 0;
            } else if (expectedGetProcAddress) {
                nameMatches = current == expectedGetProcAddress;
            }

            if (!nameMatches)
                continue;

            sawTarget = true;
            if (current == reinterpret_cast<void*>(&HookInterposerGetProcAddress))
                return true;

            g_realGetProcAddress = reinterpret_cast<PFunGetProcAddress*>(current);
            if (!PatchImportSlot(&thunk[index], reinterpret_cast<void*>(&HookInterposerGetProcAddress),
                    L"GetProcAddress (SL1 plugin gateway)")) {
                return false;
            }

            SetBackend(ReflexProbeProtocol::ReflexBackendLegacyPluginConstants);
            InterlockedExchange(&g_legacyPluginGatewayArmed, 1);
            if (g_shared)
                InterlockedExchange(&g_shared->hookState, ReflexProbeProtocol::HookStateInterceptArmed);
            return true;
        }
    }

    return true;
}

bool PatchStreamlineImportsInModule(HMODULE module, bool& sawTarget,
                                    const StreamlineScanContext& context)
{
    sawTarget = false;
    if (!module)
        return false;

    bool sawLegacyGateway = false;
    if (!PatchLegacyPluginGatewayResolver(module, sawLegacyGateway, context))
        return false;
    if (sawLegacyGateway) {
        sawTarget = true;
        return true;
    }

    auto* base = reinterpret_cast<unsigned char*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return true;

    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        return true;

    const IMAGE_DATA_DIRECTORY& imports =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!imports.VirtualAddress || !imports.Size)
        return true;

    if (!context.interposer)
        return true;

    void* modernResolver = context.modernResolver;
    void* legacySetConstants = context.legacySetConstants;
    const bool useLegacyPublicPath = IsReflexProbingEnabled() &&
        context.legacy && legacySetConstants != nullptr;
    const bool traceInputs = IsFgInputTraceEnabled() && !context.legacy &&
        PresentationDxgi::IsApplicationModule(module);

    auto* descriptor = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress);
    for (; descriptor->Name; ++descriptor) {
        if (!descriptor->FirstThunk)
            continue;

        const char* dllName = reinterpret_cast<const char*>(base + descriptor->Name);
        if (_stricmp(dllName, "sl.interposer.dll") != 0)
            continue;

        auto* thunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + descriptor->FirstThunk);
        // Names are diagnostic only: never use a name match to acquire ownership.
        const size_t imageSize = nt->OptionalHeader.SizeOfImage;
        const size_t namesRva = descriptor->OriginalFirstThunk;
        size_t slotIndex = 0;
        for (; thunk->u1.Function; ++thunk, ++slotIndex) {
            void* current = reinterpret_cast<void*>(static_cast<uintptr_t>(thunk->u1.Function));

            if (traceInputs) {
                if (namesRva && namesRva < imageSize &&
                    slotIndex < (imageSize - namesRva) / sizeof(IMAGE_THUNK_DATA64)) {
                    const auto& nameThunk =
                        reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + namesRva)[slotIndex];
                    const auto nameRva = nameThunk.u1.AddressOfData;
                    if (nameRva && !IMAGE_SNAP_BY_ORDINAL64(nameRva) &&
                        nameRva < imageSize && imageSize - static_cast<size_t>(nameRva) > 2) {
                        const char* name = reinterpret_cast<const char*>(
                            base + static_cast<size_t>(nameRva) + 2);
                        const size_t available = imageSize - static_cast<size_t>(nameRva) - 2;
                        // Compare only the small known names, never scan an arbitrary string.
                        for (uint32_t api = 0; api < ReflexProbeProtocol::FgInputApiCount; ++api) {
                            const size_t bytes = strlen(kFgInputExports[api].name) + 1;
                            if (available < bytes || memcmp(name, kFgInputExports[api].name, bytes))
                                continue;
                            NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryNamedImport);
                            if (context.inputExports[api] &&
                                current != reinterpret_cast<void*>(context.inputExports[api]) &&
                                !(InterlockedCompareExchange(&g_shared->fgHookBits, 0, 0) &
                                  (ReflexProbeProtocol::kFgInputFirstHookBit << api)))
                                NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryImportMismatch);
                            break;
                        }
                    }
                }
                for (uint32_t api = 0; api < ReflexProbeProtocol::FgInputApiCount; ++api) {
                    const FARPROC target = context.inputExports[api];
                    if (!target || current != reinterpret_cast<void*>(target))
                        continue;
                    const FARPROC hook = ResolveFgInputExport(api, target);
                    if (hook != target) {
                        if (!PatchImportSlot(thunk, reinterpret_cast<void*>(hook),
                                kFgInputExports[api].wideName))
                            return false;
                        InterlockedOr(&g_shared->fgHookBits,
                            ReflexProbeProtocol::kFgInputFirstHookBit << api);
                        NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryImportArmed);
                    } else {
                        NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryBindingRejected);
                    }
                    break;
                }
            }

            if ((IsReflexProbingEnabled() || IsFgProbingEnabled()) && modernResolver &&
                (current == modernResolver || current == reinterpret_cast<void*>(&HookGetFeatureFunction))) {
                sawTarget = true;
                if (current == reinterpret_cast<void*>(&HookGetFeatureFunction))
                    continue;

                if (!g_realGetFeatureFunction)
                    g_realGetFeatureFunction = reinterpret_cast<PFun_slGetFeatureFunction*>(modernResolver);

                SetModernInterceptionMethod(module, L"direct IAT");
                if (!PatchImportSlot(thunk, reinterpret_cast<void*>(&HookGetFeatureFunction),
                        L"slGetFeatureFunction")) {
                    return false;
                }

                if (IsReflexProbingEnabled())
                    SetBackend(ReflexProbeProtocol::ReflexBackendModernSetOptions);
                if (IsReflexProbingEnabled() &&
                    InterlockedCompareExchange(&g_shared->hookState, 0, 0) ==
                        ReflexProbeProtocol::HookStateWaitingForDll) {
                    InterlockedExchange(&g_shared->hookState, ReflexProbeProtocol::HookStateReflexFound);
                }
                continue;
            }

            if (useLegacyPublicPath &&
                (current == legacySetConstants || current == reinterpret_cast<void*>(&HookLegacySetFeatureConstants))) {
                sawTarget = true;
                if (current == reinterpret_cast<void*>(&HookLegacySetFeatureConstants))
                    continue;

                if (!g_realLegacySetFeatureConstants) {
                    g_realLegacySetFeatureConstants =
                        reinterpret_cast<PFunLegacySetFeatureConstants*>(legacySetConstants);
                }

                if (!PatchImportSlot(thunk, reinterpret_cast<void*>(&HookLegacySetFeatureConstants),
                        L"slSetFeatureConstants")) {
                    return false;
                }

                SetBackend(ReflexProbeProtocol::ReflexBackendLegacyFeatureConstants);
                PublishReflexFunction(legacySetConstants,
                    L"SL1 slSetFeatureConstants IAT");
            }
        }
    }

    return true;
}

bool PatchLoadedStreamlineImports(bool& foundAny)
{
    foundAny = false;

    HANDLE snapshot = CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE)
        return false;

    // A scan is short; recompute on each pass so late-loaded/unloaded
    // Streamline instances cannot leave us with stale module pointers.
    StreamlineScanContext context{};
    context.interposer = GetModuleHandleW(L"sl.interposer.dll");
    if (context.interposer && (IsReflexProbingEnabled() || IsFgProbingEnabled())) {
        context.modernResolver = reinterpret_cast<void*>(
            GetProcAddress(context.interposer, "slGetFeatureFunction"));
        context.legacySetConstants = reinterpret_cast<void*>(
            GetProcAddress(context.interposer, "slSetFeatureConstants"));
        if (IsReflexProbingEnabled() || IsFgInputTraceEnabled())
            context.legacy = IsLegacyStreamlineInterposer(context.interposer);
        if (IsFgInputTraceEnabled() && !context.legacy && context.modernResolver) {
            // An intercepted GetProcAddress can return a third-party thunk.
            // Accept only pointers owned by the actual SL interposer. Never
            // substitute a different address for an existing overlay hook.
            for (uint32_t api = 0; api < ReflexProbeProtocol::FgInputApiCount; ++api) {
                const FARPROC candidate = GetProcAddress(context.interposer, kFgInputExports[api].name);
                HMODULE owner = nullptr;
                if (candidate && GetModuleHandleExW(
                        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                        reinterpret_cast<LPCWSTR>(candidate), &owner) && owner == context.interposer) {
                    context.inputExports[api] = candidate;
                }
                NoteFgInputDiscovery(api, context.inputExports[api]
                    ? ReflexProbeProtocol::FgDiscoveryExportVerified
                    : (candidate ? ReflexProbeProtocol::FgDiscoveryExportForeign
                                 : ReflexProbeProtocol::FgDiscoveryExportMissing));
                g_fgInputVerifiedExports[api].store(context.inputExports[api], std::memory_order_release);
            }
            g_fgInputModernInterposer.store(context.interposer, std::memory_order_release);
        } else if (IsFgInputTraceEnabled()) {
            g_fgInputModernInterposer.store(nullptr, std::memory_order_release);
        }
    } else if (IsFgInputTraceEnabled()) {
        g_fgInputModernInterposer.store(nullptr, std::memory_order_release);
    }

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);

    bool success = true;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            HMODULE heldModule = nullptr;
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                    reinterpret_cast<LPCWSTR>(entry.modBaseAddr), &heldModule)) {
                continue;
            }

            // Restore the proven pre-DXGI Streamline/FG ordering.
            // FG needs dynamic resolvers early (Satisfactory's game DLL);
            // Reflex-only must reach the SL1 plugin gateway first (Requiem).
            // The Presentation checkbox must not change either ordering.
            const bool probeFg = IsFgProbingEnabled();
            bool patched = !probeFg ||
                PatchGetProcAddressResolverInModule(heldModule);
            bool sawTarget = false;
            if (patched)
                patched = PatchStreamlineImportsInModule(heldModule, sawTarget, context);
            if (patched && !probeFg && !sawTarget)
                patched = PatchGetProcAddressResolverInModule(heldModule);
            FreeLibrary(heldModule);

            if (!patched || (g_shared && InterlockedCompareExchange(&g_shared->hookState, 0, 0) ==
                    ReflexProbeProtocol::HookStateError)) {
                success = false;
                break;
            }

            if (sawTarget) {
                foundAny = true;
                // With FG enabled, keep discovering resolver imports in other
                // modules; the FG and Reflex call sites may be in different DLLs.
                if (!IsFgProbingEnabled())
                    break;
            }
        } while (Module32NextW(snapshot, &entry));
    }

    CloseHandle(snapshot);
    return success;
}


// DXGI discovery is a separate pass *after* the selected Reflex/FG discovery
// pass. Do not interleave DXGI imports or its generic GetProcAddress wrappers
// ahead of the legacy Streamline gateway: Requiem can cache that pointer during
// early initialization. This pass is wholly absent when Presentation is off.
bool PatchLoadedPresentationImports()
{
    if (!IsPresentationProbingEnabled())
        return true;

    HANDLE snapshot = CreateToolhelp32Snapshot(
        TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE)
        return false;

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool success = true;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            HMODULE heldModule = nullptr;
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                    reinterpret_cast<LPCWSTR>(entry.modBaseAddr), &heldModule))
                continue;

            if (PresentationDxgi::IsApplicationModule(heldModule)) {
                // The app/engine may dynamically resolve DXGI factories.
                // Streamline plugins and overlays are excluded by the module
                // owner filters, even if installed beside the game's EXE.
                success = PatchGetProcAddressResolverInModule(heldModule) &&
                    PresentationDxgi::PatchImports(heldModule);
            }
            FreeLibrary(heldModule);
            if (!success)
                break;
        } while (Module32NextW(snapshot, &entry));
    }

    CloseHandle(snapshot);
    return success;
}

DWORD WINAPI WorkerThread(void*)
{
    if (!ConnectSharedState())
        return 1;

    if (!IsReflexProbingEnabled() && !IsFgProbingEnabled() &&
        !IsPresentationProbingEnabled())
        return 0;

    // Discovery-only cache: avoid querying the system directory for every
    // module on every pass, including long-running Presentation sessions.
    const UINT dirChars = GetWindowsDirectoryW(
        g_windowsDirectory, static_cast<UINT>(_countof(g_windowsDirectory)));
    g_windowsDirectoryLength =
        dirChars > 0 && dirChars < _countof(g_windowsDirectory)
            ? static_cast<size_t>(dirChars) : 0;

    if (IsPresentationProbingEnabled() && !PresentationDxgi::Initialize(g_shared)) {
        SetSharedError(L"Could not initialize presentation thread-local cache.");
        return 1;
    }

    InterlockedExchange(&g_shared->hookState, ReflexProbeProtocol::HookStateWaitingForDll);

    // Prefer already-loaded/static Streamline boundaries. Also arm GetProcAddress IATs
    // across loaded non-system game/engine/plugin modules so dynamically resolved
    // slGetFeatureFunction calls are visible even when they originate outside the EXE.
    // Presentation may require discovery for the lifetime of a target, but
    // finishing Streamline Reflex discovery is independent of that lifetime.
    // The selected Reflex interception boundary is sticky for this process.
    bool streamlineReflexSelected = false;
    for (uint32_t attempt = 0;; ++attempt) {
        bool foundStreamlineImport = false;
        // No Streamline module inspection in Presentation-only mode, and no
        // repeated Reflex scan after its selected backend is established.
        // An enabled FG probe independently continues until its requested
        // SetOptions / optional GetState interception is available.
        const LONG requiredFgHooks = 1 | (g_shared->wrapFgGetState ? 2 : 0);
        const bool fgPending = IsFgProbingEnabled() &&
            (InterlockedCompareExchange(&g_shared->fgHookBits, 0, 0) &
                requiredFgHooks) != requiredFgHooks;
        const bool reflexPending = IsReflexProbingEnabled() &&
            !streamlineReflexSelected &&
            InterlockedCompareExchange(&g_nativeNvapiCaptured, 0, 0) == 0 &&
            InterlockedCompareExchange(&g_modernReflexCaptured, 0, 0) == 0;
        // Bounded extra startup discovery; an unused export is not a reason
        // to keep scanning indefinitely. Existing resolver hooks remain active.
        const bool inputDiscoveryPending = IsFgInputTraceEnabled() && attempt < 300;
        if ((fgPending || reflexPending || inputDiscoveryPending) &&
            !PatchLoadedStreamlineImports(foundStreamlineImport))
            return 1;
        // Always perform Presentation discovery *after* Reflex/FG discovery.
        if (IsPresentationProbingEnabled() && !PatchLoadedPresentationImports())
            return 1;

        if (IsReflexProbingEnabled() &&
            (HasStreamlineReflexBoundary() || (!IsFgProbingEnabled() && foundStreamlineImport)))
            streamlineReflexSelected = true;

        if (streamlineReflexSelected && !IsFgProbingEnabled() &&
            !IsPresentationProbingEnabled()) {
            if (InterlockedCompareExchange(&g_legacyPluginGatewayArmed, 0, 0) != 0) {
                OutputDebugStringW(
                    L"ReflexProbe64: armed Streamline 1.x sl.reflex plugin-gateway interception; worker exiting.\n");
            } else if (g_realLegacySetFeatureConstants) {
                OutputDebugStringW(
                    L"ReflexProbe64: intercepted legacy slSetFeatureConstants Reflex path; worker exiting.\n");
            } else {
                OutputDebugStringW(
                    L"ReflexProbe64: intercepted modern slGetFeatureFunction resolver; worker exiting.\n");
            }
            return 0;
        }

        bool armedNvapiResolver = false;
        // In a Reflex+Presentation session, continue finding DXGI modules,
        // not additional Reflex backends after Streamline was selected.
        // The prior Reflex-only branch exited here; maintain that ownership
        // when DXGI forces this worker to keep scanning.
        if (IsReflexProbingEnabled() && !streamlineReflexSelected &&
            InterlockedCompareExchange(&g_nativeNvapiCaptured, 0, 0) == 0 &&
            !HasStreamlineReflexBoundary() &&
            !PatchApplicationNvapiResolver(armedNvapiResolver))
            return 1;

        if (!IsFgProbingEnabled() && !IsPresentationProbingEnabled() &&
            InterlockedCompareExchange(&g_nativeNvapiCaptured, 0, 0) != 0) {
            OutputDebugStringW(
                L"ReflexProbe64: captured native NVAPI D3D NvAPI_D3D_SetSleepMode; worker exiting.\n");
            return 0;
        }

        // Arming a GetProcAddress IAT is only a pending discovery path. Do not stop
        // scanning merely because one or more loaded modules have been patched.
        // Streamline 1.x titles such as A Plague Tale: Requiem can load sl.interposer.dll later,
        // and their Reflex path lives behind the interposer's own
        // slGetPluginFunction("slSetConstants") gateway.
        if (!IsFgProbingEnabled() && !IsPresentationProbingEnabled() &&
            InterlockedCompareExchange(&g_modernReflexCaptured, 0, 0) != 0) {
            OutputDebugStringW(
                L"ReflexProbe64: dynamic modern Reflex resolver captured slReflexSetOptions; worker exiting.\n");
            return 0;
        }

        // Reuse the acquisition-time GetState requirement computed above.
        if (IsFgProbingEnabled() && !IsPresentationProbingEnabled() && !inputDiscoveryPending &&
            (InterlockedCompareExchange(&g_shared->fgHookBits, 0, 0) & requiredFgHooks) ==
                requiredFgHooks &&
            (!IsReflexProbingEnabled() ||
             InterlockedCompareExchange(&g_modernReflexCaptured, 0, 0) ||
             InterlockedCompareExchange(&g_nativeNvapiCaptured, 0, 0) ||
             InterlockedCompareExchange(&g_legacyPluginGatewayArmed, 0, 0) ||
             g_realLegacySetFeatureConstants)) {
            OutputDebugStringW(L"ReflexProbe64: selected feature function paths resolved.\n");
            return 0;
        }

        // Keep discovery alive for later-loaded FG modules without polling
        // a fully running game's module list at 10 Hz indefinitely.
        Sleep(attempt < 100 ? 10 :
            ((IsFgProbingEnabled() || IsPresentationProbingEnabled())
                ? (attempt < 300 ? 250 : 1000) : 100));
    }
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);

        HANDLE thread = CreateThread(nullptr, 0, WorkerThread, nullptr, 0, nullptr);
        if (thread)
            CloseHandle(thread);
    }

    return TRUE;
}

#undef RP_WIDEN
#undef RP_WIDEN_INNER