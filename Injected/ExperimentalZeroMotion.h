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

// Independent one-attempt cache for each input. Immutable textures and
// device references survive until process exit. No game resource is retained.
struct TextureSlot {
    SRWLOCK lock = SRWLOCK_INIT;
    bool attempted = false;
    ID3D12Device* device = nullptr;
    ID3D12Resource* texture = nullptr;
    D3D12_RESOURCE_DESC sourceDesc{};
    HRESULT initResult = E_FAIL;
    bool accepted = false;
    sl::Extent acceptedExtent{};
};
inline TextureSlot g_motion, g_depth;
struct LockScope {
    SRWLOCK* lock;
    ~LockScope() { ReleaseSRWLockExclusive(lock); }
};

// Preserve native texture format. Use a typed DSV for hardware depth,
// otherwise upload a constant single-channel normalized depth texture.
inline DXGI_FORMAT DepthViewFormat(const D3D12_RESOURCE_DESC& desc, bool allowPacked = false)
{
    if (allowPacked && desc.Format == DXGI_FORMAT_R32G8X24_TYPELESS &&
        (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))
        return DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    if (desc.Format == DXGI_FORMAT_D32_FLOAT ||
        (desc.Format == DXGI_FORMAT_R32_TYPELESS &&
         (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)))
        return DXGI_FORMAT_D32_FLOAT;
    if (desc.Format == DXGI_FORMAT_D16_UNORM ||
        (desc.Format == DXGI_FORMAT_R16_TYPELESS &&
         (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)))
        return DXGI_FORMAT_D16_UNORM;
    return DXGI_FORMAT_UNKNOWN;
}
inline bool DepthUploadPattern(DXGI_FORMAT format, uint32_t& bits, UINT& bytes)
{
    switch (format) {
    case DXGI_FORMAT_R32_FLOAT: bits = 0x3f000000u; bytes = 4; return true;
    case DXGI_FORMAT_R16_FLOAT: bits = 0x3800u; bytes = 2; return true;
    case DXGI_FORMAT_R16_UNORM: bits = 0x8000u; bytes = 2; return true;
    default: return false;
    }
}

struct UploadWork {
    ComPtr<ID3D12Resource> texture, upload;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12DescriptorHeap> dsvHeap;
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
inline HRESULT Initialize(ID3D12Device* device, D3D12_RESOURCE_DESC desc,
                          TextureSlot& slot, bool depth, bool allowPacked = false)
{
    std::unique_ptr<UploadWork> work(new (std::nothrow) UploadWork{});
    if (!work)
        return E_OUTOFMEMORY;
    desc.Alignment = 0;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    const DXGI_FORMAT dsvFormat = depth ? DepthViewFormat(desc, allowPacked) : DXGI_FORMAT_UNKNOWN;
    const bool hardwareDepth = dsvFormat != DXGI_FORMAT_UNKNOWN;
    uint32_t depthBits = 0;
    UINT depthBytes = 0;
    if (depth && !hardwareDepth && !DepthUploadPattern(desc.Format, depthBits, depthBytes))
        return E_INVALIDARG;
    desc.Flags = hardwareDepth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL
                               : D3D12_RESOURCE_FLAG_NONE;
    const auto initialState = hardwareDepth ? D3D12_RESOURCE_STATE_DEPTH_WRITE
                                            : D3D12_RESOURCE_STATE_COPY_DEST;
    D3D12_CLEAR_VALUE clear{};
    clear.Format = dsvFormat;
    clear.DepthStencil.Depth = 0.5f;
    const auto defaultHeap = Heap(D3D12_HEAP_TYPE_DEFAULT);
    HRESULT hr = device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE,
        &desc, initialState, hardwareDepth ? &clear : nullptr,
        IID_PPV_ARGS(work->texture.GetAddressOf()));
    if (FAILED(hr)) return hr;

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    if (hardwareDepth) {
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
        heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        heapDesc.NumDescriptors = 1;
        hr = device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(work->dsvHeap.GetAddressOf()));
        if (FAILED(hr)) return hr;
        D3D12_DEPTH_STENCIL_VIEW_DESC view{};
        view.Format = dsvFormat;
        view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(work->texture.Get(), &view,
            work->dsvHeap->GetCPUDescriptorHandleForHeapStart());
    } else {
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
        if (depth) {
            // The footprint is one uncompressed scalar plane. Respect padding.
            if (rowBytes != desc.Width * depthBytes || rows != desc.Height ||
                footprint.Footprint.RowPitch < rowBytes ||
                footprint.Offset > total ||
                (static_cast<UINT64>(rows - 1) * footprint.Footprint.RowPitch + rowBytes) >
                    total - footprint.Offset) {
                work->upload->Unmap(0, nullptr);
                return E_INVALIDARG;
            }
            auto* base = static_cast<unsigned char*>(mapped) + footprint.Offset;
            for (UINT y = 0; y < rows; ++y) {
                auto* row = base + static_cast<size_t>(y) * footprint.Footprint.RowPitch;
                for (UINT64 x = 0; x < desc.Width; ++x)
                    std::memcpy(row + x * depthBytes, &depthBits, depthBytes);
            }
        }
        const D3D12_RANGE written{0, static_cast<SIZE_T>(total)};
        work->upload->Unmap(0, &written);
    }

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

    if (hardwareDepth) {
        const auto clearFlags = dsvFormat == DXGI_FORMAT_D32_FLOAT_S8X24_UINT
            ? static_cast<D3D12_CLEAR_FLAGS>(D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL)
            : D3D12_CLEAR_FLAG_DEPTH;
        work->list->ClearDepthStencilView(work->dsvHeap->GetCPUDescriptorHandleForHeapStart(),
            clearFlags, 0.5f, 0, 0, nullptr);
    } else {
        D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
        src.pResource = work->upload.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint = footprint;
        dst.pResource = work->texture.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.SubresourceIndex = 0;
        work->list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    }
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = work->texture.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = initialState;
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
    slot.texture = work->texture.Detach();
    device->AddRef();
    slot.device = device;
    return S_OK;
}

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
