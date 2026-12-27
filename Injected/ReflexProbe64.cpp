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
#include "OriginalFunction.h"
#include "ReflexReplay.h"

#include <sl.h>
#include <sl_reflex.h>
#include <sl_dlss_g.h>
#include <sl_dlss.h>

#include "../Common/Protocol.h"
#include "PresentationDxgi.h"
#include "FgInputHooks.h"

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

using ReflexProbeReplay::NvapiSleepModePrefix;
using ReflexProbeReplay::NvapiSleepModeV1;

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
ReflexProbeReplay::SavedRequest g_savedReflexRequest;

// Preserve the existing verified FG Off history and its locking. The
// replay thread receives a Controller-side snapshot, never touches this lock.
using ReflexProbeProtocol::FgEventData;
using ReflexProbeProtocol::FgEventSetOptions;
using ReflexProbeProtocol::FgEventForceApply;
using ReflexProbeProtocol::FgVerifiedValue;
using ReflexProbeProtocol::FgVerifiedHistory;
using ReflexProbeProtocol::FgPolicyValues;
using ReflexProbeProtocol::FgActiveMode;
using ReflexProbeProtocol::FgSameValues;
using ReflexProbeProtocol::ApplyFgPolicy;
using ReflexProbeProtocol::FgMultiplierCompatibility;
using ReflexProbeProtocol::ClassifyFgMultiplierVersion;
using ReflexProbeProtocol::FgRequestsExtendedMultiplier;
using ReflexProbeProtocol::FgReplayCommand;
using ReflexProbeProtocol::FgOverrideOff;
using ReflexProbeProtocol::FgOffAlways;
using ReflexProbeProtocol::kFgModeOff;
using ReflexProbeProtocol::kFgModeOn;
using ReflexProbeProtocol::kFgModeAuto;
using ReflexProbeProtocol::kFgModeDynamic;
static_assert(static_cast<uint32_t>(sl::DLSSGMode::eOff) == kFgModeOff);
static_assert(static_cast<uint32_t>(sl::DLSSGMode::eOn) == kFgModeOn);
static_assert(static_cast<uint32_t>(sl::DLSSGMode::eAuto) == kFgModeAuto);
SRWLOCK g_verifiedFgLock = SRWLOCK_INIT;
FgVerifiedHistory g_verifiedFgRequests{};

FgVerifiedValue GetVerifiedFgRequest(uint32_t viewport)
{
    AcquireSRWLockShared(&g_verifiedFgLock);
    const FgVerifiedValue history = g_verifiedFgRequests.Find(viewport);
    ReleaseSRWLockShared(&g_verifiedFgLock);
    return history;
}

void RememberVerifiedFgRequest(uint32_t viewport, const FgEventData& data,
    sl::Result result, bool allowOffBootstrap)
{
    if (result != sl::Result::eOk || !FgActiveMode(data.forwardedMode))
        return;
    const bool nativeActive = FgActiveMode(data.mode);
    const bool firstForcedOn = allowOffBootstrap && data.mode == kFgModeOff &&
        data.forwardedMode == kFgModeOn;
    if (!nativeActive && !firstForcedOn)
        return;

    AcquireSRWLockExclusive(&g_verifiedFgLock);
    g_verifiedFgRequests.Remember(viewport, data.mode, data.generatedFrames);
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

void MarkWrapped(ReflexProbeProtocol::WrappedFunction id)
{
    if (g_shared)
        InterlockedOr(&g_shared->wrappedFunctionBits, ReflexProbeProtocol::WrappedFunctionBit(id));
}

bool IsFgInputTraceEnabled()
{
    return IsFgProbingEnabled() && g_shared->traceFgInputs != 0;
}

// Tracing intercepts every input API; an optional registered observer
// (see FgInputHooks.h) adds only the APIs it requested for this session.
bool IsFgInputInterceptionEnabled()
{
    return IsFgInputTraceEnabled() ||
        (IsFgProbingEnabled() && (FgInputHooks::ObserverApiMask() != 0 ||
            FgInputHooks::InputStatusEnabled()));
}

bool IsFgInputApiSelected(uint32_t api)
{
    using namespace ReflexProbeProtocol;
    if (api >= FgInputApiCount || !IsFgInputInterceptionEnabled()) return false;
    return IsFgInputTraceEnabled() || FgInputHooks::InputStatusEnabled() ||
        (FgInputHooks::ObserverApiMask() & (1u << api)) != 0;
}

std::atomic<PFun_slGetFeatureFunction*> g_realGetFeatureFunction{nullptr};
std::atomic<PFun_slReflexSetOptions*> g_realReflexSetOptions{nullptr};
std::atomic<PFun_slReflexSleep*> g_realReflexSleep{nullptr};
std::atomic<PFun_slDLSSGSetOptions*> g_realFgSetOptions{nullptr};
std::atomic<PFun_slDLSSSetOptions*> g_realSrSetOptions{nullptr};
std::atomic<PFun_slDLSSGGetState*> g_realFgGetState{nullptr};
std::atomic<PFunLegacySetFeatureConstants*> g_realLegacySetFeatureConstants{nullptr};
std::atomic<PFunLegacyPluginGetFunction*> g_realLegacyPluginGetFunction{nullptr};
std::atomic<PFunLegacyPluginSetConstants*> g_realLegacyPluginSetConstants{nullptr};
std::atomic<PFunGetProcAddress*> g_realGetProcAddress{nullptr};
std::atomic<PFunNvapiQueryInterface*> g_realNvapiQueryInterface{nullptr};
std::atomic<PFunNvapiD3DSetSleepMode*> g_realNvapiD3DSetSleepMode{nullptr};
std::atomic<PFunNvapiD3DSleep*> g_realNvapiD3DSleep{nullptr};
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

    FgInputHooks::Initialize(g_shared, &SetSharedError);
    wcsncpy_s(g_shared->injectedBuild, _countof(g_shared->injectedBuild),
        kInjectedBuildStamp, _TRUNCATE);
    MemoryBarrier();
    return true;
}

