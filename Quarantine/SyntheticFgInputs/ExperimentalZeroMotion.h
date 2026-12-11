#pragma once

// Branch-only positive-control experiment. No game-owned resource is written,
// retained, or replayed. Only the native Cyberpunk D3D12 slSetTag path is used.
#include <d3d12.h>
#include <wrl/client.h>
#include <memory>
#include <new>
#include <cstring>
#include "../Common/Protocol.h"
#include "FgPrivateTextures.h"

namespace ExperimentalZeroMotion {
using Microsoft::WRL::ComPtr;
using namespace ReflexProbeProtocol;

inline bool Enabled()
{
    static const bool enabled = [] {
        wchar_t value[2]{};
        if (GetEnvironmentVariableW(L"REFLEXPROBE_EXPERIMENT_ZERO_MOTION", value, 2) != 1 ||
            value[0] != L'1')
            return false;
        wchar_t path[kPathChars]{};
        const DWORD n = GetModuleFileNameW(nullptr, path, _countof(path));
        if (!n || n >= _countof(path))
            return false;
        const wchar_t* name = wcsrchr(path, L'\\');
        return _wcsicmp(name ? name + 1 : path, L"Cyberpunk2077.exe") == 0;
    }();
    return enabled;
}

inline bool DepthEnabled()
{
    static const bool enabled = [] {
        wchar_t value[2]{};
        return Enabled() &&
            GetEnvironmentVariableW(L"REFLEXPROBE_EXPERIMENT_FLAT_DEPTH", value, 2) == 1 &&
            value[0] == L'1';
    }();
    return enabled;
}

inline bool ClearHudlessEnabled()
{
    static const bool enabled = [] {
        wchar_t value[2]{};
        return DepthEnabled() &&
            GetEnvironmentVariableW(L"REFLEXPROBE_EXPERIMENT_CLEAR_HUDLESS", value, 2) == 1 &&
            value[0] == L'1';
    }();
    return enabled;
}

inline bool ContinueInputsEnabled()
{
    static const bool enabled = [] {
        wchar_t value[2]{};
        return ClearHudlessEnabled() &&
            GetEnvironmentVariableW(L"REFLEXPROBE_EXPERIMENT_CONTINUE_INPUTS", value, 2) == 1 &&
            value[0] == L'1';
    }();
    return enabled;
}

// Shared allocator; experimental authorization and readiness remain local.
using FgPrivateTextures::TextureSlot;
using FgPrivateTextures::LockScope;
using FgPrivateTextures::DepthViewFormat;
using FgPrivateTextures::DepthUploadPattern;
using FgPrivateTextures::Initialize;
inline TextureSlot g_motion, g_depth;

// Only single-tag, extension-free, volatile motion or hardware-depth paths.
// The replacement is also volatile to preserve SL's existing copy contract.
// No fallback to a stale game pointer. A change of device/size/format disables
// substitution for that tag; no additional GPU allocation attempts.
inline ID3D12Resource* Select(const sl::ResourceTag* tags, uint32_t count,
                            sl::CommandBuffer* cmd, FgInputData& d, bool depth)
{
    auto& slot = depth ? g_depth : g_motion;
    const auto type = depth ? sl::kBufferTypeDepth : sl::kBufferTypeMotionVectors;
    d.zeroMotionStatus = ZeroMotionUnsupported;
    if (!tags || count != 1 || !cmd || tags->structVersion != sl::kStructVersion1 ||
        tags->type != type || tags->next ||
        tags->lifecycle != sl::ResourceLifecycle::eOnlyValidNow)
        return nullptr;
    const auto* source = tags->resource;
    if (!source || source->structVersion != sl::kStructVersion1 || source->next ||
        source->type != sl::ResourceType::eTex2d || !source->native ||
        source->memory || source->view)
        return nullptr;

    // This COM cast is restricted to the explicitly opted-in Cyberpunk D3D12
    // process. QueryInterface verifies the resource interface before use.
    ComPtr<ID3D12Resource> native;
    HRESULT hr = reinterpret_cast<IUnknown*>(source->native)->QueryInterface(
        IID_PPV_ARGS(native.GetAddressOf()));
    if (FAILED(hr)) { d.zeroMotionHr = static_cast<uint32_t>(hr); return nullptr; }
    const auto desc = native->GetDesc();
    d.zeroMotionFormat = static_cast<uint32_t>(desc.Format);
    d.zeroMotionWidth = desc.Width <= UINT32_MAX ? static_cast<uint32_t>(desc.Width) : 0;
    d.zeroMotionHeight = desc.Height;
    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || !desc.Width || !desc.Height ||
        desc.Width > 8192 || desc.Height > 8192 || desc.Width * desc.Height > 32ull * 1024 * 1024 ||
        desc.DepthOrArraySize != 1 || desc.MipLevels != 1 ||
        desc.SampleDesc.Count != 1 || desc.SampleDesc.Quality != 0)
        return nullptr;
    if (depth) {
        uint32_t bits = 0;
        UINT bytes = 0;
        if (DepthViewFormat(desc) == DXGI_FORMAT_UNKNOWN &&
            !DepthUploadPattern(desc.Format, bits, bytes))
            return nullptr;
    } else if (desc.Format != DXGI_FORMAT_R16G16_FLOAT &&
               desc.Format != DXGI_FORMAT_R32G32_FLOAT &&
               desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT) {
        return nullptr;
    }
    ComPtr<ID3D12Device> device;
    hr = native->GetDevice(IID_PPV_ARGS(device.GetAddressOf()));
    if (FAILED(hr)) { d.zeroMotionHr = static_cast<uint32_t>(hr); return nullptr; }
    if (device->GetNodeCount() != 1)
        return nullptr;
    if (!TryAcquireSRWLockExclusive(&slot.lock)) {
        d.zeroMotionStatus = ZeroMotionBusy;
        return nullptr;
    }
    const LockScope lock{&slot.lock};
    if (!slot.attempted) {
        slot.attempted = true;
        slot.sourceDesc = desc;
        slot.initResult = Initialize(device.Get(), desc, slot, depth);
    }
    if (FAILED(slot.initResult) || !slot.texture) {
        d.zeroMotionStatus = ZeroMotionInitFailed;
        d.zeroMotionHr = static_cast<uint32_t>(slot.initResult);
        return nullptr;
    }
    if (slot.device != device.Get() || slot.sourceDesc.Width != desc.Width ||
        slot.sourceDesc.Height != desc.Height || slot.sourceDesc.Format != desc.Format ||
        (depth && DepthViewFormat(slot.sourceDesc) != DepthViewFormat(desc))) {
        d.zeroMotionStatus = ZeroMotionMismatch;
        return nullptr;
    }
    d.zeroMotionStatus = ZeroMotionApplied;
    return slot.texture;
}
// Learn metadata after successful native forwarding in continuity mode.
// The private texture is prepared separately; no game resource or command
// list is retained. Standalone positive controls still substitute inputs.
inline void RecordAccepted(bool depth, const sl::Extent* extent)
{
    auto& slot = depth ? g_depth : g_motion;
    AcquireSRWLockExclusive(&slot.lock);
    const LockScope lock{&slot.lock};
    slot.accepted = extent != nullptr;
    if (extent)
        slot.acceptedExtent = *extent;
}

struct PreparedInput {
    ID3D12Resource* texture = nullptr;
    ID3D12Device* device = nullptr;
    uint32_t width = 0, height = 0, format = 0;
    sl::Extent extent{};
};

inline bool Snapshot(bool depth, PreparedInput& out)
{
    auto& slot = depth ? g_depth : g_motion;
    if (!TryAcquireSRWLockExclusive(&slot.lock))
        return false;
    const LockScope lock{&slot.lock};
    if (!slot.accepted || !slot.texture || !slot.device)
        return false;
    out.texture = slot.texture;
    out.device = slot.device;
    out.width = static_cast<uint32_t>(slot.sourceDesc.Width);
    out.height = slot.sourceDesc.Height;
    out.format = static_cast<uint32_t>(slot.sourceDesc.Format);
    out.extent = slot.acceptedExtent;
    return true;
}
} // namespace ExperimentalZeroMotion
