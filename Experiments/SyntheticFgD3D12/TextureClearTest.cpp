#include "TextureClearTest.h"
#include <wrl/client.h>
#include <cstdio>
#include <cstdint>
#include <cstring>

using Microsoft::WRL::ComPtr;

static bool CheckHr(HRESULT hr, const char* operation)
{
    if (FAILED(hr)) {
        std::printf("FAIL: %s (0x%08lX)\n", operation, static_cast<unsigned long>(hr));
        return false;
    }
    return true;
}

static D3D12_RESOURCE_DESC Texture(DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags)
{
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = 128;
    desc.Height = 72;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = flags;
    return desc;
}

static D3D12_HEAP_PROPERTIES Heap(D3D12_HEAP_TYPE type)
{
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    heap.CreationNodeMask = 1;
    heap.VisibleNodeMask = 1;
    return heap;
}

bool RunTextureClearTest(ID3D12Device& device)
{
    // Test-only resources. Keep this separate from the storage component
    // until their initialization and lifetime requirements are validated.
    const auto depthDesc = Texture(DXGI_FORMAT_R32G8X24_TYPELESS,
        D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    const auto motionDesc = Texture(DXGI_FORMAT_R16G16_FLOAT,
        D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    const auto defaultHeap = Heap(D3D12_HEAP_TYPE_DEFAULT);
    ComPtr<ID3D12Resource> depth, motion;
    if (!CheckHr(device.CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE,
            &depthDesc, D3D12_RESOURCE_STATE_DEPTH_WRITE, nullptr,
            IID_PPV_ARGS(depth.GetAddressOf())), "create test depth") ||
        !CheckHr(device.CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE,
            &motionDesc, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
            IID_PPV_ARGS(motion.GetAddressOf())), "create test motion"))
        return false;

    D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
    heapDesc.NumDescriptors = 1;
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    ComPtr<ID3D12DescriptorHeap> dsvHeap, rtvHeap;
    if (!CheckHr(device.CreateDescriptorHeap(&heapDesc,
            IID_PPV_ARGS(dsvHeap.GetAddressOf())), "create DSV heap"))
        return false;
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    if (!CheckHr(device.CreateDescriptorHeap(&heapDesc,
            IID_PPV_ARGS(rtvHeap.GetAddressOf())), "create RTV heap"))
        return false;

    const auto dsv = dsvHeap->GetCPUDescriptorHandleForHeapStart();
    const auto rtv = rtvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
    dsvDesc.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    device.CreateDepthStencilView(depth.Get(), &dsvDesc, dsv);
    device.CreateRenderTargetView(motion.Get(), nullptr, rtv);

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT rows = 0;
    UINT64 rowBytes = 0, totalBytes = 0;
    device.GetCopyableFootprints(&motionDesc, 0, 1, 0,
        &footprint, &rows, &rowBytes, &totalBytes);
    if (rows != motionDesc.Height || rowBytes != motionDesc.Width * 4 ||
        !totalBytes || totalBytes == UINT64_MAX) {
        std::printf("FAIL: unexpected motion readback footprint\n");
        return false;
    }

    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = totalBytes;
    buffer.Height = 1;
    buffer.DepthOrArraySize = 1;
    buffer.MipLevels = 1;
    buffer.SampleDesc.Count = 1;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    const auto readbackHeap = Heap(D3D12_HEAP_TYPE_READBACK);
    ComPtr<ID3D12Resource> readback;
    if (!CheckHr(device.CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE,
            &buffer, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
            IID_PPV_ARGS(readback.GetAddressOf())), "create readback buffer"))
        return false;

    // Depth/stencil has distinct copy planes. Read plane 0 only, which
    // contains 32-bit floating-point depth, not interleaved stencil data.
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT depthFootprint{};
    UINT depthRows = 0;
    UINT64 depthRowBytes = 0, depthTotalBytes = 0;
    device.GetCopyableFootprints(&depthDesc, 0, 1, 0,
        &depthFootprint, &depthRows, &depthRowBytes, &depthTotalBytes);
    if (depthRows != depthDesc.Height || depthRowBytes != depthDesc.Width * sizeof(float) ||
        !depthTotalBytes || depthTotalBytes == UINT64_MAX ||
        (depthFootprint.Footprint.Format != DXGI_FORMAT_R32_TYPELESS &&
         depthFootprint.Footprint.Format != DXGI_FORMAT_R32_FLOAT)) {
        std::printf("FAIL: unexpected depth readback footprint (format %u, row bytes %llu)\n",
            static_cast<unsigned>(depthFootprint.Footprint.Format),
            static_cast<unsigned long long>(depthRowBytes));
        return false;
    }
    buffer.Width = depthTotalBytes;
    ComPtr<ID3D12Resource> depthReadback;
    if (!CheckHr(device.CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE,
            &buffer, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
            IID_PPV_ARGS(depthReadback.GetAddressOf())), "create depth readback buffer"))
        return false;

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    if (!CheckHr(device.CreateCommandQueue(&queueDesc,
            IID_PPV_ARGS(queue.GetAddressOf())), "create test queue") ||
        !CheckHr(device.CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(allocator.GetAddressOf())), "create allocator") ||
        !CheckHr(device.CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
            allocator.Get(), nullptr, IID_PPV_ARGS(list.GetAddressOf())), "create list") ||
        !CheckHr(device.CreateFence(0, D3D12_FENCE_FLAG_NONE,
            IID_PPV_ARGS(fence.GetAddressOf())), "create fence"))
        return false;

    const float zero[4]{};
    constexpr float expectedDepth = 0.625f; // exactly representable, nontrivial value
    list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL,
        expectedDepth, 0, 0, nullptr);
    list->ClearRenderTargetView(rtv, zero, 0, nullptr);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = motion.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1, &barrier);

    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = motion.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;
    dst.pResource = readback.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = footprint;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    // Copy the complete depth plane, leaving the stencil plane unexamined.
    barrier.Transition.pResource = depth.Get();
    barrier.Transition.Subresource = 0;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1, &barrier);
    src.pResource = depth.Get();
    dst.pResource = depthReadback.Get();
    dst.PlacedFootprint = depthFootprint;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

    if (!CheckHr(list->Close(), "close clear/copy list"))
        return false;

    ID3D12CommandList* lists[] = {list.Get()};
    queue->ExecuteCommandLists(1, lists);
    if (!CheckHr(queue->Signal(fence.Get(), 1), "signal test fence"))
        return false;
    // Null event requests a synchronous wait; valid only for this standalone test.
    if (!CheckHr(fence->SetEventOnCompletion(1, nullptr), "wait for test fence") ||
        !CheckHr(device.GetDeviceRemovedReason(), "device after completion"))
        return false;
    if (fence->GetCompletedValue() != 1) {
        std::printf("FAIL: unexpected fence completion value\n");
        return false;
    }
    std::printf("PASS: standalone clear and copy commands completed\n");

    void* mapped = nullptr;
    const D3D12_RANGE readRange{0, static_cast<SIZE_T>(totalBytes)};
    if (!CheckHr(readback->Map(0, &readRange, &mapped), "map motion readback"))
        return false;
    const auto* bytes = static_cast<const unsigned char*>(mapped);
    bool allZero = true;
    for (UINT y = 0; y < rows && allZero; ++y) {
        const auto* row = bytes + footprint.Offset +
            static_cast<UINT64>(y) * footprint.Footprint.RowPitch;
        for (UINT64 x = 0; x < rowBytes; ++x) {
            if (row[x] != 0) {
                allZero = false;
                break;
            }
        }
    }
    const D3D12_RANGE written{0, 0};
    readback->Unmap(0, &written);
    std::printf("%s: every motion texel is zero\n", allZero ? "PASS" : "FAIL");
    mapped = nullptr;
    const D3D12_RANGE depthReadRange{0, static_cast<SIZE_T>(depthTotalBytes)};
    if (!CheckHr(depthReadback->Map(0, &depthReadRange, &mapped), "map depth readback"))
        return false;
    const auto* depthBytes = static_cast<const unsigned char*>(mapped);
    bool allDepthMatches = true;
    for (UINT y = 0; y < depthRows && allDepthMatches; ++y) {
        const auto* row = depthBytes + depthFootprint.Offset +
            static_cast<UINT64>(y) * depthFootprint.Footprint.RowPitch;
        for (UINT64 x = 0; x < depthRowBytes; x += sizeof(float)) {
            float value = 0.0f;
            std::memcpy(&value, row + x, sizeof(value));
            if (value != expectedDepth) {
                std::printf("FAIL: depth mismatch at (%llu, %u): %.9g\n",
                    static_cast<unsigned long long>(x / sizeof(float)), y,
                    static_cast<double>(value));
                allDepthMatches = false;
                break;
            }
        }
    }
    depthReadback->Unmap(0, &written);
    std::printf("%s: every depth texel matches clear value\n",
        allDepthMatches ? "PASS" : "FAIL");
    return allZero && allDepthMatches;
}
