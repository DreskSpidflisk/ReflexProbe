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
    const D3D12_RESOURCE_DESC& source, ID3D12Resource** output) noexcept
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
    // Storage only; no inherited render-target, depth-stencil or UAV flags.
    desc.Flags = D3D12_RESOURCE_FLAG_NONE;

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
    if (output.depth.Get() || output.motion.Get())
        return E_INVALIDARG;
    if (!CompatibleInputDescriptions(depth, motion))
        return E_INVALIDARG;

    PrivateInputStorage pending;
    HRESULT hr = AllocateTexture(device, depth, pending.depth.GetAddressOf());
    if (FAILED(hr))
        return hr;
    hr = AllocateTexture(device, motion, pending.motion.GetAddressOf());
    if (FAILED(hr))
        return hr;

    output.depth.Swap(pending.depth);
    output.motion.Swap(pending.motion);
    return S_OK;
}

} // namespace SyntheticFgD3D12
