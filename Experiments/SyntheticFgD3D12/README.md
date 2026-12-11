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
cl /nologo /std:c++17 /EHsc /W4 /WX PrivateInputStorage.cpp StorageTest.cpp /Fe:StorageTest.exe /link d3d12.lib dxgi.lib
StorageTest.exe
```

The test creates its own D3D12 WARP device, not a game device, and checks
descriptor rejection, successful allocation, and unchanged output on
invalid requests. It requires a Windows SDK and D3D12 support. WARP tests
ordinary D3D12 storage semantics only; this is not an NVIDIA FG test.
No command list or queue work occurs. Do not infer initialized contents
or safe GPU consumption from allocation success.

## Recorded allocation baseline

December 11, 2026 — user built Debug x64 at `563fa30` and ran
SyntheticFgD3D12Test.exe on Windows. All fourteen checks reported PASS;
process 13896 exited with code 0. This verifies descriptor rejection,
WARP allocation, and preservation of occupied storage in that build.
It does not verify texture contents, GPU completion or NVIDIA FG.

The separate test project is listed in the solution; normal probe builds
remain unchanged.
