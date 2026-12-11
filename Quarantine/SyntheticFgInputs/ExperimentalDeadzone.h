#pragma once

// Deadzone-only preparation and bounded continuity experiment.
#include "ExperimentalZeroMotion.h"
#include <atomic>
#include <cfloat>

namespace ExperimentalDeadzone {
using namespace ReflexProbeProtocol;
using Microsoft::WRL::ComPtr;

inline bool Enabled()
{
    static const bool enabled = [] {
        wchar_t value[2]{};
        if (GetEnvironmentVariableW(L"REFLEXPROBE_EXPERIMENT_DEADZONE_PREPARE", value, 2) != 1 ||
            value[0] != L'1')
            return false;
        wchar_t path[kPathChars]{};
        const DWORD n = GetModuleFileNameW(nullptr, path, _countof(path));
        if (!n || n >= _countof(path))
            return false;
        const wchar_t* name = wcsrchr(path, L'\\');
        return _wcsicmp(name ? name + 1 : path, L"DeadzoneSteam-Win64-Shipping.exe") == 0;
    }();
    return enabled;
}

inline bool ContinueEnabled()
{
    static const bool enabled = [] {
        wchar_t value[2]{};
        return Enabled() &&
            GetEnvironmentVariableW(L"REFLEXPROBE_EXPERIMENT_DEADZONE_CONTINUE", value, 2) == 1 &&
            value[0] == L'1';
    }();
    return enabled;
}

// Independent control: retain a successful native Reflex activation when
// Deadzone subsequently asks for Off. Never force initial startup activation.
inline bool KeepReflexEnabled()
{
    static const bool enabled = [] {
        wchar_t value[2]{};
        return ContinueEnabled() &&
            GetEnvironmentVariableW(L"REFLEXPROBE_EXPERIMENT_DEADZONE_KEEP_REFLEX", value, 2) == 1 &&
            value[0] == L'1';
    }();
    return enabled;
}
inline std::atomic<bool> g_reflexWasActive{false};

// Separate opt-in for a hypothesized frame association during periods
// where only the other observed engine thread requests frame tokens.
inline bool OtherThreadFallbackEnabled()
{
    static const bool enabled = [] {
        wchar_t value[2]{};
        return ContinueEnabled() &&
            GetEnvironmentVariableW(L"REFLEXPROBE_EXPERIMENT_DEADZONE_OTHER_THREAD", value, 2) == 1 &&
            value[0] == L'1';
    }();
    return enabled;
}

// Separate private texture slots and one preparation attempt per process.
// These objects are never shared with the Cyberpunk experiment.
inline ExperimentalZeroMotion::TextureSlot g_depth, g_motion;
inline SRWLOCK g_prepareLock = SRWLOCK_INIT;
inline uint32_t g_status = ZeroMotionDisabled;
inline HRESULT g_hr = E_FAIL;

inline bool EligibleTag(const sl::ResourceTag& tag, const FgTagDetail& detail,
                        sl::BufferType type, DXGI_FORMAT format)
{
    const auto& sample = detail.firstNativeDesc;
    if (tag.structType != sl::ResourceTag::s_structType ||
        tag.structVersion != sl::kStructVersion1 || tag.next ||
        tag.type != type || tag.lifecycle != sl::ResourceLifecycle::eOnlyValidNow ||
        !tag.extent.width || !tag.extent.height ||
        sample.status != FgNativeDescVerified ||
        sample.format != static_cast<uint32_t>(format))
        return false;
    const auto* r = tag.resource;
    const sl::StructType zeroGuid{};
    return r && r->structVersion == 0 && r->structType == zeroGuid && !r->next &&
        r->type == sl::ResourceType::eTex2d && r->native && !r->memory && !r->view;
}

inline HRESULT ReadSource(const sl::Resource& source, DXGI_FORMAT format,
                          D3D12_RESOURCE_DESC& desc, ComPtr<ID3D12Device>& device)
{
    ComPtr<ID3D12Resource> native;
    HRESULT hr = reinterpret_cast<IUnknown*>(source.native)->QueryInterface(
        IID_PPV_ARGS(native.GetAddressOf()));
    if (FAILED(hr)) return hr;
    if (!native) return E_NOINTERFACE;
    desc = native->GetDesc();
    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        !desc.Width || !desc.Height || desc.Width > 8192 || desc.Height > 8192 ||
        desc.Width * desc.Height > 32ull * 1024 * 1024 || desc.Format != format ||
        desc.DepthOrArraySize != 1 || desc.MipLevels != 1 ||
        desc.SampleDesc.Count != 1 || desc.SampleDesc.Quality != 0 ||
        (format == DXGI_FORMAT_R32G8X24_TYPELESS &&
         !(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)))
        return E_INVALIDARG;
    hr = native->GetDevice(IID_PPV_ARGS(device.GetAddressOf()));
    if (FAILED(hr)) return hr;
    return device && device->GetNodeCount() == 1 ? S_OK : E_INVALIDARG;
}

