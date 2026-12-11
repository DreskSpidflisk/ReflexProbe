#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdint.h>
#include <stdlib.h> // MSVC _countof

namespace ReflexProbeProtocol {

constexpr uint32_t kMagic = 0x31505246; // "FRP1" little-endian.
constexpr uint32_t kVersion = 32;
constexpr uint32_t kEventCapacity = 4096;
constexpr uint32_t kPathChars = 1024;
constexpr uint32_t kVersionChars = 64;
constexpr uint32_t kErrorChars = 512;

// Human-readable source tag for rapid local rebuild/testing. The controller also hashes the
// actual EXE and DLL on disk, so a stale or mismatched binary is obvious in copied logs.
constexpr wchar_t kBuildTag[] = L"2026-12-11.98-legacy-tag-continuity";

constexpr wchar_t kMappingPrefix[] = L"Local\\ReflexProbe.";

// Monotonic per-target inventory: successful pointer substitutions or
// installed slots, not discovery, call counts, or number of hook sites.
enum WrappedFunction : uint32_t {
    WrappedGetProcAddress,
    WrappedFeatureResolver,
    WrappedLegacyResolver,
    WrappedLegacyConstants,
    WrappedLegacyFeatureConstants,
    WrappedNvapiResolver,
    WrappedNvapiSetSleep,
    WrappedNvapiSleep,
    WrappedReflexSet,
    WrappedReflexSleep,
    WrappedFgSet,
    WrappedFgGet,
    WrappedSrSet,
    WrappedInputConstants,
    WrappedInputTag,
    WrappedInputFrameTag,
    WrappedInputToken,
    WrappedInputLoaded,
    WrappedFactory0,
    WrappedFactory1,
    WrappedFactory2,
    WrappedD3D11Create,
    WrappedCreateChain,
    WrappedCreateHwnd,
    WrappedCreateCore,
    WrappedCreateComposition,
    WrappedPresent,
    WrappedPresent1,
    WrappedResize,
    WrappedResize1,
    WrappedFunctionCount
};
constexpr const wchar_t* kWrappedFunctionNames[] = {
    L"GetProcAddress",
    L"slGetFeatureFunction",
    L"slGetPluginFunction",
    L"sl.reflex.dll!slSetConstants (SL1)",
    L"slSetFeatureConstants",
    L"nvapi_QueryInterface",
    L"NvAPI_D3D_SetSleepMode",
    L"NvAPI_D3D_Sleep",
    L"slReflexSetOptions",
    L"slReflexSleep",
    L"slDLSSGSetOptions",
    L"slDLSSGGetState",
    L"slDLSSSetOptions",
    L"slSetConstants",
    L"slSetTag",
    L"slSetTagForFrame",
    L"slGetNewFrameToken",
    L"slSetFeatureLoaded",
    L"CreateDXGIFactory",
    L"CreateDXGIFactory1",
    L"CreateDXGIFactory2",
    L"D3D11CreateDeviceAndSwapChain",
    L"IDXGIFactory::CreateSwapChain",
    L"IDXGIFactory2::CreateSwapChainForHwnd",
    L"IDXGIFactory2::CreateSwapChainForCoreWindow",
    L"IDXGIFactory2::CreateSwapChainForComposition",
    L"IDXGISwapChain::Present",
    L"IDXGISwapChain1::Present1",
    L"IDXGISwapChain::ResizeBuffers",
    L"IDXGISwapChain3::ResizeBuffers1",
};
static_assert(_countof(kWrappedFunctionNames) == WrappedFunctionCount);
static_assert(WrappedFunctionCount <= 32);
inline LONG WrappedFunctionBit(WrappedFunction id)
{
    return static_cast<LONG>(uint32_t{1} << static_cast<uint32_t>(id));
}

enum HookState : LONG {
    HookStateWaitingForDll = 0,
    HookStateReflexFound = 1,
    HookStateHooked = 2,
    HookStateError = 3,
    HookStateInterceptArmed = 4
};

enum ReflexBackend : LONG {
    ReflexBackendUnknown = 0,
    ReflexBackendModernSetOptions = 1,
    ReflexBackendLegacyFeatureConstants = 2,
    ReflexBackendLegacyPluginConstants = 3,
    ReflexBackendNativeNvapiD3D = 4
};

enum ReflexEventKind : LONG {
    ReflexEventSettings = 0,
    ReflexEventSleep = 1,
    FgEventSetOptions = 2,
    FgEventGetState = 3,
    PresentationEventSwapChain = 4,
    PresentationEventPresent = 5,
    FgInputEvent = 6,
    SrEventSetOptions = 7
};

// Only POD values cross the shared-memory boundary. FG-specific fields are
// meaningful for FgEventSetOptions / FgEventGetState; SR uses only
// viewport, optionsPresent, optionsVersion, mode, colorWidth and colorHeight.
struct FgEventData {
    uint32_t viewport;
    uint32_t optionsVersion;
    uint32_t optionsPresent;
    uint32_t mode;
    uint32_t generatedFrames; // original game's SetOptions value
    uint32_t forwardedGeneratedFrames; // effective forwarded SetOptions value
    uint32_t flags;
    uint32_t forwardedMode; // forwarded FG SetOptions mode
    uint32_t forwardedFlags;
    uint32_t dynamicWidth;
    uint32_t dynamicHeight;
    uint32_t numBackBuffers;
    uint32_t motionDepthWidth;
    uint32_t motionDepthHeight;
    uint32_t colorWidth;
    uint32_t colorHeight;
    uint32_t colorBufferFormat;
    uint32_t motionBufferFormat;
    uint32_t depthBufferFormat;
    uint32_t hudlessBufferFormat;
    uint32_t uiBufferFormat;
    uint32_t errorCallbackPresent;
    uint32_t targetFrameRateBits; // float bit pattern, options v5+
    uint32_t uiRecomposition;     // options v4+
    uint32_t parallelism;         // options v3+
    uint32_t stateVersion;
    uint32_t stateValid;
    uint32_t status;
    uint32_t minDimension;
    uint32_t framesPresented;     // transient since prior GetState
    uint32_t maxGeneratedFrames;  // state v2+
    uint32_t vsyncAvailable;      // state v2+
    uint32_t dynamicMfgAvailable; // state v4+
};

// DXGI only in this experiment. Identifiers are opaque swap-chain addresses
// in the injected process, not COM pointers for the controller to dereference.
struct PresentationEventData {
    uint64_t swapChain;
    uint32_t method; // 0 = Present, 1 = Present1; creation method for SwapChain event.
    uint32_t syncInterval;
    uint32_t presentFlags; // game request
    uint32_t forwardedSyncInterval;
    uint32_t forwardedPresentFlags;
    uint32_t overrideNotes; // 1=no tearing swap-chain flag, 2=exclusive fullscreen, 4=GetDesc/FS query failure, 8=SyncInterval nonzero, 16=TEST call
    uint32_t width;
    uint32_t height;
    uint32_t buffers;
    uint32_t format;
    uint32_t swapEffect;
    uint32_t creationFlags;
};

// Experimental CPU-side input metadata; never GPU resource ownership.
enum FgInputApi : uint32_t {
    FgInputConstants, FgInputTag, FgInputTagForFrame,
    FgInputFrameToken, FgInputFeatureLoaded, FgInputApiCount
};
constexpr uint32_t kFgInputUnknown = UINT32_MAX;
constexpr LONG kFgInputFirstHookBit = 4;
// One-shot discovery observations, independent of per-call capture.
enum FgInputDiscovery : LONG {
    FgDiscoveryExportVerified = 1 << 0,
    FgDiscoveryExportMissing = 1 << 1,
    FgDiscoveryExportForeign = 1 << 2,
    FgDiscoveryResolverSeen = 1 << 3,
    FgDiscoveryResolverNull = 1 << 4,
    FgDiscoveryOtherModule = 1 << 5,
    FgDiscoveryBeforeVerification = 1 << 6,
    FgDiscoveryPointerMismatch = 1 << 7,
    FgDiscoveryCallerRejected = 1 << 8,
    FgDiscoveryBindingRejected = 1 << 9,
    FgDiscoveryDynamicArmed = 1 << 10,
    FgDiscoveryNamedImport = 1 << 11,
    FgDiscoveryImportMismatch = 1 << 12,
    FgDiscoveryImportArmed = 1 << 13,
    FgDiscoveryFeatureResolver = 1 << 14,
    FgDiscoveryEarlyExportVerified = 1 << 15,
    FgDiscoveryEarlyExportRejected = 1 << 16
};
// Synthetic FG operational state, published by the optional DLL module.
// The controller initializes ContinuityUnavailable; a DLL built with the
// module replaces it with ContinuityWaiting when the session enables it.
enum ContinuityStatus : uint32_t {
    ContinuityWaiting, ContinuitySequential, ContinuityBatched,
    ContinuityPrepared, ContinuityActive, ContinuityNative,
    ContinuityRejected, ContinuitySuspended, ContinuityFaulted, ContinuityUnloaded,
    ContinuityUnavailable,
    // Paths for legacy slSetTag integrations: resource tags only, or tags
    // with an explicit frame token and constants on the setter thread.
    ContinuityLegacyTags, ContinuityLegacyTokens
};
constexpr uint32_t kFgTagDetailLimit = 4;
// Descriptor metadata only; no native pointer or resource contents leave the target.
enum FgNativeDescStatus : uint32_t {
    FgNativeDescNone, FgNativeDescVerified, FgNativeDescRejected,
    FgNativeDescQueryFailed, FgNativeDescException
};
// First eligible native-object sample from the selected diagnostic cache.
// Not a live description of every subsequently submitted resource.
struct FgNativeDesc {
    uint32_t status, hr, dimension, format, width, height;
    uint32_t arraySize, mipLevels, samples, sampleQuality, flags;
};
struct FgTagDetail {
    uint32_t tagVersion, tagGuidFirst, type, lifecycle;
    uint32_t resourceVersion, resourceGuidFirst, nativePresent;
    uint32_t format, width, height, state;
    uint32_t extentWidth, extentHeight;
    FgNativeDesc firstNativeDesc;
};
struct FgInputData {
    uint32_t api, viewport, frame;
    union { uint32_t version; uint32_t requestedFrame; }; // constants / frame token
    uint32_t count;
    uint32_t tagMask, nonNullMask, nullMask;
    uint32_t nowMask, evaluateMask, presentMask, uninspected;
    uint32_t reset, cameraMotion, depthInverted;
    union { uint32_t loaded; uint32_t explicitFrameIndex; }; // feature loaded / frame token
    uint32_t detailCount;
    FgTagDetail details[kFgTagDetailLimit];
};

struct ReflexEvent {
    volatile LONG sequence;
    // Only meaningful for FG input/options events; uses existing x64 padding.
    uint32_t fgTraceThreadId;
    LONGLONG qpc;
    LONG kind;
    LONG callSequence;
    // Historical event identity. SharedState::backend is only discovery status
    // and must not be used to label buffered events after a later hook resolves.
    LONG backend;
    LONG requestedMode;
    LONG effectiveMode;
    uint32_t requestedUs;
    uint32_t effectiveUs;
    LONG result;
    // Event kind selects exactly one payload; Reflex settings/Sleep use none.
    // Producers publish only their own member before the sequence commit.
    union {
        FgEventData fg;
        PresentationEventData presentation;
        FgInputData fgInput;
    };
};
#ifdef _WIN64
static_assert(sizeof(ReflexEvent) == 504, "Unexpected x64 transport event layout");
#endif

// One atomic snapshot for all live FG settings. Acquisition flags remain separate.
enum FgPolicyBits : uint32_t {
    FgForceAuto = 1u << 0,
    FgOverrideOff = 1u << 1,
    FgOffAlways = 1u << 2,
    FgOverrideMultiplier = 1u << 3,
    FgOverrideMenu = 1u << 4,
    FgMenuOn = 1u << 5,
    FgOverrideRetention = 1u << 6,
    FgRetentionOn = 1u << 7,
    // Bits 8-10: multiplier. Keep Reflex On: after a successful native
    // Reflex activation, forward that mode in place of a later Off request.
    FgKeepReflexOn = 1u << 11
};
constexpr uint32_t kFgMultiplierShift = 8;
constexpr uint32_t kFgMultiplierMask = 7;

struct SharedState {
    uint32_t magic;
    uint32_t version;
    uint32_t structSize;
    DWORD targetProcessId;

