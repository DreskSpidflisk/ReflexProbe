#pragma once

// Deadzone-only preparation experiment. Native tags are always forwarded
// unchanged; no constants or synthetic tags are submitted in this build.
#include "ExperimentalZeroMotion.h"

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
        tag.extent.width != 1536 || tag.extent.height != 864 ||
        sample.status != FgNativeDescVerified ||
        sample.format != static_cast<uint32_t>(format) ||
        sample.width != 1536 || sample.height != 864)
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
        desc.Width != 1536 || desc.Height != 864 || desc.Format != format ||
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
    if (g_status == ZeroMotionDisabled) {
        // First observed exact four-tag batch: depth, MV, NoWarpMask, HUDless.
        // Refuse other formats/layouts rather than extrapolate from .62.
        if (!EligibleTag(tags[0], d.details[0], sl::kBufferTypeDepth, DXGI_FORMAT_R32G8X24_TYPELESS) ||
            !EligibleTag(tags[1], d.details[1], sl::kBufferTypeMotionVectors, DXGI_FORMAT_R16G16_FLOAT))
            return; // Wait for a batch with verified samples.
        D3D12_RESOURCE_DESC depthDesc{}, motionDesc{};
        ComPtr<ID3D12Device> depthDevice, motionDevice;
        g_hr = ReadSource(*tags[0].resource, DXGI_FORMAT_R32G8X24_TYPELESS, depthDesc, depthDevice);
        if (SUCCEEDED(g_hr))
            g_hr = ReadSource(*tags[1].resource, DXGI_FORMAT_R16G16_FLOAT, motionDesc, motionDevice);
        if (FAILED(g_hr) || depthDevice.Get() != motionDevice.Get()) {
            if (SUCCEEDED(g_hr)) g_hr = E_INVALIDARG;
            g_status = ZeroMotionDeadzoneSourceFailed;
        } else {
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
        }
    }
    // Status describes the original bounded preparation attempt, not a
    // guarantee of compatibility with any later resource or render size.
    d.zeroMotionStatus = g_status;
    d.zeroMotionHr = static_cast<uint32_t>(g_hr);
}
} // namespace ExperimentalDeadzone
