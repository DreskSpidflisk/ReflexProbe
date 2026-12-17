# Standalone D3D12 input-storage experiment

This directory contains an independent test project in the ReflexProbe
solution, with no dependencies on either ordinary probe project. It is
excluded from the default solution build and is independently removable.

**Role after the .98 merge:** This is a retained historical resource-validation
harness, not a dependency of the supported Synthetic FG feature or a test of
the active module itself. It can reproduce the standalone D3D12 allocation,
clear and readback baseline without a game or NVIDIA FG. Passing it does not
establish game compatibility or validate changes to the active implementation.
Its long-term repository placement remains open for discussion.

The component validates a narrow pair of texture descriptions, allocates
private storage and owns one depth-stencil view and one render-target view.
The owning application supplies the device and direct command list.
Recording a clear returns both textures to COMMON; the caller owns
submission, completion and resource lifetime. Allocation alone does not
initialize the textures. The initial format pair is not a universal
DLSS FG requirement.

## Local test

Open `Projects/MSVC/ReflexProbe/ReflexProbe.sln`, select Debug x64 or Release x64, and explicitly build
`SyntheticFgD3D12Test` in Solution Explorer. It is excluded from the default
solution build and has no project references. Set it as the startup project
to run or debug it, or run `bin\\x64\\<Configuration>\\SyntheticFgD3D12Test.exe`
from the repository root.

Alternatively:

From an x64 Native Tools Command Prompt for Visual Studio 2022, in this
directory:

```bat
cl /nologo /std:c++17 /EHsc /W4 /WX PrivateInputStorage.cpp StorageTest.cpp TextureClearTest.cpp /Fe:StorageTest.exe /link d3d12.lib dxgi.lib
StorageTest.exe
```

By default the test creates its own D3D12 WARP device. Pass `--hardware`
to use the first non-software DXGI adapter that supports D3D12. The
selected adapter name and PCI vendor/device IDs are printed. There is no
silent fallback to WARP when hardware mode is requested. This remains a
standalone application-owned device and does not test NVIDIA FG.

The test checks descriptor rejection, successful allocation, and unchanged
output on invalid requests. It requires a Windows SDK and D3D12 support. WARP tests
ordinary D3D12 storage semantics only; this is not an NVIDIA FG test.
The allocation test alone does not establish initialized contents or safe GPU consumption.
The test now clears and reads back the same pair allocated by the storage
component, at 1280 x 720. It verifies both planes of interest (motion and
depth, not stencil), and waits on its own fence. The consolidated code
passed the Windows WARP and RTX 5090 runs documented below. See the [planar depth/stencil specification](https://github.com/microsoft/DirectX-Specs/blob/master/d3d/PlanarDepthStencilDDISpec.md)
and Microsoft Learn
[resource states](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_resource_states)
and [CopyTextureRegion](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-copytextureregion).

## Recorded allocation baseline

December 11, 2026 — user built Debug x64 at `563fa30` and ran
SyntheticFgD3D12Test.exe on Windows. All fourteen checks reported PASS;
process 13896 exited with code 0. This verifies descriptor rejection,
WARP allocation, and preservation of occupied storage in that build.
It does not verify texture contents, GPU completion or NVIDIA FG.

The separate test project is listed in the solution; normal probe builds
remain unchanged.

## Recorded clear and motion readback baseline

December 11, 2026 — Debug x64 at `f3cdfe3`, process 16848, exited
with code 0. All sixteen checks passed, including standalone command
completion and every motion texel reading as zero. Depth contents were
not independently checked in this run. This is a WARP graphics test,
not a Streamline or game compatibility test.

## Recorded depth readback baseline

December 11, 2026 — Debug x64 at `11f6b27`, process 17512, exited
with code 0. All seventeen checks passed, including complete motion
and depth-plane readback. Every depth texel matched 0.625f. Stencil
contents were not independently checked. Subsequent test builds print
the compiler date and time of the main translation unit at startup.

## Recorded consolidated resource baseline

December 11, 2026 — Debug x64 at `c6e73fd`, build timestamp
Dec 11 2026 04:27:47, process 15724, exit code 0. All eighteen checks
passed. The same 1280 x 720 resource pair was allocated, cleared and read
back; both the depth value (0.625f) and all-zero motion values matched.
The descriptor heaps were allocated and occupied storage was preserved.
This verifies the standalone WARP path, not NVIDIA FG or third-party integration.

## Recorded hardware baseline

December 11, 2026 — Debug x64 at `fd29de4`, build timestamp
Dec 11 2026 04:43:47, explicit `--hardware` mode. Selected adapter:
NVIDIA GeForce RTX 5090 (vendor 0x10DE, device 0x2B85).
All eighteen checks reported PASS. The supplied console transcript ends
with successful depth readback; an explicit process exit code was not
included. Allocation, clear, fence completion and readback are now
empirically established on WARP and on the NVIDIA hardware in the
standalone application. This concludes initial standalone validation.
No native FG, Streamline or third-party game integration was tested.
