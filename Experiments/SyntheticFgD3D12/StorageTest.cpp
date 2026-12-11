#include "PrivateInputStorage.h"
#include "TextureClearTest.h"
#include <dxgi1_4.h>
#include <cstdio>

using namespace SyntheticFgD3D12;
using Microsoft::WRL::ComPtr;

static D3D12_RESOURCE_DESC Texture(DXGI_FORMAT format)
{
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = 1280;
    desc.Height = 720;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    return desc;
}

static bool Check(bool condition, const char* description)
{
    std::printf("%s: %s\n", condition ? "PASS" : "FAIL", description);
    return condition;
}

int main()
{
    std::printf("SyntheticFgD3D12Test build: %s %s\n", __DATE__, __TIME__);

    const auto depth = Texture(DXGI_FORMAT_R32G8X24_TYPELESS);
    const auto motion = Texture(DXGI_FORMAT_R16G16_FLOAT);
    bool ok = Check(CompatibleInputDescriptions(depth, motion), "reference descriptions");
    auto bad = motion;
    bad.Width += 1;
    ok &= Check(!CompatibleInputDescriptions(depth, bad), "mismatched dimensions");
    bad = motion;
    bad.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    ok &= Check(!CompatibleInputDescriptions(depth, bad), "unrelated color format");
    bad = motion;
    bad.DepthOrArraySize = 2;
    ok &= Check(!CompatibleInputDescriptions(depth, bad), "texture array");
    bad = motion;
    bad.MipLevels = 2;
    ok &= Check(!CompatibleInputDescriptions(depth, bad), "multiple mip levels");
    bad = motion;
    bad.SampleDesc.Count = 2;
    ok &= Check(!CompatibleInputDescriptions(depth, bad), "multisampling");
    bad = motion;
    bad.Width = 0;
    ok &= Check(!CompatibleInputDescriptions(depth, bad), "zero extent");
    bad = depth;
    bad.Format = DXGI_FORMAT_R32_FLOAT;
    ok &= Check(!CompatibleInputDescriptions(bad, motion), "unsupported depth format");
    if (!ok)
        return 1;

    ComPtr<IDXGIFactory4> factory;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(hr)) {
        std::printf("DXGI factory failed: 0x%08lX\n", static_cast<unsigned long>(hr));
        return 1;
    }
    ComPtr<IDXGIAdapter> adapter;
    hr = factory->EnumWarpAdapter(IID_PPV_ARGS(adapter.GetAddressOf()));
    if (FAILED(hr)) {
        std::printf("WARP adapter failed: 0x%08lX\n", static_cast<unsigned long>(hr));
        return 1;
    }
    ComPtr<ID3D12Device> device;
    hr = D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
        IID_PPV_ARGS(device.GetAddressOf()));
    if (FAILED(hr)) {
        std::printf("D3D12 device failed: 0x%08lX\n", static_cast<unsigned long>(hr));
        return 1;
    }

    PrivateInputStorage storage;
    bad = motion;
    bad.Height += 1;
    hr = CreatePrivateInputStorage(*device.Get(), depth, bad, storage);
    ok &= Check(hr == E_INVALIDARG && !storage.depth.Get() && !storage.motion.Get(),
        "invalid descriptions leave empty output");
    hr = CreatePrivateInputStorage(*device.Get(), depth, motion, storage);
    if (FAILED(hr)) {
        std::printf("Allocation failed: 0x%08lX\n", static_cast<unsigned long>(hr));
        return 1;
    }
    if (!Check(storage.depth.Get() && storage.motion.Get(), "complete pair allocated"))
        return 1;

    const auto actualDepth = storage.depth->GetDesc();
    const auto actualMotion = storage.motion->GetDesc();
    ok &= Check(CompatibleInputDescriptions(actualDepth, actualMotion), "allocated descriptions");
    ok &= Check(actualDepth.Width == depth.Width && actualDepth.Height == depth.Height,
        "requested extent preserved");
    ok &= Check(storage.depth.Get() != storage.motion.Get(), "distinct allocations");
    ID3D12Resource* oldDepth = storage.depth.Get();
    ID3D12Resource* oldMotion = storage.motion.Get();
    hr = CreatePrivateInputStorage(*device.Get(), depth, motion, storage);
    ok &= Check(hr == E_INVALIDARG && storage.depth.Get() == oldDepth &&
        storage.motion.Get() == oldMotion, "occupied storage is not replaced");

    ok &= Check(storage.depthViews.Get() && storage.motionViews.Get(),
        "private clear views allocated");
    ok &= RunTextureClearTest(*device.Get(), storage);

    return ok ? 0 : 1;
}