void GetFileVersionString(const wchar_t* path, wchar_t* out, size_t outCount,
    VS_FIXEDFILEINFO* fileVersion = nullptr)
{
    if (fileVersion) *fileVersion = {};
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
            if (fileVersion) *fileVersion = *fixed;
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

// Use only the known Streamline 2.x header generations. An unknown or
// future ABI cannot establish positive evidence for either ambiguous tag.
constexpr uint32_t UiAlphaTagForVersion(unsigned major, unsigned minor, unsigned patch)
{
    if (major != 2) return 0;
    if (minor == 11 && patch == 1) return 68;
    if (minor >= 12 && minor <= 14) return 69;
    return 0;
}
static_assert(UiAlphaTagForVersion(2, 10, 3) == 0);
static_assert(UiAlphaTagForVersion(2, 11, 1) == 68);
static_assert(UiAlphaTagForVersion(2, 12, 0) == 69);
static_assert(UiAlphaTagForVersion(2, 14, 1) == 69);
static_assert(UiAlphaTagForVersion(0, 0, 0) == 0);
static_assert(UiAlphaTagForVersion(3, 0, 0) == 0);

bool IsLegacyStreamlineInterposer(HMODULE interposer, uint32_t* diagnosticUiAlphaTag = nullptr,
    FgMultiplierCompatibility* multiplierCompatibility = nullptr)
{
    if (diagnosticUiAlphaTag) *diagnosticUiAlphaTag = 0;
    if (multiplierCompatibility) *multiplierCompatibility = FgMultiplierCompatibility::Unverified;
    if (!interposer)
        return false;

    wchar_t path[ReflexProbeProtocol::kPathChars]{};
    wchar_t version[ReflexProbeProtocol::kVersionChars]{};
    if (GetModulePath(interposer, path, _countof(path))) {
        VS_FIXEDFILEINFO fixed{};
        GetFileVersionString(path, version, _countof(version),
            diagnosticUiAlphaTag || multiplierCompatibility ? &fixed : nullptr);
        if (multiplierCompatibility && fixed.dwSignature == VS_FFI_SIGNATURE)
            *multiplierCompatibility = ClassifyFgMultiplierVersion(
                HIWORD(fixed.dwFileVersionMS), LOWORD(fixed.dwFileVersionMS),
                HIWORD(fixed.dwFileVersionLS));
        if (diagnosticUiAlphaTag && fixed.dwSignature == VS_FFI_SIGNATURE)
            *diagnosticUiAlphaTag = UiAlphaTagForVersion(
                HIWORD(fixed.dwFileVersionMS), LOWORD(fixed.dwFileVersionMS),
                HIWORD(fixed.dwFileVersionLS));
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

// Keep Reflex On (modern slReflexSetOptions only). Remembers the game's last
// successfully forwarded active request; a later Off request forwards that
// mode instead. Never activates Reflex the game has not activated itself.
// A rejected call clears the memory.
std::atomic<LONG> g_lastReflexActivation{0};

LONG ApplyKeepReflexOn(LONG requestedMode)
{
    if (requestedMode != 0 || !g_shared ||
        (static_cast<uint32_t>(ReadAcquire(&g_shared->fgPolicyBits)) &
         ReflexProbeProtocol::FgKeepReflexOn) == 0)
        return requestedMode;
    const LONG remembered = g_lastReflexActivation.load(std::memory_order_acquire);
    return remembered ? remembered : requestedMode;
}

void RememberReflexActivation(LONG requestedMode, sl::Result result)
{
    if (result != sl::Result::eOk)
        g_lastReflexActivation.store(0, std::memory_order_release);
    else if (requestedMode == 1 || requestedMode == 2)
        g_lastReflexActivation.store(requestedMode, std::memory_order_release);
}

void PublishSettingsEvent(ReflexProbeProtocol::ReflexBackend backend,
                          LONG requestedMode, LONG effectiveMode,
                          uint32_t requestedUs, uint32_t effectiveUs, LONG result,
                          LONG kind = ReflexProbeProtocol::ReflexEventSettings,
                          LONG callSequence = 0, bool replayable = false,
                          const ReflexProbeProtocol::NvapiReplayDiagnostic* replayDiagnostic = nullptr)
{
    if (!g_shared)
        return;

    if (!callSequence) {
        callSequence = InterlockedIncrement(
            kind == ReflexProbeProtocol::ReflexEventForceApply
                ? &g_shared->forceApplyReflexSerial : &g_shared->settingsCallSerial);
        // Accepted legacy setters are not replayable. If a second backend
        // was already wrapped, do not leave its older candidate available.
        if (kind == ReflexProbeProtocol::ReflexEventSettings && result == 0)
            g_savedReflexRequest.Invalidate(static_cast<uint32_t>(callSequence));
    }
    const LONG serial = InterlockedIncrement(&g_shared->eventSerial);
    const uint32_t index = static_cast<uint32_t>(serial - 1) % ReflexProbeProtocol::kEventCapacity;
    ReflexProbeProtocol::ReflexEvent& event = g_shared->events[index];

    InterlockedExchange(&event.sequence, 0);

    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    event.qpc = qpc.QuadPart;
    event.kind = kind;
    event.callSequence = callSequence;
    event.backend = backend;
    event.requestedMode = requestedMode;
    event.effectiveMode = effectiveMode;
    event.requestedUs = requestedUs;
    event.effectiveUs = effectiveUs;
    event.result = result;
    event.reflexReplayable = replayable ? 1u : 0u;
    if (replayDiagnostic)
        event.nvapiReplay = *replayDiagnostic;

    InterlockedExchange(&event.sequence, serial);
}

void PublishSleepEvent(ReflexProbeProtocol::ReflexBackend backend, LONG result, bool suppressed)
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
    event.effectiveMode = suppressed ? 1 : 0; // Sleep event: bypassed, not a native result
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
        : kind == ReflexProbeProtocol::FgEventForceApply
            ? InterlockedIncrement(&g_shared->forceApplyFgSerial)
            : kind == ReflexProbeProtocol::SrEventSetOptions
                ? InterlockedIncrement(&g_shared->srSetCallSerial)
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
    event.fgTraceThreadId = IsFgInputTraceEnabled() ? GetCurrentThreadId() : 0;

    InterlockedExchange(&event.sequence, serial);
}

// Only the discovery worker classifies Streamline versions. Never query
// file version information from the application GetProcAddress hook:
// version APIs can reenter it through overlays and exhaust the stack.
// Unknown/unclassified modules pass through unchanged.
std::atomic<HMODULE> g_fgInputModernInterposer{nullptr};
std::atomic<FARPROC> g_fgInputVerifiedExports[ReflexProbeProtocol::FgInputApiCount]{};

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
    if (!IsFgInputApiSelected(api))
        return;
    if (!(InterlockedOr(&g_fgInputDiscoverySeen[api], bit) & bit))
        InterlockedOr(&g_shared->fgInputDiscoveryPending[api], bit);
}

int FindFgInputExport(const char* name)
{
    if (IsFgInputInterceptionEnabled()) {
        for (uint32_t i = 0; i < ReflexProbeProtocol::FgInputApiCount; ++i)
            if (IsFgInputApiSelected(i) && strcmp(name, kFgInputExports[i].name) == 0)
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

bool VerifyEarlyFgInput(HMODULE module, const char* name, FARPROC result)
{
    // Only the explicitly selected input probe may use this path. The
    // caller has already identified sl.interposer.dll by module filename.
    // Check direct modern-family exports without reentrant version APIs.
    if (!IsFgInputInterceptionEnabled())
        return false;
    // Require the modern feature resolver and frame-tag API as additional
    // ABI-family checks, not as a substitute for exact pointer verification.
    return FindDirectImageExport(module, "slGetFeatureFunction") &&
        FindDirectImageExport(module, "slSetTagForFrame") &&
        FindDirectImageExport(module, name) == result;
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

// The ordinary hook has already captured the original request. Only replay
// eligibility and the two missing versioned values are new per-call metadata.
void CaptureFgReplayFields(const sl::DLSSGOptions& options, FgEventData& data)
{
    if (!(options.structType == sl::DLSSGOptions::s_structType) ||
        options.structVersion < 1 || options.structVersion > 5 || options.next ||
        data.mode > kFgModeDynamic)
        return;
    data.replayable = 1;
    data.errorCallbackAddress = reinterpret_cast<uintptr_t>(options.onErrorCallback);
    if (options.structVersion >= 2)
        data.reserved15 = static_cast<uint32_t>(options.bReserved15);
}

sl::Result ForwardFgOptions(PFun_slDLSSGSetOptions* real,
    const sl::ViewportHandle& viewport, const sl::DLSSGOptions& options,
    FgEventData& data, uint32_t policy, FgVerifiedValue history, LONG kind)
{
    const FgPolicyValues requested{data.mode, data.generatedFrames, data.flags};
    const uint32_t version = data.optionsVersion;
    const auto compatibility = g_shared && FgRequestsExtendedMultiplier(policy)
        ? static_cast<FgMultiplierCompatibility>(ReadAcquire(&g_shared->fgMultiplierCompatibility))
        : FgMultiplierCompatibility::Extended;
    const FgPolicyValues value = ApplyFgPolicy(version, requested, policy, history, compatibility);
    data.forwardedMode = value.mode;
    data.forwardedFlags = value.flags;
    data.forwardedGeneratedFrames = value.frames;
    const bool allowOffBootstrap = version >= 1 && version <= 5 &&
        (policy & FgOverrideOff) && (policy & FgOffAlways) &&
        data.mode == kFgModeOff && value.mode == kFgModeOn;

    const auto finish = [&](sl::Result result) {
        if (kind == FgEventSetOptions) {
            RememberVerifiedFgRequest(data.viewport, data, result, allowOffBootstrap);
            PublishFgEvent(kind, data, static_cast<LONG>(result));
            FgInputHooks::NotifySetOptions(data, result);
        } else {
            // Not a native submission: do not refresh Off history or invoke
            // Synthetic FG notifications on this arbitrary thread.
            PublishFgEvent(kind, data, static_cast<LONG>(result));
        }
        return result;
    };
    if (FgSameValues(value, requested))
        return finish(real(viewport, options));

    // Version-aware local copy. Do not read members appended after the
    // caller's version; unknown future versions always pass through above.
    sl::DLSSGOptions forwarded{};
    forwarded.next = options.next;
    forwarded.structType = options.structType;
    forwarded.structVersion = options.structVersion;
    forwarded.mode = static_cast<sl::DLSSGMode>(value.mode);
    forwarded.numFramesToGenerate = value.frames;
    forwarded.flags = static_cast<sl::DLSSGFlags>(value.flags);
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

    return finish(real(viewport, forwarded));
}

sl::Result HookFgSetOptions(const sl::ViewportHandle& viewport, const sl::DLSSGOptions& options)
{
    PFun_slDLSSGSetOptions* real = g_realFgSetOptions.load(std::memory_order_acquire);
    if (!real)
        return sl::Result::eErrorNotInitialized;

    FgEventData data{};
    data.viewport = static_cast<uint32_t>(viewport);
    CaptureFgOptions(options, data);
    CaptureFgReplayFields(options, data);

    const uint32_t policy = g_shared ? static_cast<uint32_t>(ReadAcquire(&g_shared->fgPolicyBits)) : 0;
    FgVerifiedValue history{};
    if (data.optionsVersion >= 1 && data.optionsVersion <= 5 &&
        (policy & FgOverrideOff) && data.mode == kFgModeOff)
        history = GetVerifiedFgRequest(data.viewport);
    return ForwardFgOptions(real, viewport, options, data, policy, history, FgEventSetOptions);
}

// Reconstruct the exact supported version's original options. No borrowed
// options/extension allocation is retained; only the original callback address.
sl::DLSSGOptions ReconstructFgOptions(const FgEventData& data)
{
    sl::DLSSGOptions options{};
    options.structVersion = data.optionsVersion;
    options.mode = static_cast<sl::DLSSGMode>(data.mode);
    options.numFramesToGenerate = data.generatedFrames;
    options.flags = static_cast<sl::DLSSGFlags>(data.flags);
    options.dynamicResWidth = data.dynamicWidth;
    options.dynamicResHeight = data.dynamicHeight;
    options.numBackBuffers = data.numBackBuffers;
    options.mvecDepthWidth = data.motionDepthWidth;
    options.mvecDepthHeight = data.motionDepthHeight;
    options.colorWidth = data.colorWidth;
    options.colorHeight = data.colorHeight;
    options.colorBufferFormat = data.colorBufferFormat;
    options.mvecBufferFormat = data.motionBufferFormat;
    options.depthBufferFormat = data.depthBufferFormat;
    options.hudLessBufferFormat = data.hudlessBufferFormat;
    options.uiBufferFormat = data.uiBufferFormat;
    options.onErrorCallback = reinterpret_cast<decltype(options.onErrorCallback)>(
        static_cast<uintptr_t>(data.errorCallbackAddress));
    if (data.optionsVersion >= 2)
        options.bReserved15 = static_cast<decltype(options.bReserved15)>(data.reserved15);
    if (data.optionsVersion >= 3)
        options.queueParallelismMode =
            static_cast<decltype(options.queueParallelismMode)>(data.parallelism);
    if (data.optionsVersion >= 4)
        options.enableUserInterfaceRecomposition =
            static_cast<decltype(options.enableUserInterfaceRecomposition)>(data.uiRecomposition);
    if (data.optionsVersion >= 5)
        memcpy(&options.dynamicTargetFrameRate, &data.targetFrameRateBits,
            sizeof(options.dynamicTargetFrameRate));
    return options;
}

// One manual invocation. The existing game-call counter changes on completion
// of a game setter; checking it is a stale-request check, NOT serialization.
// In-flight game calls and Streamline shutdown remain intentionally unguarded.
DWORD WINAPI ForceApplyFgThread(LPVOID argument)
{
    using namespace ReflexProbeProtocol;
    const LONG expected = static_cast<LONG>(reinterpret_cast<uintptr_t>(argument));
    if (!g_shared || !expected || !IsFgProbingEnabled())
        return ForceApplyNoRequest;
    if (ReadAcquire(&g_shared->fgReplayGameSerial) != expected ||
        ReadAcquire(&g_shared->fgSetCallSerial) != expected)
        return ForceApplyRequestChanged;
    FgReplayCommand command = g_shared->fgReplayCommand;
    FgEventData& data = command.request;
    if (!data.replayable || data.optionsVersion < 1 || data.optionsVersion > 5 ||
        data.mode > kFgModeDynamic)
        return ForceApplyNoRequest;

    PFun_slDLSSGSetOptions* real = g_realFgSetOptions.load(std::memory_order_acquire);
    HMODULE module = nullptr;
    if (!real || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(real), &module))
        return ForceApplyModuleUnloaded;

    DWORD result = ForceApplySubmitted;
    const sl::DLSSGOptions options = ReconstructFgOptions(data);
    const sl::ViewportHandle viewport{data.viewport};
    if (ReadAcquire(&g_shared->fgSetCallSerial) != expected)
        result = ForceApplyRequestChanged;
    else if (static_cast<uint32_t>(ReadAcquire(&g_shared->fgPolicyBits)) != command.policy)
        result = ForceApplyPolicyChanged;
    else
        ForwardFgOptions(real, viewport, options, data, command.policy,
            command.history, FgEventForceApply);
    FreeLibrary(module);
    return result;
}

sl::Result HookFgGetState(const sl::ViewportHandle& viewport, sl::DLSSGState& state,
                          const sl::DLSSGOptions* options)
{
    PFun_slDLSSGGetState* real = g_realFgGetState.load(std::memory_order_acquire);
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
    PublishFgEvent(ReflexProbeProtocol::FgEventGetState, data, static_cast<LONG>(result));
    FgInputHooks::NotifyGetState(data.viewport, result);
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

// Fill diagnostic metadata only on an unrecognized replay candidate.
// Inspect the existing copy, never dereference a native device.
ReflexProbeProtocol::NvapiReplayDiagnostic DescribeNvapiReplayFailure(
    void* device, bool hasParams, uint32_t version, const NvapiSleepModeV1* v1 = nullptr)
{
    using namespace ReflexProbeProtocol;
    NvapiReplayDiagnostic detail{};
    detail.version = version;
    if (device) detail.presence |= NvapiReplayHasDevice;
    if (hasParams) detail.presence |= NvapiReplayHasParams;
    if (v1) {
        detail.presence |= NvapiReplayHasV1Layout;
        detail.flags = static_cast<uint32_t>(v1->prefix.lowLatencyMode) |
            (static_cast<uint32_t>(v1->prefix.lowLatencyBoost) << 8) |
            (static_cast<uint32_t>(v1->useMarkersToOptimize) << 16) |
            (static_cast<uint32_t>(v1->useMinQueueTime) << 24);
        for (uint32_t i = 0; i < sizeof(v1->reserved); ++i)
            if (v1->reserved[i]) detail.reservedMask |= 1u << i;
    }
    return detail;
}

// A successful pass-through outside the known prefix has no mode/limit
// to report. Invalidate the previous replay instead of inventing a state.
int32_t ForwardUnknownNvapiSleepMode(PFunNvapiD3DSetSleepMode* real,
                                    void* device, void* params)
{
    const uint32_t version = params ? static_cast<const NvapiSleepModePrefix*>(params)->version : 0u;
    const int32_t result = real(device, params);
    if (result == 0 && g_shared) {
        const LONG serial = InterlockedIncrement(&g_shared->settingsCallSerial);
        g_savedReflexRequest.Invalidate(static_cast<uint32_t>(serial));
        const auto detail = DescribeNvapiReplayFailure(device, params != nullptr, version);
        PublishSettingsEvent(ReflexProbeProtocol::ReflexBackendNativeNvapiD3D,
            0, 0, 0, 0, result, ReflexProbeProtocol::ReflexEventReplayUnavailable, serial, false, &detail);
    }
    return result;
}

int32_t ForwardNvapiSleepMode(PFunNvapiD3DSetSleepMode* real, void* device,
                              const void* params, uint32_t structSize, LONG eventKind)
{
    // The normal hook continues to pass out-of-range structures unchanged.
    // Only the replay path is restricted to the exact supported ABI.
    alignas(8) unsigned char forwardedBytes[kNvapiSleepModeMaxBytes]{};
    memcpy(forwardedBytes, params, structSize);
    auto* forwarded = reinterpret_cast<NvapiSleepModePrefix*>(forwardedBytes);

    const LONG requestedMode = NvapiModeFromSleepParams(*forwarded);
    const uint32_t requestedUs = forwarded->minimumIntervalUs;
    ReflexProbeReplay::NvapiRequest request{};
    ReflexProbeProtocol::NvapiReplayDiagnostic replayDiagnostic{};
    bool replayable = false;
    if (eventKind == ReflexProbeProtocol::ReflexEventSettings && g_shared) {
        if (structSize == sizeof(NvapiSleepModeV1) &&
            forwarded->version == ReflexProbeReplay::kNvapiSleepModeVersion1) {
            // Capture the same copied bytes that will be forwarded, before
            // overrides or the driver can modify them.
            NvapiSleepModeV1 original{};
            memcpy(&original, forwardedBytes, sizeof(original));
            replayable = ReflexProbeReplay::CaptureNvapiRequest(
                original, reinterpret_cast<uintptr_t>(device), request);
            if (!replayable)
                replayDiagnostic = DescribeNvapiReplayFailure(device, true, original.prefix.version, &original);
        } else {
            replayDiagnostic = DescribeNvapiReplayFailure(device, true, forwarded->version);
        }
    }
    const bool forceBoost = g_shared && ReadAcquire(&g_shared->forceBoostWhenOn) != 0;
    const uint32_t effectiveUs = ApplyConfiguredOverride(requestedUs);
    ReflexProbeReplay::ApplyNvapiOverrides(*forwarded, forceBoost, effectiveUs);
    const LONG effectiveMode = NvapiModeFromSleepParams(*forwarded);

    const int32_t result = real(device, forwarded);
    LONG callSequence = 0;
    replayable = replayable && result == 0;
    if (eventKind == ReflexProbeProtocol::ReflexEventSettings && g_shared) {
        callSequence = InterlockedIncrement(&g_shared->settingsCallSerial);
        if (result == 0)
            g_savedReflexRequest.PublishNvapi(static_cast<uint32_t>(callSequence),
                request, replayable);
    }
    PublishSettingsEvent(ReflexProbeProtocol::ReflexBackendNativeNvapiD3D,
        requestedMode, effectiveMode, requestedUs, effectiveUs,
        static_cast<LONG>(result), eventKind, callSequence, replayable,
        eventKind == ReflexProbeProtocol::ReflexEventSettings && result == 0 && !replayable
            ? &replayDiagnostic : nullptr);

    InterlockedExchange(&g_nativeNvapiCaptured, 1);
    return result;
}

int32_t __cdecl HookNvapiD3DSetSleepMode(void* device, void* params)
{
    PFunNvapiD3DSetSleepMode* real = g_realNvapiD3DSetSleepMode.load(std::memory_order_acquire);
    if (!real)
        return -4; // NVAPI_API_NOT_INITIALIZED

    if (!params)
        return ForwardUnknownNvapiSleepMode(real, device, params);

    const auto* requested = static_cast<const NvapiSleepModePrefix*>(params);
    const uint32_t structSize = requested->version & 0xffffu;
    if (structSize < sizeof(NvapiSleepModePrefix) || structSize > kNvapiSleepModeMaxBytes) {
        OutputDebugStringW(
            L"ReflexProbe64: NVAPI SetSleepMode structure size is outside the supported copy range; forwarding unchanged.\n");
        return ForwardUnknownNvapiSleepMode(real, device, params);
    }

    return ForwardNvapiSleepMode(real, device, params, structSize,
        ReflexProbeProtocol::ReflexEventSettings);
}

int32_t __cdecl HookNvapiD3DSleep(void* device)
{
    PFunNvapiD3DSleep* real = g_realNvapiD3DSleep.load(std::memory_order_acquire);
    if (!real)
        return -4; // NVAPI_API_NOT_INITIALIZED

    const LONG policy = g_shared->reflexSleepPolicy;
    const bool suppressed = (policy & ReflexProbeProtocol::SleepSuppress) != 0;
    const int32_t result = suppressed ? 0 : real(device);
    if (policy & ReflexProbeProtocol::SleepCount)
        PublishSleepEvent(ReflexProbeProtocol::ReflexBackendNativeNvapiD3D,
            static_cast<LONG>(result), suppressed);
    return result;
}

void* __cdecl HookNvapiQueryInterface(uint32_t interfaceId)
{
    PFunNvapiQueryInterface* real = g_realNvapiQueryInterface.load(std::memory_order_acquire);
    if (!real)
        return nullptr;

    void* function = real(interfaceId);
    if (!function)
        return function;

    if (interfaceId == kNvapiD3DSetSleepModeId && IsReflexProbingEnabled() &&
        !HasStreamlineReflexBoundary()) {
        if (!BindOriginal(g_realNvapiD3DSetSleepMode, reinterpret_cast<PFunNvapiD3DSetSleepMode*>(function), &HookNvapiD3DSetSleepMode))
            return function;
        SetBackend(ReflexProbeProtocol::ReflexBackendNativeNvapiD3D);
        PublishReflexFunction(function, g_nvapiQueryInterceptionMethod);
        InterlockedExchange(&g_nativeNvapiCaptured, 1);
        MarkWrapped(ReflexProbeProtocol::WrappedNvapiSetSleep);
        return reinterpret_cast<void*>(&HookNvapiD3DSetSleepMode);
    }

    if (interfaceId == kNvapiD3DSleepId && IsReflexProbingEnabled() &&
        g_shared->wrapReflexSleep) {
        if (!BindOriginal(g_realNvapiD3DSleep, reinterpret_cast<PFunNvapiD3DSleep*>(function), &HookNvapiD3DSleep))
            return function;
        MarkWrapped(ReflexProbeProtocol::WrappedNvapiSleep);
        return reinterpret_cast<void*>(&HookNvapiD3DSleep);
    }

    return function;
}

sl::Result HookReflexSleep(const sl::FrameToken& frame)
{
    PFun_slReflexSleep* real = g_realReflexSleep.load(std::memory_order_acquire);
    if (!real)
        return sl::Result::eErrorNotInitialized;

    const LONG policy = g_shared->reflexSleepPolicy;
    const bool suppressed = (policy & ReflexProbeProtocol::SleepSuppress) != 0;
    const sl::Result result = suppressed ? sl::Result::eOk : real(frame);
    if (policy & ReflexProbeProtocol::SleepCount)
        PublishSleepEvent(ReflexProbeProtocol::ReflexBackendModernSetOptions,
            static_cast<LONG>(result), suppressed);
    return result;
}

bool SaveReflexRequest(const sl::ReflexOptions& options, uint32_t serial)
{
    // Leave the existing native forwarding policy alone. Replay only the
    // exact ABI we understand; an accepted unsupported request supersedes
    // the previous candidate, whereas a rejected request does not.
    const bool replayable = options.structType == sl::ReflexOptions::s_structType &&
        options.structVersion == 1 && !options.next &&
        (options.mode == sl::ReflexMode::eOff ||
         options.mode == sl::ReflexMode::eLowLatency ||
         options.mode == sl::ReflexMode::eLowLatencyWithBoost);
    ReflexProbeReplay::Request request{};
    if (replayable) {
        request.frameLimitUs = options.frameLimitUs;
        request.idThread = options.idThread;
        request.virtualKey = options.virtualKey;
        request.mode = static_cast<uint8_t>(options.mode);
        request.useMarkersToOptimize = options.useMarkersToOptimize;
    }
    g_savedReflexRequest.Publish(serial, request, replayable);
    return replayable;
}

sl::Result ForwardReflexOptions(PFun_slReflexSetOptions* real,
                                const sl::ReflexOptions& options, LONG eventKind)
{
    sl::ReflexOptions forwarded = options;
    const LONG requestedMode = static_cast<LONG>(options.mode);
    const LONG effectiveMode = ApplyConfiguredModeOverride(ApplyKeepReflexOn(requestedMode));
    const uint32_t effectiveUs = ApplyConfiguredOverride(options.frameLimitUs);
    forwarded.mode = static_cast<sl::ReflexMode>(effectiveMode);
    forwarded.frameLimitUs = effectiveUs;

    const sl::Result result = real(forwarded);
    LONG callSequence = 0;
    bool replayable = false;
    if (eventKind == ReflexProbeProtocol::ReflexEventSettings) {
        RememberReflexActivation(requestedMode, result);
        if (g_shared) {
            // Reserve the existing native call sequence before publishing the
            // candidate. The Controller must never observe an accepted event
            // before its replay data is available.
            callSequence = InterlockedIncrement(&g_shared->settingsCallSerial);
            if (result == sl::Result::eOk)
                replayable = SaveReflexRequest(options, static_cast<uint32_t>(callSequence));
        }
    }
    PublishSettingsEvent(ReflexProbeProtocol::ReflexBackendModernSetOptions,
        requestedMode, effectiveMode, options.frameLimitUs, effectiveUs,
        static_cast<LONG>(result), eventKind, callSequence, replayable);
    return result;
}

sl::Result HookReflexSetOptions(const sl::ReflexOptions& options)
{
    PFun_slReflexSetOptions* real = g_realReflexSetOptions.load(std::memory_order_acquire);
    if (!real)
        return sl::Result::eErrorNotInitialized;

    return ForwardReflexOptions(real, options,
        ReflexProbeProtocol::ReflexEventSettings);
}

// Started by the controller for one Force Apply click; nothing waits or polls
// for it. Neither native setter is serialized against the game's threads.
// The module reference protects the function, not the device or slShutdown.
DWORD WINAPI ForceApplyReflexThread(LPVOID argument)
{
    using namespace ReflexProbeProtocol;
    const uint64_t packed = reinterpret_cast<uintptr_t>(argument);
    const auto backend = static_cast<ReflexBackend>(packed >> 32);
    const auto serial = static_cast<uint32_t>(packed);

    PFun_slReflexSetOptions* modern = nullptr;
    PFunNvapiD3DSetSleepMode* native = nullptr;
    if (backend == ReflexBackendModernSetOptions)
        modern = g_realReflexSetOptions.load(std::memory_order_acquire);
    else if (backend == ReflexBackendNativeNvapiD3D)
        native = g_realNvapiD3DSetSleepMode.load(std::memory_order_acquire);
    if (!modern && !native)
        return ForceApplyNoRequest;

    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            modern ? reinterpret_cast<LPCWSTR>(modern) : reinterpret_cast<LPCWSTR>(native), &module))
        return ForceApplyModuleUnloaded;

    // Read the exact accepted game request after acquiring the module
    // reference, as close to submission as possible. No pointer to a
    // Controller allocation is passed to the game.
    ReflexProbeReplay::ReadResult read;
    if (modern) {
        ReflexProbeReplay::Request request{};
        read = g_savedReflexRequest.Read(serial, request);
        if (read == ReflexProbeReplay::ReadResult::Ready) {
            sl::ReflexOptions options{};
            options.mode = static_cast<sl::ReflexMode>(request.mode);
            options.frameLimitUs = request.frameLimitUs;
            options.idThread = request.idThread;
            options.virtualKey = request.virtualKey;
            options.useMarkersToOptimize = request.useMarkersToOptimize;
            ForwardReflexOptions(modern, options, ReflexEventForceApply);
        }
    } else {
        ReflexProbeReplay::NvapiRequest request{};
        read = g_savedReflexRequest.ReadNvapi(serial, request);
        if (read == ReflexProbeReplay::ReadResult::Ready) {
            const auto options = ReflexProbeReplay::ReconstructNvapiOptions(request);
            ForwardNvapiSleepMode(native, reinterpret_cast<void*>(static_cast<uintptr_t>(request.device)),
                &options, sizeof(options), ReflexEventForceApply);
        }
    }
    FreeLibrary(module);
    if (read == ReflexProbeReplay::ReadResult::Ready)
        return ForceApplySubmitted;
    return read == ReflexProbeReplay::ReadResult::Changed
        ? ForceApplyRequestChanged : ForceApplyNoRequest;
}

bool HookLegacySetFeatureConstants(uint32_t feature, const void* constants,
                                   uint32_t frameIndex, uint32_t id)
{
    PFunLegacySetFeatureConstants* real = g_realLegacySetFeatureConstants.load(std::memory_order_acquire);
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
    PFunLegacyPluginSetConstants* real = g_realLegacyPluginSetConstants.load(std::memory_order_acquire);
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
    PFunLegacyPluginGetFunction* real = g_realLegacyPluginGetFunction.load(std::memory_order_acquire);
    if (!real)
        return nullptr;

    void* function = real(functionName);
    if (!functionName || !function)
        return function;

    if (IsReflexProbingEnabled() && strcmp(functionName, "slSetConstants") == 0) {
        if (!BindOriginal(g_realLegacyPluginSetConstants, reinterpret_cast<PFunLegacyPluginSetConstants*>(function), &HookLegacyPluginSetConstants))
            return function;
        SetBackend(ReflexProbeProtocol::ReflexBackendLegacyPluginConstants);
        PublishReflexFunction(function,
            L"SL1 slGetPluginFunction via interposer GetProcAddress IAT");
        MarkWrapped(ReflexProbeProtocol::WrappedLegacyConstants);
        return reinterpret_cast<void*>(&HookLegacyPluginSetConstants);
    }

    return function;
}

FARPROC WINAPI HookInterposerGetProcAddress(HMODULE module, LPCSTR procName)
{
    PFunGetProcAddress* real = g_realGetProcAddress.load(std::memory_order_acquire);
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

    if (!BindOriginal(g_realLegacyPluginGetFunction, reinterpret_cast<PFunLegacyPluginGetFunction*>(result), &HookLegacyPluginGetFunction))

        return result;
    SetBackend(ReflexProbeProtocol::ReflexBackendLegacyPluginConstants);
    PublishReflexModule(module, ReflexProbeProtocol::HookStateReflexFound,
        L"SL1 slGetPluginFunction via interposer GetProcAddress IAT");
    MarkWrapped(ReflexProbeProtocol::WrappedLegacyResolver);
    return reinterpret_cast<FARPROC>(&HookLegacyPluginGetFunction);
}

sl::Result HookSrSetOptions(const sl::ViewportHandle& viewport, const sl::DLSSOptions& options)
{
    auto* real = g_realSrSetOptions.load(std::memory_order_acquire);
    if (!real)
        return sl::Result::eErrorNotInitialized;
    ReflexProbeProtocol::FgEventData data{};
    data.viewport = static_cast<uint32_t>(viewport);
    if (options.structType == sl::DLSSOptions::s_structType &&
        options.structVersion >= 1) {
        data.optionsPresent = 1;
        data.optionsVersion = static_cast<uint32_t>(options.structVersion);
        data.mode = static_cast<uint32_t>(options.mode);
        data.colorWidth = options.outputWidth;
        data.colorHeight = options.outputHeight;
    }
    const auto result = real(viewport, options);
    PublishFgEvent(ReflexProbeProtocol::SrEventSetOptions, data, static_cast<LONG>(result));
    return result;
}

sl::Result HookGetFeatureFunction(sl::Feature feature, const char* functionName, void*& function)
{
    PFun_slGetFeatureFunction* real = g_realGetFeatureFunction.load(std::memory_order_acquire);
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

    if (IsFgInputTraceEnabled() &&
        feature == sl::kFeatureDLSS && strcmp(functionName, "slDLSSSetOptions") == 0) {
        auto* candidate = reinterpret_cast<PFun_slDLSSSetOptions*>(function);
        if (BindOriginal(g_realSrSetOptions, candidate, &HookSrSetOptions)) {
            function = reinterpret_cast<void*>(&HookSrSetOptions);
            MarkWrapped(ReflexProbeProtocol::WrappedSrSet);
        }
    } else if (IsFgProbingEnabled() && feature == sl::kFeatureDLSS_G &&
        strcmp(functionName, "slDLSSGSetOptions") == 0) {
        if (!BindOriginal(g_realFgSetOptions, reinterpret_cast<PFun_slDLSSGSetOptions*>(function), &HookFgSetOptions))
            return result;
        PublishFgFunction(function, 1);
        function = reinterpret_cast<void*>(&HookFgSetOptions);
        MarkWrapped(ReflexProbeProtocol::WrappedFgSet);
    } else if (IsFgProbingEnabled() && g_shared->wrapFgGetState &&
               feature == sl::kFeatureDLSS_G &&
               strcmp(functionName, "slDLSSGGetState") == 0) {
        if (!BindOriginal(g_realFgGetState, reinterpret_cast<PFun_slDLSSGGetState*>(function), &HookFgGetState))
            return result;
        PublishFgFunction(function, 2);
        function = reinterpret_cast<void*>(&HookFgGetState);
        MarkWrapped(ReflexProbeProtocol::WrappedFgGet);
    } else if (IsReflexProbingEnabled() && strcmp(functionName, "slReflexSetOptions") == 0) {
        if (!BindOriginal(g_realReflexSetOptions, reinterpret_cast<PFun_slReflexSetOptions*>(function), &HookReflexSetOptions))
            return result;
        SetBackend(ReflexProbeProtocol::ReflexBackendModernSetOptions);
        PublishReflexFunction(function, g_modernInterceptionMethod);
        function = reinterpret_cast<void*>(&HookReflexSetOptions);
        MarkWrapped(ReflexProbeProtocol::WrappedReflexSet);
        InterlockedExchange(&g_modernReflexCaptured, 1);
    } else if (IsReflexProbingEnabled() && strcmp(functionName, "slReflexSleep") == 0 &&
               g_shared->wrapReflexSleep) {
        if (!BindOriginal(g_realReflexSleep, reinterpret_cast<PFun_slReflexSleep*>(function), &HookReflexSleep))
            return result;
        function = reinterpret_cast<void*>(&HookReflexSleep);
        MarkWrapped(ReflexProbeProtocol::WrappedReflexSleep);
    }

    return result;
}

FARPROC WINAPI HookApplicationGetProcAddress(HMODULE module, LPCSTR procName)
{
    PFunGetProcAddress* real = g_realGetProcAddress.load(std::memory_order_acquire);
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
         (g_shared->wrapReflexSleep &&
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
        if (!BindOriginal(g_realNvapiQueryInterface, reinterpret_cast<PFunNvapiQueryInterface*>(result), &HookNvapiQueryInterface))
            return result;
        g_nvapiQueryInterceptionMethod =
            L"native NVAPI D3D SetSleepMode via application GetProcAddress IAT";
        MarkWrapped(ReflexProbeProtocol::WrappedNvapiResolver);
        return reinterpret_cast<FARPROC>(&HookNvapiQueryInterface);
    }

    if (IsReflexProbingEnabled() && strcmp(procName, "NvAPI_D3D_Sleep") == 0 &&
        _wcsicmp(moduleName, L"nvapi64.dll") == 0 &&
        g_shared->wrapReflexSleep) {
        if (!BindOriginal(g_realNvapiD3DSleep, reinterpret_cast<PFunNvapiD3DSleep*>(result), &HookNvapiD3DSleep))
            return result;
        MarkWrapped(ReflexProbeProtocol::WrappedNvapiSleep);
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
            if (!VerifyEarlyFgInput(module, procName, result)) {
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
        const FARPROC hook = FgInputHooks::ResolveFgInputExport(api, result);
        if (hook != result) {
            InterlockedOr(&g_shared->fgHookBits, ReflexProbeProtocol::kFgInputFirstHookBit << api);
            MarkWrapped(static_cast<ReflexProbeProtocol::WrappedFunction>(
                ReflexProbeProtocol::WrappedInputConstants + api));
            NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryDynamicArmed);
        } else {
            NoteFgInputDiscovery(api, ReflexProbeProtocol::FgDiscoveryBindingRejected);
        }
        return hook;
    }

    if (!streamlineName || _wcsicmp(moduleName, L"sl.interposer.dll") != 0) {
        return result;
    }

    if (!BindOriginal(g_realGetFeatureFunction, reinterpret_cast<PFun_slGetFeatureFunction*>(result), &HookGetFeatureFunction))

        return result;
    SetModernInterceptionMethodFromAddress(_ReturnAddress(), L"GetProcAddress IAT");
    if (IsReflexProbingEnabled()) {
        SetBackend(ReflexProbeProtocol::ReflexBackendModernSetOptions);
        PublishReflexModule(module, ReflexProbeProtocol::HookStateReflexFound,
            g_modernInterceptionMethod);
    }
    MarkWrapped(ReflexProbeProtocol::WrappedFeatureResolver);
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

    // Count only successful IAT installation, not the number of import slots.
    using namespace ReflexProbeProtocol;
    if (replacement == reinterpret_cast<void*>(&HookApplicationGetProcAddress) ||
        replacement == reinterpret_cast<void*>(&HookInterposerGetProcAddress))
        MarkWrapped(WrappedGetProcAddress);
    else if (replacement == reinterpret_cast<void*>(&HookNvapiQueryInterface))
        MarkWrapped(WrappedNvapiResolver);
    else if (replacement == reinterpret_cast<void*>(&HookNvapiD3DSetSleepMode))
        MarkWrapped(WrappedNvapiSetSleep);
    else if (replacement == reinterpret_cast<void*>(&HookNvapiD3DSleep))
        MarkWrapped(WrappedNvapiSleep);
    else if (replacement == reinterpret_cast<void*>(&HookGetFeatureFunction))
        MarkWrapped(WrappedFeatureResolver);
    else if (replacement == reinterpret_cast<void*>(&HookLegacySetFeatureConstants))
        MarkWrapped(WrappedLegacyFeatureConstants);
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
                    if (!BindOriginal(g_realNvapiQueryInterface, reinterpret_cast<PFunNvapiQueryInterface*>(current), &HookNvapiQueryInterface))
                        continue;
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
                    if (!BindOriginal(g_realNvapiD3DSetSleepMode, reinterpret_cast<PFunNvapiD3DSetSleepMode*>(current), &HookNvapiD3DSetSleepMode))
                        continue;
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
            if (sleepMatches && g_shared && g_shared->wrapReflexSleep) {
                armedAny = true;
                if (current != reinterpret_cast<void*>(&HookNvapiD3DSleep)) {
                    if (!BindOriginal(g_realNvapiD3DSleep, reinterpret_cast<PFunNvapiD3DSleep*>(current), &HookNvapiD3DSleep))
                        continue;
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

            if (!BindOriginal(g_realGetProcAddress, reinterpret_cast<PFunGetProcAddress*>(expectedGetProcAddress), &HookApplicationGetProcAddress))

                continue;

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

            if (!BindOriginal(g_realGetProcAddress, reinterpret_cast<PFunGetProcAddress*>(current), &HookInterposerGetProcAddress))

                continue;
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
    const bool traceInputs = IsFgInputInterceptionEnabled() && !context.legacy &&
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
                            if (!IsFgInputApiSelected(api)) continue;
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
                    if (!IsFgInputApiSelected(api)) continue;
                    const FARPROC target = context.inputExports[api];
                    if (!target || current != reinterpret_cast<void*>(target))
                        continue;
                    const FARPROC hook = FgInputHooks::ResolveFgInputExport(api, target);
                    if (hook != target) {
                        if (!PatchImportSlot(thunk, reinterpret_cast<void*>(hook),
                                kFgInputExports[api].wideName))
                            return false;
                        InterlockedOr(&g_shared->fgHookBits,
                            ReflexProbeProtocol::kFgInputFirstHookBit << api);
                        MarkWrapped(static_cast<ReflexProbeProtocol::WrappedFunction>(
                            ReflexProbeProtocol::WrappedInputConstants + api));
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

                if (!BindOriginal(g_realGetFeatureFunction, reinterpret_cast<PFun_slGetFeatureFunction*>(modernResolver), &HookGetFeatureFunction))

                    continue;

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

                if (!BindOriginal(g_realLegacySetFeatureConstants, reinterpret_cast<PFunLegacySetFeatureConstants*>(legacySetConstants), &HookLegacySetFeatureConstants))

                    continue;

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
    // Worker-only cache; use the existing discovery loop, not a new scan or
    // an API call. Reclassify if that loop observes a different interposer.
    static HMODULE classifiedFgInterposer = nullptr;
    if (IsFgProbingEnabled() && !context.interposer && classifiedFgInterposer) {
        classifiedFgInterposer = nullptr;
        InterlockedExchange(&g_shared->fgMultiplierCompatibility,
            static_cast<LONG>(FgMultiplierCompatibility::Unverified));
    }
    if (context.interposer && (IsReflexProbingEnabled() || IsFgProbingEnabled())) {
        context.modernResolver = reinterpret_cast<void*>(
            GetProcAddress(context.interposer, "slGetFeatureFunction"));
        context.legacySetConstants = reinterpret_cast<void*>(
            GetProcAddress(context.interposer, "slSetFeatureConstants"));
        // Reuse the worker's existing version read, once for the diagnostic
        // classification of each verified interposer. Early hooks can report
        // stable IDs before this point, but ambiguous IDs remain unknown.
        const bool classifyAlpha = IsFgInputInterceptionEnabled() &&
            (FgInputHooks::InputStatusEnabled() || IsFgInputTraceEnabled()) &&
            g_fgInputModernInterposer.load(std::memory_order_acquire) != context.interposer;
        uint32_t diagnosticUiAlphaTag = 0;
        const bool classifyMultiplier = IsFgProbingEnabled() &&
            context.interposer != classifiedFgInterposer;
        if (classifyMultiplier && classifiedFgInterposer)
            InterlockedExchange(&g_shared->fgMultiplierCompatibility,
                static_cast<LONG>(FgMultiplierCompatibility::Pending));
        auto multiplierCompatibility = FgMultiplierCompatibility::Unverified;
        if (IsReflexProbingEnabled() || IsFgInputInterceptionEnabled() || classifyMultiplier)
            context.legacy = IsLegacyStreamlineInterposer(context.interposer,
                classifyAlpha ? &diagnosticUiAlphaTag : nullptr,
                classifyMultiplier ? &multiplierCompatibility : nullptr);
        if (classifyMultiplier) {
            if (!context.modernResolver)
                multiplierCompatibility = FgMultiplierCompatibility::Unverified;
            classifiedFgInterposer = context.interposer;
            InterlockedExchange(&g_shared->fgMultiplierCompatibility,
                static_cast<LONG>(multiplierCompatibility));
        }
        if (IsFgInputInterceptionEnabled() && !context.legacy && context.modernResolver) {
            if (classifyAlpha)
                FgInputHooks::SetDiagnosticUiAlphaTag(diagnosticUiAlphaTag);
            // An intercepted GetProcAddress can return a third-party thunk.
            // Accept only pointers owned by the actual SL interposer. Never
            // substitute a different address for an existing overlay hook.
            for (uint32_t api = 0; api < ReflexProbeProtocol::FgInputApiCount; ++api) {
                if (!IsFgInputApiSelected(api)) continue;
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
        } else if (IsFgInputInterceptionEnabled()) {
            FgInputHooks::SetDiagnosticUiAlphaTag(0);
            g_fgInputModernInterposer.store(nullptr, std::memory_order_release);
        }
    } else if (IsFgInputInterceptionEnabled()) {
        FgInputHooks::SetDiagnosticUiAlphaTag(0);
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

    if (IsReflexProbingEnabled())
        InterlockedExchange64(&g_shared->forceApplyReflexEntry,
            reinterpret_cast<LONG64>(&ForceApplyReflexThread));
    if (IsFgProbingEnabled())
        InterlockedExchange64(&g_shared->forceApplyFgEntry,
            reinterpret_cast<LONG64>(&ForceApplyFgThread));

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
        const bool inputDiscoveryPending = IsFgInputInterceptionEnabled() && attempt < 300;
        const bool setterResolvedBeforeScan = IsFgProbingEnabled() &&
            (ReadAcquire(&g_shared->fgHookBits) & 1);
        const bool multiplierPending = IsFgProbingEnabled() &&
            ReadAcquire(&g_shared->fgMultiplierCompatibility) ==
                static_cast<LONG>(FgMultiplierCompatibility::Pending);
        if ((fgPending || reflexPending || inputDiscoveryPending || multiplierPending) &&
            !PatchLoadedStreamlineImports(foundStreamlineImport))
            return 1;
        // An alternate/early resolver can resolve the setter without a
        // discoverable named interposer. Once resolved and scanned, treat
        // absent metadata as unverified rather than waiting forever.
        if (multiplierPending && setterResolvedBeforeScan &&
            ReadAcquire(&g_shared->fgMultiplierCompatibility) ==
                static_cast<LONG>(FgMultiplierCompatibility::Pending))
            InterlockedExchange(&g_shared->fgMultiplierCompatibility,
                static_cast<LONG>(FgMultiplierCompatibility::Unverified));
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
            ReadAcquire(&g_shared->fgMultiplierCompatibility) !=
                static_cast<LONG>(FgMultiplierCompatibility::Pending) &&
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
