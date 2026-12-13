#pragma once

#include <stdint.h>
#include <stddef.h>

namespace ReflexProbeProtocol {

// Existing IPC identities; preserve their order. Names are defined once.
enum WrappedFunction : uint32_t {
    WrappedGetProcAddress,
    WrappedFeatureResolver,
    WrappedLegacyResolver,
    WrappedLegacyConstants,
    WrappedLegacyFeatureConstants,
    WrappedNvapiResolver,
    WrappedNvapiSetSleep,
    WrappedNvapiSleep,
    WrappedReflexSet,
    WrappedReflexSleep,
    WrappedFgSet,
    WrappedFgGet,
    WrappedSrSet,
    WrappedInputConstants,
    WrappedInputTag,
    WrappedInputFrameTag,
    WrappedInputToken,
    WrappedInputLoaded,
    WrappedFactory0,
    WrappedFactory1,
    WrappedFactory2,
    WrappedD3D11Create,
    WrappedCreateChain,
    WrappedCreateHwnd,
    WrappedCreateCore,
    WrappedCreateComposition,
    WrappedPresent,
    WrappedPresent1,
    WrappedResize,
    WrappedResize1,
    WrappedFunctionCount
};

#define RPR_WRAPPED_NAMES(X) \
    X("GetProcAddress") \
    X("slGetFeatureFunction") \
    X("slGetPluginFunction") \
    X("sl.reflex.dll!slSetConstants (SL1)") \
    X("slSetFeatureConstants") \
    X("nvapi_QueryInterface") \
    X("NvAPI_D3D_SetSleepMode") \
    X("NvAPI_D3D_Sleep") \
    X("slReflexSetOptions") \
    X("slReflexSleep") \
    X("slDLSSGSetOptions") \
    X("slDLSSGGetState") \
    X("slDLSSSetOptions") \
    X("slSetConstants") \
    X("slSetTag") \
    X("slSetTagForFrame") \
    X("slGetNewFrameToken") \
    X("slSetFeatureLoaded") \
    X("CreateDXGIFactory") \
    X("CreateDXGIFactory1") \
    X("CreateDXGIFactory2") \
    X("D3D11CreateDeviceAndSwapChain") \
    X("IDXGIFactory::CreateSwapChain") \
    X("IDXGIFactory2::CreateSwapChainForHwnd") \
    X("IDXGIFactory2::CreateSwapChainForCoreWindow") \
    X("IDXGIFactory2::CreateSwapChainForComposition") \
    X("IDXGISwapChain::Present") \
    X("IDXGISwapChain1::Present1") \
    X("IDXGISwapChain::ResizeBuffers") \
    X("IDXGISwapChain3::ResizeBuffers1")
#define RPR_WRAPPED_WIDE(value) L##value,
inline constexpr const wchar_t* kWrappedFunctionNames[] = {
    RPR_WRAPPED_NAMES(RPR_WRAPPED_WIDE)
};
#undef RPR_WRAPPED_WIDE
#define RPR_WRAPPED_NARROW(value) value,
inline constexpr const char* kWrappedFunctionNamesUtf8[] = {
    RPR_WRAPPED_NAMES(RPR_WRAPPED_NARROW)
};
#undef RPR_WRAPPED_NARROW
#undef RPR_WRAPPED_NAMES
static_assert(sizeof(kWrappedFunctionNames) / sizeof(kWrappedFunctionNames[0]) == WrappedFunctionCount);
static_assert(sizeof(kWrappedFunctionNamesUtf8) / sizeof(kWrappedFunctionNamesUtf8[0]) == WrappedFunctionCount);
static_assert(WrappedFunctionCount <= 32);

} // namespace ReflexProbeProtocol
