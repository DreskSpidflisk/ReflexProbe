# Local Windows release packaging

The maintainer builds, tests, tags and publishes releases. The packaging
helper does not invoke MSBuild, CMake, GitHub, or publish anything.

## Before packaging

- Ensure the release version is set in `Common/Version.h`. Commit and
  push the pinned FLTK ZIP in `ThirdParty/FLTK/` as well as all release
  source changes. The script requires no uncommitted changes to tracked
  files; unrelated untracked files do not prevent packaging.
- Build **Release x64** in both checked-in Visual Studio solutions, after
  the final source changes. Confirm Remote Support is **Yes** in the
  controller project.
- Confirm that the Controller requests administrator elevation when opened
  from non-elevated Windows Explorer and starts with Remote initially off.
  Confirm that the Windows Remote client launches without elevation and can
  connect to the Controller with appropriate remote permissions. Verify the
  intended settings behavior.
- Check `dumpbin /dependents bin\x64\Release\ReflexProbeRemote.exe`:
  the Windows client should not require a separate FLTK or MSVC runtime DLL.
  Controller/DLL retain their existing VC++ Redistributable requirement.

## Package

From a PowerShell session at the repository root:

```powershell
.\Projects\MSVC\PackageRelease.ps1 -BuildEnvironment "YOUR ACTUAL MSVC/SDK/FLTK BUILD ENVIRONMENT" -Validation "YOUR FINAL RELEASE CHECKS"
```

Pass actual build details and test results; omitting these parameters records
that they were not supplied. The helper checks the product version embedded
in all three binaries, the committed source revision, and the pinned source
archive hash. It records the source revision at packaging and binary hashes;
it cannot prove that a binary was built from that revision.

The script writes to the ignored `dist/v<version>/` directory. Each archive
has its own `BUILD-INFO.txt`, project license, AI disclosure and third-party
notices; the Remote archive also includes FLTK's original COPYING file.
Rerunning replaces the two same-version ZIP files and checksum list.

## Tag and publish

After validating the archives, tag the exact committed source revision
reported by the packaging helper (example below for v1.2.0). Confirm the
current HEAD matches the reported revision and the tag does not already
exist first.

```cmd
git rev-parse HEAD
git tag -a v1.2.0 -m "ReflexProbe v1.2.0" HEAD
git push origin v1.2.0
```

Create a GitHub release for that tag, paste the
[v1.2.0 release notes](../../docs/releases/v1.2.0.md), and attach both ZIP
files plus `SHA256SUMS.txt`. Do not include Linux binaries in this release.
