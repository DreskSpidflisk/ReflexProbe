#pragma once
#include <windows.h>
#include <d3d12.h>
#include <sl.h>

// Common private texture allocation, independent of engine or game.
namespace FgPrivateTextures {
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
struct LockScope {
    SRWLOCK* lock;
    ~LockScope() { ReleaseSRWLockExclusive(lock); }
};

DXGI_FORMAT DepthViewFormat(const D3D12_RESOURCE_DESC& desc, bool allowPacked = false);
bool DepthUploadPattern(DXGI_FORMAT format, uint32_t& bits, UINT& bytes);
HRESULT Initialize(ID3D12Device* device, D3D12_RESOURCE_DESC desc,
    TextureSlot& slot, bool depth, bool allowPacked = false);
}
