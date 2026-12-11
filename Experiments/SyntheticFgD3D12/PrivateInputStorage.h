#pragma once

#include <d3d12.h>
#include <wrl/client.h>

namespace SyntheticFgD3D12 {

// Narrow graphics-only storage. No native-handle interpretation, process
// acquisition, API interception, Streamline submission or policy ownership.
struct PrivateInputStorage {
    Microsoft::WRL::ComPtr<ID3D12Resource> depth;
    Microsoft::WRL::ComPtr<ID3D12Resource> motion;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> depthViews;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> motionViews;
};

// Initial reference formats only: single-sample, single-mip 2D textures.
// The descriptors must come from the application owning the graphics device.
bool CompatibleInputDescriptions(const D3D12_RESOURCE_DESC& depth,
    const D3D12_RESOURCE_DESC& motion) noexcept;

// Allocate a fresh, uninitialized pair on an explicitly supplied device.
// No GPU commands are recorded; successful allocation is not readiness.
// On failure, output remains unchanged. Call only with an empty output.
HRESULT CreatePrivateInputStorage(ID3D12Device& device,
    const D3D12_RESOURCE_DESC& depth, const D3D12_RESOURCE_DESC& motion,
    PrivateInputStorage& output) noexcept;

// Record a clear of the pair allocated above on the owning application's
// open direct command list, created on the same device. Both textures must
// be in COMMON before this call; both return to COMMON afterward.
// Caller retains storage and command objects until GPU completion.
// Recording alone does not establish that the clear has executed.
HRESULT RecordInputClear(ID3D12GraphicsCommandList& list,
    const PrivateInputStorage& storage, float depthValue) noexcept;

} // namespace SyntheticFgD3D12