    volatile LONG configSequence;
    volatile LONG overrideEnabled;
    volatile LONG overrideUs;
    volatile LONG forceBoostWhenOn;
    LONG countReflexSleepCalls;
    // Feature selection is immutable for the lifetime of the acquired target.
    LONG probeReflexEnabled;
    LONG probeDlssFgEnabled;
    LONG probePresentationEnabled;
    LONG wrapFgGetState; // acquisition-time, original pointer when false
    LONG traceFgInputs; // experimental, acquisition-time
    LONG syntheticFgInputs; // Synthetic FG opt-in, acquisition-time
    volatile LONG fgPolicyBits;
    volatile LONG presentationSyncOverrideEnabled;
    volatile LONG presentationSyncInterval; // 0-4
    volatile LONG presentationTearingOverrideEnabled;
    volatile LONG presentationTearingOverrideOn;

    volatile LONG wrappedFunctionBits; // monotonic successful installations/substitutions
    // Synthetic FG status, independent of the capture ring. Detail values
    // are written before the status that they describe.
    volatile LONG continuityStatus; // ContinuityStatus
    volatile LONG continuityPath; // Sequential/Batched/LegacyTags/LegacyTokens once selected, else 0
    volatile LONG continuityHr, continuityWidth, continuityHeight;
    alignas(8) volatile LONG64 continuitySuccessCount; // accepted synthetic submissions
    volatile LONG hookState;
    volatile LONG backend;
    volatile LONG eventSerial;
    volatile LONG settingsCallSerial;
    volatile LONG sleepCallSerial;
    volatile LONG fgSetCallSerial;
    volatile LONG fgGetCallSerial;
    volatile LONG srSetCallSerial;
    volatile LONG fgInputCallSerial;
    volatile LONG presentationCallSerial;
    volatile LONG presentationHookBits; // 1=factory, 2=Present, 4=Present1, 8=ResizeBuffers, 16=D3D11 helper, 32=factory recursion detected, 64=missing Present predecessor.
    volatile LONG fgHookBits; // 1 = SetOptions resolved; 2 = GetState resolved.
    volatile LONG fgInputDiscoveryPending[FgInputApiCount]; // one-shot observations, drained by controller

    wchar_t targetPath[kPathChars];
    wchar_t reflexPath[kPathChars];
    wchar_t reflexVersion[kVersionChars];
    wchar_t fgPath[kPathChars];
    wchar_t fgVersion[kVersionChars];
    wchar_t fgMethod[256];
    wchar_t injectedBuild[kVersionChars];
    wchar_t lastError[kErrorChars];

    ReflexEvent events[kEventCapacity];
};

} // namespace ReflexProbeProtocol
