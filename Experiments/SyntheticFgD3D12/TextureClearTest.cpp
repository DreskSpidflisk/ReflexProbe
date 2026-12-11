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

static D3D12_HEAP_PROPERTIES Heap(D3D12_HEAP_TYPE type)
{
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    heap.CreationNodeMask = 1;
    heap.VisibleNodeMask = 1;
    return heap;
}

bool RunTextureClearTest(ID3D12Device& device,
    const SyntheticFgD3D12::PrivateInputStorage& storage)
{
    ID3D12Resource* const depth = storage.depth.Get();
    ID3D12Resource* const motion = storage.motion.Get();
    if (!depth || !motion)
        return false;
    const auto depthDesc = depth->GetDesc();
    const auto motionDesc = motion->GetDesc();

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

    constexpr float expectedDepth = 0.625f;
    if (!CheckHr(SyntheticFgD3D12::RecordInputClear(*list.Get(), storage, expectedDepth),
            "record initial clear"))
        return false;
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = motion;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1, &barrier);

    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = motion;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;
    dst.pResource = readback.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = footprint;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    // Copy the complete depth plane, leaving the stencil plane unexamined.
    barrier.Transition.pResource = depth;
    barrier.Transition.Subresource = 0;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1, &barrier);
    src.pResource = depth;
    dst.pResource = depthReadback.Get();
    dst.PlacedFootprint = depthFootprint;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

    // Restore both copied subresources to their original COMMON state.
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
    list->ResourceBarrier(1, &barrier);
    barrier.Transition.pResource = motion;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    list->ResourceBarrier(1, &barrier);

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
