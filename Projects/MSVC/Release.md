# Local Windows release packaging

The maintainer builds, tests, tags and publishes releases. The packaging
helper does not invoke MSBuild, CMake, GitHub, or publish anything.

## Before packaging

- Pull the final release source on `main`. Ensure the release version is set
  in `Common/Version.h` (already 1.3.0 for this release), and the pinned FLTK
  source ZIP and all release source changes are committed and pushed.
  The script requires no uncommitted changes to tracked files; unrelated
  untracked files do not prevent packaging.
- Build **Release x64** in both checked-in Visual Studio solutions, after
  the final source changes. Confirm Remote Support is **Yes** in the
  Controller project.
- Confirm that the Controller requests administrator elevation when opened
  from non-elevated Windows Explorer and starts with Remote initially off.
  Confirm that the Windows Remote client launches without elevation and can
  connect to the Controller with appropriate remote permissions.
- Spot-check Launch or Watch + Inject, live settings, the log and FG Inputs
  views in both applications. Check compact and detailed FG Inputs at the
  minimum window size, and verify the diagnostic remains independent of
  Bootstrap Only. Record only validation actually performed.
- Check `dumpbin /dependents bin\x64\Release\ReflexProbeRemote.exe`:
  the Windows client should not require a separate FLTK or MSVC runtime DLL.
  Controller/DLL retain their existing VC++ Redistributable requirement.

## Package

From a PowerShell session at the repository root, after building and testing:

```powershell
.\Projects\MSVC\PackageRelease.ps1 -BuildEnvironment "Visual Studio 2022 17.5.1, MSVC v143, Streamline SDK 2.14.1, FLTK 1.4.5 (static)" -Validation "YOUR ACTUAL FINAL RELEASE CHECKS"
```

The build environment above is the example from the previous release; adjust
it if needed and replace the validation text with the checks actually
performed. Omitting either parameter records that it was not supplied.

The helper checks the product version embedded in all three binaries, the
committed source revision and the pinned source archive hash. It records
the source revision at packaging and binary hashes; it cannot prove that a
binary was built from that revision.

The script writes to the ignored `dist/v1.3.0/` directory:

- `ReflexProbe-v1.3.0-x64.zip`
- `ReflexProbeRemote-v1.3.0-windows-x64.zip`
- `SHA256SUMS.txt`

Each archive has its own `BUILD-INFO.txt` (including binary SHA-256 hashes),
project license, AI disclosure and third-party notices; the Remote archive
also includes FLTK's original COPYING file. The checksum file contains the
archive hashes. No manual hashing or ZIP creation is needed.
Rerunning replaces the two same-version ZIP files and checksum list.

## Tag and publish

After validating the archives, create the
[GitHub release](https://github.com/DreskSpidflisk/ReflexProbe/releases/new).
The tag must identify the committed source revision printed by the package
helper. If the remote `main` has not changed since the package was built,
select it as the target; otherwise select the packaged revision.

For this release, create a new tag named `1.3.0`, following the naming used
by the published `1.2.0` release. Set the release title to
**ReflexProbe v1.3.0**, paste the
[v1.3.0 release notes](../../docs/releases/v1.3.0.md), and attach the three
files listed above. Publish when ready. GitHub can create the tag as part
of publishing; a separate local tag command is not required.

Do not include Linux binaries in this release.
