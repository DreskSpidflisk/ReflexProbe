# Standalone D3D12 input-storage experiment

This directory is intentionally outside both ReflexProbe Visual Studio
projects. It owns no process acquisition, interception, Streamline calls,
or live configuration. It is independently removable.

The initial component validates a narrow pair of texture descriptions and
allocates private, uninitialized storage on an application-provided
D3D12 device. It does not fill either texture, create views, perform GPU
synchronization, or generate frames. The chosen format pair is the
historically observed DS2 pair, not a universal DLSS FG requirement.

## Local test

Open `ReflexProbe.sln`, select Debug x64 or Release x64, and explicitly build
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

The test creates its own D3D12 WARP device, not a game device, and checks
descriptor rejection, successful allocation, and unchanged output on
invalid requests. It requires a Windows SDK and D3D12 support. WARP tests
ordinary D3D12 storage semantics only; this is not an NVIDIA FG test.
The allocation test alone does not establish initialized contents or safe GPU consumption.
A separate test-only clear experiment creates its own depth/RTV-capable textures,
records clear and copy commands, waits for its own fence, and checks all motion
texels via readback. The original clear test passed as recorded below. The next
revision also reads the complete depth plane and checks each float against a
nontrivial exactly representable clear value (0.625). The stencil plane is not
read back. The storage component remains unchanged. Depth readback passed the
Windows test recorded below. See the [planar depth/stencil specification](https://github.com/microsoft/DirectX-Specs/blob/master/d3d/PlanarDepthStencilDDISpec.md)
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
contents were not independently checked. The next test build prints
the compiler date and time of its main translation unit at startup.
