#include "PrivateInputStorage.h"

namespace SyntheticFgD3D12 {

static bool IsSingleTexture(const D3D12_RESOURCE_DESC& desc) noexcept
{
    return desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
        desc.Width != 0 && desc.Width <= D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION &&
        desc.Height != 0 && desc.Height <= D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION &&
        desc.DepthOrArraySize == 1 && desc.MipLevels == 1 &&
        desc.SampleDesc.Count == 1 && desc.SampleDesc.Quality == 0 &&
        desc.Layout == D3D12_TEXTURE_LAYOUT_UNKNOWN;
}

bool CompatibleInputDescriptions(const D3D12_RESOURCE_DESC& depth,
    const D3D12_RESOURCE_DESC& motion) noexcept
{
    return IsSingleTexture(depth) && IsSingleTexture(motion) &&
        depth.Format == DXGI_FORMAT_R32G8X24_TYPELESS &&
        motion.Format == DXGI_FORMAT_R16G16_FLOAT &&
        depth.Width == motion.Width && depth.Height == motion.Height;
}

static HRESULT AllocateTexture(ID3D12Device& device,
    const D3D12_RESOURCE_DESC& source, D3D12_RESOURCE_FLAGS flags,
    ID3D12Resource** output) noexcept
{
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = source.Width;
    desc.Height = source.Height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = source.Format;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    // Only the flags needed for the two explicit clear operations.
    desc.Flags = flags;

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = 1;
    heap.VisibleNodeMask = 1;

    return device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
        &desc, D3D12_RESOURCE_STATE_COMMON, nullptr,
        IID_PPV_ARGS(output));
}

HRESULT CreatePrivateInputStorage(ID3D12Device& device,
    const D3D12_RESOURCE_DESC& depth, const D3D12_RESOURCE_DESC& motion,
    PrivateInputStorage& output) noexcept
{
    if (output.depth.Get() || output.motion.Get() ||
        output.depthViews.Get() || output.motionViews.Get())
        return E_INVALIDARG;
    if (!CompatibleInputDescriptions(depth, motion))
        return E_INVALIDARG;

    PrivateInputStorage pending;
    HRESULT hr = AllocateTexture(device, depth,
        D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, pending.depth.GetAddressOf());
    if (FAILED(hr))
        return hr;
    hr = AllocateTexture(device, motion,
        D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, pending.motion.GetAddressOf());
    if (FAILED(hr))
        return hr;

    D3D12_DESCRIPTOR_HEAP_DESC views{};
    views.NumDescriptors = 1;
    views.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    hr = device.CreateDescriptorHeap(&views, IID_PPV_ARGS(pending.depthViews.GetAddressOf()));
    if (FAILED(hr))
        return hr;
    views.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hr = device.CreateDescriptorHeap(&views, IID_PPV_ARGS(pending.motionViews.GetAddressOf()));
    if (FAILED(hr))
        return hr;

    D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
    dsv.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    device.CreateDepthStencilView(pending.depth.Get(), &dsv,
        pending.depthViews->GetCPUDescriptorHandleForHeapStart());
    device.CreateRenderTargetView(pending.motion.Get(), nullptr,
        pending.motionViews->GetCPUDescriptorHandleForHeapStart());

    output.depth.Swap(pending.depth);
    output.motion.Swap(pending.motion);
    output.depthViews.Swap(pending.depthViews);
    output.motionViews.Swap(pending.motionViews);
    return S_OK;
}

HRESULT RecordInputClear(ID3D12GraphicsCommandList& list,
    const PrivateInputStorage& storage, float depthValue) noexcept
{
    if (!storage.depth.Get() || !storage.motion.Get() ||
        !storage.depthViews.Get() || !storage.motionViews.Get() ||
        !(depthValue >= 0.0f && depthValue <= 1.0f) ||
        list.GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT)
        return E_INVALIDARG;

    D3D12_RESOURCE_BARRIER barriers[2]{};
    barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[0].Transition.pResource = storage.depth.Get();
    barriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
    barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    barriers[1] = barriers[0];
    barriers[1].Transition.pResource = storage.motion.Get();
    barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    list.ResourceBarrier(2, barriers);

    const float zero[4]{};
    list.ClearDepthStencilView(storage.depthViews->GetCPUDescriptorHandleForHeapStart(),
        D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, depthValue, 0, 0, nullptr);
    list.ClearRenderTargetView(storage.motionViews->GetCPUDescriptorHandleForHeapStart(),
        zero, 0, nullptr);

    for (auto& barrier : barriers) {
        barrier.Transition.StateBefore = barrier.Transition.StateAfter;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
    }
    list.ResourceBarrier(2, barriers);
    return S_OK;
}

} // namespace SyntheticFgD3D12