inline void Prepare(const sl::ResourceTag* tags, uint32_t count,
                    sl::CommandBuffer* cmd, FgInputData& d)
{
    if (!tags || count != 4 || !cmd || d.detailCount != 4)
        return;
    if (!TryAcquireSRWLockExclusive(&g_prepareLock))
        return;
    const ExperimentalZeroMotion::LockScope lock{&g_prepareLock};
    // First-sample diagnostics do not establish the current description.
    // Validate the actual native objects in this call before arming.
    if (!EligibleTag(tags[0], d.details[0], sl::kBufferTypeDepth, DXGI_FORMAT_R32G8X24_TYPELESS) ||
        !EligibleTag(tags[1], d.details[1], sl::kBufferTypeMotionVectors, DXGI_FORMAT_R16G16_FLOAT)) {
        d.zeroMotionStatus = ZeroMotionUnsupported;
        return;
    }
    if (g_status != ZeroMotionDisabled && g_status != ZeroMotionDeadzonePrepared) {
        d.zeroMotionStatus = g_status;
        d.zeroMotionHr = static_cast<uint32_t>(g_hr);
        return;
    }
    D3D12_RESOURCE_DESC depthDesc{}, motionDesc{};
    ComPtr<ID3D12Device> depthDevice, motionDevice;
    HRESULT hr = ReadSource(*tags[0].resource, DXGI_FORMAT_R32G8X24_TYPELESS, depthDesc, depthDevice);
    if (SUCCEEDED(hr))
        hr = ReadSource(*tags[1].resource, DXGI_FORMAT_R16G16_FLOAT, motionDesc, motionDevice);
    if (SUCCEEDED(hr) &&
        (depthDevice.Get() != motionDevice.Get() ||
         depthDesc.Width != motionDesc.Width || depthDesc.Height != motionDesc.Height ||
         tags[0].extent.width != depthDesc.Width || tags[0].extent.height != depthDesc.Height ||
         tags[1].extent.width != motionDesc.Width || tags[1].extent.height != motionDesc.Height))
        hr = E_INVALIDARG;
    if (FAILED(hr)) {
        d.zeroMotionStatus = ZeroMotionDeadzoneSourceFailed;
        d.zeroMotionHr = static_cast<uint32_t>(hr);
        return;
    }
    if (g_status == ZeroMotionDisabled) {
        g_depth.sourceDesc = depthDesc;
        g_depth.attempted = true;
        g_hr = g_depth.initResult = ExperimentalZeroMotion::Initialize(
            depthDevice.Get(), depthDesc, g_depth, true, true);
        if (FAILED(g_hr)) {
            g_status = ZeroMotionDeadzoneDepthFailed;
        } else {
            g_motion.sourceDesc = motionDesc;
            g_motion.attempted = true;
            g_hr = g_motion.initResult = ExperimentalZeroMotion::Initialize(
                motionDevice.Get(), motionDesc, g_motion, false);
            g_status = SUCCEEDED(g_hr) ? ZeroMotionDeadzonePrepared : ZeroMotionDeadzoneMotionFailed;
        }
    } else if (g_depth.device != depthDevice.Get() || g_motion.device != motionDevice.Get() ||
               g_depth.sourceDesc.Width != depthDesc.Width ||
               g_depth.sourceDesc.Height != depthDesc.Height ||
               g_motion.sourceDesc.Width != motionDesc.Width ||
               g_motion.sourceDesc.Height != motionDesc.Height) {
        // Keep the original immutable resources alive. Refuse continuation
        // at the new size until a safe retirement strategy is implemented.
        d.zeroMotionStatus = ZeroMotionMismatch;
        return;
    }
    d.zeroMotionStatus = g_status;
    d.zeroMotionHr = static_cast<uint32_t>(g_hr);
}

 // Only scalar frame identity and owned copies of native inputs survive an
 // interception call. Never retain an application frame-token pointer.
