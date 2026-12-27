#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdint.h>
#include <stdlib.h> // MSVC _countof
#include "WrappedFunctions.h"
#include "FgInputStatus.h"
#include "FgPolicy.h"

namespace ReflexProbeProtocol {

constexpr uint32_t kMagic = 0x31505246; // "FRP1" little-endian.
constexpr uint32_t kVersion = 40;
constexpr uint32_t kEventCapacity = 4096;
constexpr uint32_t kPathChars = 1024;
constexpr uint32_t kVersionChars = 64;
constexpr uint32_t kErrorChars = 512;

// Human-readable source tag for rapid local rebuild/testing. The controller also hashes the
// actual EXE and DLL on disk, so a stale or mismatched binary is obvious in copied logs.
constexpr wchar_t kBuildTag[] = L"2026-12-27.117-fg-input-section-contrast";

constexpr wchar_t kMappingPrefix[] = L"Local\\ReflexProbe.";

// Monotonic per-target inventory: successful pointer substitutions or
// installed slots, not discovery, call counts, or number of hook sites.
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
    SrEventSetOptions = 7,
    ReflexEventForceApply = 8, // probe-originated Reflex setter, not a game call
    ReflexEventReplayUnavailable = 9, // accepted unknown request; no state fields
    FgEventForceApply = 10 // probe-originated FG setter; separate ordinal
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
    // FG SetOptions replay only. Keep these out of ordinary state comparisons
    // and remote/log presentation. The address is opaque in the Controller.
    uint32_t replayable;
    uint64_t errorCallbackAddress;
    uint32_t reserved15;
};

// The Controller fills this immutable slot only on a click. It never writes
// another command while its one-shot FG thread is live.
struct FgReplayCommand {
    FgEventData request;
    FgVerifiedValue history;
    uint32_t policy;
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

// Present only for an accepted NVAPI request that cannot be replayed.
// No native device pointer or uninitialized reserved byte values leave the target.
struct NvapiReplayDiagnostic {
    uint32_t version; // high word version, low word byte size (zero if no params)
    uint32_t flags; // original low latency, boost, markers, min queue time bytes
    uint32_t reservedMask; // bit i: reserved byte at offset 14 + i is nonzero
    uint32_t presence;
};
enum NvapiReplayPresence : uint32_t {
    NvapiReplayHasParams = 1u << 0,
    NvapiReplayHasDevice = 1u << 1,
    NvapiReplayHasV1Layout = 1u << 2
};

struct ReflexEvent {
    volatile LONG sequence;
    // Event-specific metadata in existing x64 padding.
    // FG input/options: trace thread ID; native Reflex settings: whether an
    // accepted request is replayable by Force Apply.
    union { uint32_t fgTraceThreadId; uint32_t reflexReplayable; };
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
    // Reflex settings use a payload only for accepted, non-replayable NVAPI calls.
    // Producers publish only their own member before the sequence commit.
    union {
        FgEventData fg;
        PresentationEventData presentation;
        FgInputData fgInput;
        NvapiReplayDiagnostic nvapiReplay;
    };
};
#ifdef _WIN64
static_assert(sizeof(ReflexEvent) == 504, "Unexpected x64 transport event layout");
#endif

enum ReflexSleepPolicy : LONG { SleepCount = 1, SleepSuppress = 2 };

struct SharedState {
    uint32_t magic;
    uint32_t version;
    uint32_t structSize;
    DWORD targetProcessId;

    volatile LONG configSequence;
    volatile LONG overrideEnabled;
    volatile LONG overrideUs;
    volatile LONG forceBoostWhenOn;
    volatile LONG reflexSleepPolicy; // live Count/Suppress bits
    LONG wrapReflexSleep; // immutable acquisition-time decision
    // Feature selection is immutable for the lifetime of the acquired target.
    LONG probeReflexEnabled;
    LONG probeDlssFgEnabled;
    LONG probePresentationEnabled;
    LONG wrapFgGetState; // acquisition-time, original pointer when false
    LONG traceFgInputs; // experimental, acquisition-time
    LONG syntheticFgInputs; // Synthetic FG opt-in, acquisition-time
    LONG observeFgInputs; // independent status-only acquisition-time diagnostic
    volatile LONG fgPolicyBits;
    volatile LONG fgMultiplierCompatibility; // FgMultiplierCompatibility, DLL discovery only
    volatile LONG presentationSyncOverrideEnabled;
    volatile LONG presentationSyncInterval; // 0-4
    volatile LONG presentationTearingOverrideEnabled;
    volatile LONG presentationTearingOverrideOn;

    // Thread entry inside the injected DLL, published once when Reflex probing
    // is enabled. Started only for a Force Apply click with a backend + serial.
    alignas(8) volatile LONG64 forceApplyReflexEntry;
    volatile LONG forceApplyReflexSerial; // separate from game setter calls

    alignas(8) volatile LONG64 forceApplyFgEntry;
    volatile LONG forceApplyFgSerial;
    volatile LONG fgReplayGameSerial; // published last; expected latest game setter ordinal
    FgReplayCommand fgReplayCommand;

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

    // One nonblocking writer at a time, odd sequence during mutation.
    // Contention is marked separately so a missed observation never looks definitive.
    volatile LONG fgInputStatusSequence;
    volatile LONG fgInputStatusMissed;
    ReflexProbeFgInputStatus::RawState fgInputStatus;

    ReflexEvent events[kEventCapacity];
};

// Exit codes of the Force Apply thread.
enum ForceApplyResult : DWORD {
    ForceApplySubmitted = 1, // the setter result is in the published event
    ForceApplyNoRequest = 2,
    ForceApplyModuleUnloaded = 3,
    ForceApplyRequestChanged = 4, // candidate superseded or not coherently published
    ForceApplyPolicyChanged = 5
};

} // namespace ReflexProbeProtocol
