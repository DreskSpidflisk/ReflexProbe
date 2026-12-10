#pragma once

// Branch-only positive-control experiment. No game-owned resource is written,
// retained, or replayed. Only the native Cyberpunk D3D12 slSetTag path is used.
#include <d3d12.h>
#include <wrl/client.h>
#include <memory>
#include <new>
#include <cstring>
#include "../Common/Protocol.h"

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

// One allocation attempt per process. Keep the successfully initialized
// immutable texture/device alive until process exit, not until the next tag.
// Never hold a reference to the game's original texture.
inline SRWLOCK g_lock = SRWLOCK_INIT;
inline bool g_attempted = false;
inline ID3D12Device* g_device = nullptr;
inline ID3D12Resource* g_texture = nullptr;
inline D3D12_RESOURCE_DESC g_sourceDesc{};
inline HRESULT g_initResult = E_FAIL;
struct LockScope {
    ~LockScope() { ReleaseSRWLockExclusive(&g_lock); }
};

struct UploadWork {
    ComPtr<ID3D12Resource> texture, upload;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    HANDLE event = nullptr;
    ~UploadWork() { if (event) CloseHandle(event); }
};

inline D3D12_HEAP_PROPERTIES Heap(D3D12_HEAP_TYPE type)
{
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    return heap;
}

// Private direct queue; no edits to the application's command list. The CPU
// waits ONCE for initialization. If completion cannot be established after
// submission, intentionally retain the one bounded upload work item until
// process exit rather than release potentially in-flight GPU objects.
inline HRESULT Initialize(ID3D12Device* device, D3D12_RESOURCE_DESC desc)
{
    std::unique_ptr<UploadWork> work(new (std::nothrow) UploadWork{});
    if (!work)
        return E_OUTOFMEMORY;
    desc.Alignment = 0;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = D3D12_RESOURCE_FLAG_NONE;
    const auto defaultHeap = Heap(D3D12_HEAP_TYPE_DEFAULT);
    HRESULT hr = device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE,
        &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
        IID_PPV_ARGS(work->texture.GetAddressOf()));
    if (FAILED(hr)) return hr;

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT rows = 0;
    UINT64 rowBytes = 0, total = 0;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, &rows, &rowBytes, &total);
    if (!rows || !rowBytes || !total || total > 256ull * 1024 * 1024)
        return E_INVALIDARG;

    D3D12_RESOURCE_DESC uploadDesc{};
    uploadDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    uploadDesc.Width = total;
    uploadDesc.Height = 1;
    uploadDesc.DepthOrArraySize = uploadDesc.MipLevels = 1;
    uploadDesc.SampleDesc.Count = 1;
    uploadDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    const auto uploadHeap = Heap(D3D12_HEAP_TYPE_UPLOAD);
    hr = device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE,
        &uploadDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
        IID_PPV_ARGS(work->upload.GetAddressOf()));
    if (FAILED(hr)) return hr;
    const D3D12_RANGE noRead{0, 0};
    void* mapped = nullptr;
    hr = work->upload->Map(0, &noRead, &mapped);
    if (FAILED(hr)) return hr;
    if (!mapped) { work->upload->Unmap(0, nullptr); return E_FAIL; }
    std::memset(mapped, 0, static_cast<size_t>(total));
    const D3D12_RANGE written{0, static_cast<SIZE_T>(total)};
    work->upload->Unmap(0, &written);

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    hr = device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(work->queue.GetAddressOf()));
    if (FAILED(hr)) return hr;
    hr = device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
        IID_PPV_ARGS(work->allocator.GetAddressOf()));
    if (FAILED(hr)) return hr;
    hr = device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, work->allocator.Get(),
        nullptr, IID_PPV_ARGS(work->list.GetAddressOf()));
    if (FAILED(hr)) return hr;
    hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(work->fence.GetAddressOf()));
    if (FAILED(hr)) return hr;
    work->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!work->event) return HRESULT_FROM_WIN32(GetLastError());

    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = work->upload.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = footprint;
    dst.pResource = work->texture.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.SubresourceIndex = 0;
    work->list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = work->texture.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    work->list->ResourceBarrier(1, &barrier);
    hr = work->list->Close();
    if (FAILED(hr)) return hr;
    ID3D12CommandList* lists[] = {work->list.Get()};
    work->queue->ExecuteCommandLists(1, lists);
    hr = work->queue->Signal(work->fence.Get(), 1);
    if (SUCCEEDED(hr))
        hr = work->fence->SetEventOnCompletion(1, work->event);
    if (SUCCEEDED(hr)) {
        const DWORD wait = WaitForSingleObject(work->event, 2000);
        if (wait != WAIT_OBJECT_0)
            hr = wait == WAIT_TIMEOUT ? HRESULT_FROM_WIN32(ERROR_TIMEOUT) : E_FAIL;
        else {
            const UINT64 complete = work->fence->GetCompletedValue();
            if (complete == UINT64_MAX || complete < 1)
                hr = E_FAIL;
        }
    }
    if (FAILED(hr)) {
        (void)work.release(); // GPU completion is unverified; one bounded item.
        return hr;
    }
    g_texture = work->texture.Detach();
    device->AddRef();
    g_device = device;
    return S_OK;
}

// Only the single-tag, extension-free, volatile float motion-vector path.
// The replacement is also volatile to preserve SL's existing copy contract.
// No fallback to a stale game pointer. A change of device/size/format disables
// substitution for that tag; no additional GPU allocation attempts.
inline ID3D12Resource* Select(const sl::ResourceTag* tags, uint32_t count,
                            sl::CommandBuffer* cmd, FgInputData& d)
{
    d.zeroMotionStatus = ZeroMotionUnsupported;
    if (!tags || count != 1 || !cmd || tags->structVersion != sl::kStructVersion1 ||
        tags->type != sl::kBufferTypeMotionVectors || tags->next ||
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
        desc.SampleDesc.Count != 1 || desc.SampleDesc.Quality != 0 ||
        (desc.Format != DXGI_FORMAT_R16G16_FLOAT && desc.Format != DXGI_FORMAT_R32G32_FLOAT &&
         desc.Format != DXGI_FORMAT_R16G16B16A16_FLOAT))
        return nullptr;
    ComPtr<ID3D12Device> device;
    hr = native->GetDevice(IID_PPV_ARGS(device.GetAddressOf()));
    if (FAILED(hr)) { d.zeroMotionHr = static_cast<uint32_t>(hr); return nullptr; }
    if (device->GetNodeCount() != 1)
        return nullptr;
    if (!TryAcquireSRWLockExclusive(&g_lock)) {
        d.zeroMotionStatus = ZeroMotionBusy;
        return nullptr;
    }
    const LockScope lock;
    if (!g_attempted) {
        g_attempted = true;
        g_sourceDesc = desc;
        g_initResult = Initialize(device.Get(), desc);
    }
    if (FAILED(g_initResult) || !g_texture) {
        d.zeroMotionStatus = ZeroMotionInitFailed;
        d.zeroMotionHr = static_cast<uint32_t>(g_initResult);
        return nullptr;
    }
    if (g_device != device.Get() || g_sourceDesc.Width != desc.Width ||
        g_sourceDesc.Height != desc.Height || g_sourceDesc.Format != desc.Format) {
        d.zeroMotionStatus = ZeroMotionMismatch;
        return nullptr;
    }
    d.zeroMotionStatus = ZeroMotionApplied;
    return g_texture;
}
} // namespace ExperimentalZeroMotion