struct FrameObservation {
    sl::Constants constants{};
    sl::Extent depthExtent{}, motionExtent{};
    uint32_t frame = 0, constantsFrame = 0, lastSubmittedFrame = 0;
    bool fresh = false, nativeConstants = false, nativeTags = false, armed = false;
    uint32_t otherThreadId = 0, otherNativeMatches = 0;
};
inline thread_local FrameObservation g_frame{};
inline std::atomic<bool> g_faulted{false};
// Diagnostic count only; never terminate continuity based on elapsed frames.
inline std::atomic<uint64_t> g_attempts{0};

// Bounded scalar observations of exactly two token-producing threads.
// The upper 32 bits identify the calling thread, the lower 32 its last
// verified explicit index. A third thread disables only this fallback.
inline std::atomic<uint64_t> g_tokenSources[2]{};
inline std::atomic<bool> g_tokenSourcesAmbiguous{false};

inline void ObserveTokenSource(uint32_t frame)
{
    const uint64_t tid = GetCurrentThreadId();
    const uint64_t packed = (tid << 32) | frame;
    for (auto& slot : g_tokenSources) {
        uint64_t previous = slot.load(std::memory_order_acquire);
        if (!previous && slot.compare_exchange_strong(previous, packed,
            std::memory_order_acq_rel, std::memory_order_acquire))
            return;
        if ((previous >> 32) == tid) {
            slot.store(packed, std::memory_order_release);
            return;
        }
    }
    g_tokenSourcesAmbiguous.store(true, std::memory_order_release);
}

inline bool OtherThreadToken(uint32_t& tid, uint32_t& frame)
{
    if (g_tokenSourcesAmbiguous.load(std::memory_order_acquire))
        return false;
    const uint32_t self = GetCurrentThreadId();
    bool sawSelf = false, sawOther = false;
    for (auto& slot : g_tokenSources) {
        const uint64_t packed = slot.load(std::memory_order_acquire);
        const uint32_t source = static_cast<uint32_t>(packed >> 32);
        if (source == self)
            sawSelf = true;
        else if (source) {
            if (sawOther)
                return false;
            tid = source;
            frame = static_cast<uint32_t>(packed);
            sawOther = true;
        }
    }
    return sawSelf && sawOther &&
        !g_tokenSourcesAmbiguous.load(std::memory_order_acquire);
}

inline void LearnOtherThread(FrameObservation& f)
{
    if (!OtherThreadFallbackEnabled())
        return;
    uint32_t tid = 0, frame = 0;
    if (!f.armed || !OtherThreadToken(tid, frame) ||
        frame < f.constantsFrame || frame - f.constantsFrame > 1) {
        f.otherThreadId = f.otherNativeMatches = 0;
        return;
    }
    if (tid != f.otherThreadId) {
        f.otherThreadId = tid;
        f.otherNativeMatches = 0;
    }
    if (f.otherNativeMatches < 8)
        ++f.otherNativeMatches;
}

inline bool OtherThreadNextFrame(const FrameObservation& f, uint32_t& index)
{
    if (!OtherThreadFallbackEnabled() || f.otherNativeMatches < 8)
        return false;
    uint32_t tid = 0, frame = 0;
    if (!OtherThreadToken(tid, frame) || tid != f.otherThreadId ||
        frame <= f.lastSubmittedFrame || frame - f.lastSubmittedFrame != 1)
        return false;
    index = frame;
    return true;
}

inline void ObserveToken(uint32_t requested, uint32_t returned, bool success)
{
    g_frame.fresh = success && requested == returned;
    g_frame.frame = returned;
    if (g_frame.fresh && OtherThreadFallbackEnabled())
        ObserveTokenSource(returned);
}

inline void ObserveConstants(const sl::Constants& values, uint32_t frame, bool success)
{
    auto& f = g_frame;
    f.nativeConstants = false;
    if (!success || !f.fresh || f.frame != frame ||
        values.structType != sl::Constants::s_structType ||
        values.structVersion != sl::kStructVersion2 || values.next ||
        values.depthInverted != sl::Boolean::eTrue ||
        values.cameraMotionIncluded != sl::Boolean::eTrue)
        return;
    f.constants = values;
    f.constants.next = nullptr;
    f.constantsFrame = frame;
    f.nativeConstants = true;
}

inline void ObserveTags(const sl::ResourceTag* tags, uint32_t count,
                        const FgInputData& d, bool success)
{
    if (count != 4)
        return;
    auto& f = g_frame;
    f.nativeTags = success && tags && d.detailCount == 4 &&
        d.zeroMotionStatus == ZeroMotionDeadzonePrepared &&
        EligibleTag(tags[0], d.details[0], sl::kBufferTypeDepth, DXGI_FORMAT_R32G8X24_TYPELESS) &&
        EligibleTag(tags[1], d.details[1], sl::kBufferTypeMotionVectors, DXGI_FORMAT_R16G16_FLOAT);
    if (f.nativeTags) {
        f.depthExtent = tags[0].extent;
        f.motionExtent = tags[1].extent;
    }
}

inline void EndFrameObservation()
{
    g_frame.fresh = false;
    g_frame.nativeConstants = false;
    g_frame.nativeTags = false;
}

inline void SetIdentity(sl::float4x4& m)
{
    m[0] = sl::float4(1.f, 0.f, 0.f, 0.f);
    m[1] = sl::float4(0.f, 1.f, 0.f, 0.f);
    m[2] = sl::float4(0.f, 0.f, 1.f, 0.f);
    m[3] = sl::float4(0.f, 0.f, 0.f, 1.f);
}

inline sl::Constants SyntheticConstants(const FrameObservation& f, uint32_t frame)
{
    auto values = f.constants;
    SetIdentity(values.clipToPrevClip);
    SetIdentity(values.prevClipToClip);
    values.jitterOffset = sl::float2(0.f, 0.f);
    values.motionVectors3D = sl::Boolean::eFalse;
    values.motionVectorsJittered = sl::Boolean::eFalse;
    if (values.motionVectorsInvalidValue == 0.f)
        values.motionVectorsInvalidValue = FLT_MIN;
    // After a gap, discard temporal history once rather than pretending
    // these fabricated guides describe consecutive native camera frames.
    values.reset = frame - f.lastSubmittedFrame == 1
        ? sl::Boolean::eFalse : sl::Boolean::eTrue;
    return values;
}

inline bool PreparedTextures(ID3D12Resource*& depth, ID3D12Resource*& motion,
                             D3D12_RESOURCE_DESC& depthDesc, D3D12_RESOURCE_DESC& motionDesc)
{
    if (!TryAcquireSRWLockExclusive(&g_prepareLock))
        return false;
    const ExperimentalZeroMotion::LockScope lock{&g_prepareLock};
    if (g_status != ZeroMotionDeadzonePrepared || !g_depth.texture || !g_motion.texture ||
        g_depth.device != g_motion.device)
        return false;
    depth = g_depth.texture;
    motion = g_motion.texture;
    depthDesc = depth->GetDesc();
    motionDesc = motion->GetDesc();
    return true;
}
} // namespace ExperimentalDeadzone
