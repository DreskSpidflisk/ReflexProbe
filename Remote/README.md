# ReflexProbe Remote

ReflexProbe Remote (RPR) is the optional native companion to the Windows
ReflexProbe controller. It implements observation and authorized configuration
control using an independent Remote protocol. Release v1.2.0 uses v4;
v1.3.0 uses v6 / IPC 33; v1.4.0 uses v11 / IPC 38. This development branch uses v13 / IPC 40.
Update the Controller, injected DLL and Remote together.

The Windows controller and native Linux FLTK client have been built and
tested together by the maintainer, including extended gameplay and live
configuration edits. The Windows x64 MSVC client has also been built and
connected to the controller with read-write permission, displaying the
initial idle snapshot and settings. Starting with v1.2.0, a separate prebuilt
Windows x64 client is available through the [release downloads](https://github.com/DreskSpidflisk/ReflexProbe/releases).
The Linux client remains available from source.
See [Development.md](Development.md) for the historical checkpoints and
remaining validation.

Current capabilities:

- FG Input Status acquisition-time checkbox synchronized like other settings.
  Open the FG Inputs tab for live game/effective observations and declared
  lifetimes, or use `inspect_state.py --fg-input-status` for structured JSON.

- Observe acquisition state, all four operational labels, controller
  configuration and the wrapped-function inventory.
- Distinguish settings locked by acquisition from settings unavailable
  because of configuration dependencies.
- Observe changes during Idle, Watching and Active states, including
  continued updates after a target exits.
- Observe from up to eight peers; independently approve, promote,
  demote or disconnect each in Remote Management.
- Edit available settings with read-write permission; changes use existing
  controller commit paths and synchronize to peers.
- Press Reflex or DLSS FG **Force Apply** when the Controller reports it ready
  (read-write only). This invokes the same experimental one-shot action
  as the local button, not a persistent setting.
- View newly emitted controller log text in the client's Log tab, with
  local history, text selection, zoom, Word Wrap, Follow and Clear.

The controller accepts configuration requests only from approved
read-write peers. Both access levels use the same native controls;
read-only peers can observe but cannot edit. Established connections now
exchange a periodic heartbeat. Live log transport is available to an
explicitly subscribing client; open the Log tab to opt in. FG Inputs has a
separate subscription activated when its tab is first opened. Cryptographic
authentication, encryption and automatic reconnection remain unimplemented. See [development architecture and validation](Development.md)
and [binary protocol v13](Protocol.md).

Override FG Mode mirrors the Controller's On (After Success), On (Always)
and Off choices. With effective Synthetic FG, Off is removed and the
checkbox is locked on. Force Off temporarily makes Auto-to-On and multiplier
controls unavailable without clearing their stored values. The Controller publishes the multiplier ceiling; 5X/6X remain visible but inactive when it is 4X, and stale higher-value requests are rejected.

## Controller build

Use the ordinary x64 Visual Studio build described in the
[main README](../README.md#requirements-and-building).
Debug and Release include remote support by default.
No FLTK dependency is added to the controller. Local IPv4 enumeration uses
Windows IP Helper (Iphlpapi.dll); no additional redistributable is required.

Listening is always off at startup. In Visual Studio, open the
**ReflexProbe** controller project's Properties, then **Configuration
Properties > ReflexProbe Features > Remote Support**. Set No to omit
Remote or Yes to include it, apply, and rebuild. The preference applies to both Debug and Release and is stored in the ignored
`Projects/MSVC/ReflexProbe/ReflexProbe.vcxproj.user` file, not the tracked project.
If updating from the old layout, copy the former ignored `Controller/ReflexProbe.vcxproj.user`
file to that location while Visual Studio is closed, or set the preference again.
The maintainer validated the property page, both build variants and a clean
tracked Git working tree on Visual Studio 2022 17.5.1 before the project
relocation. The maintainer subsequently built the relocated controller
with Remote enabled and used it with the native Windows client. The
relocated compile-out variant has not been separately reported.

For scripted builds, the equivalent command-line override remains
available in an x64 Developer Command Prompt:

```cmd
msbuild Projects\MSVC\ReflexProbe\ReflexProbe.sln /t:Rebuild /p:Configuration=Release /p:Platform=x64 /p:ReflexProbeRemote=false
```

Rebuild when switching the property because the output paths are shared.
Remote Management, its dialog resource, the listener translation unit
and remote-specific linker dependencies are excluded when disabled.
The source file stays visible in Solution Explorer.

## Native client build

Requirements: C++17, FLTK 1.4 and a suitable native toolchain. FLTK is built from a pinned source archive or supplied separately; the
project does not automatically extract or compile the dependency. The client does not require the Streamline SDK. Windows has
its own checked-in MSVC solution; CMake remains available for portable builds
(CMake 3.16 or newer), including Linux.

From the repository root, for a single-configuration CMake generator if FLTK
is already configured and discoverable:

```sh
cmake -S Remote -B build-rpr -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-rpr
ctest --test-dir build-rpr --output-on-failure
```

Set `FLTK_DIR` to the directory containing `FLTKConfig.cmake` if necessary.
The executable is `ReflexProbeRemote` on Linux and
`ReflexProbeRemote.exe` on Windows.

### Build the Windows x64 client with MSVC

The separate checked-in solution is
[Projects/MSVC/ReflexProbeRemote/ReflexProbeRemote.sln](../Projects/MSVC/ReflexProbeRemote/ReflexProbeRemote.sln).
It does not require the controller solution, the Streamline SDK or a
CMake-generated RPR project. The intended Windows build uses Visual Studio
2022, MSVC v143 and upstream FLTK 1.4.5, statically linked with the MSVC
runtime. The maintainer has successfully built and launched the Windows
client and connected to the controller with read-write approval.

**1. Extract the pinned source archive, then build and install FLTK once.**
The Windows and Linux builds use the same [FLTK source archive](../ThirdParty/FLTK/README.md).
Extract `ThirdParty/FLTK/fltk-1.4.5-source.zip` into `ThirdParty/FLTK/` without
renaming the top-level `fltk-release-1.4.5` folder. Preserve path capitalization.

Install Visual Studio's Desktop
development with C++ workload (MSVC v143 and a Windows SDK), Git and
CMake 3.21 or newer. From an x64 Native Tools Command Prompt for VS 2022
at the ReflexProbe repository root:

```cmd
cmake -S ThirdParty\FLTK\fltk-release-1.4.5 -B ThirdParty\FLTK\fltk-release-1.4.5\build-msvc-x64 ^
  -G "Visual Studio 17 2022" -A x64 ^
  -DCMAKE_INSTALL_PREFIX="%CD%\ThirdParty\FLTK\fltk-release-1.4.5\install-msvc-x64" ^
  -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_INCLUDEDIR=include ^
  -DFLTK_BUILD_SHARED_LIBS=OFF -DFLTK_MSVC_RUNTIME_DLL=OFF ^
  -DFLTK_BUILD_GL=OFF -DFLTK_BUILD_TEST=OFF -DFLTK_BUILD_EXAMPLES=OFF ^
  -DFLTK_BUILD_FLUID=OFF -DFLTK_BUILD_FORMS=OFF ^
  -DFLTK_OPTION_PRINT_SUPPORT=OFF -DFLTK_OPTION_SVG=OFF

cmake --build ThirdParty\FLTK\fltk-release-1.4.5\build-msvc-x64 --config Release
cmake --install ThirdParty\FLTK\fltk-release-1.4.5\build-msvc-x64 --config Release
```

If you also want a Debug RPR build, repeat the last two commands with
the Debug configuration. FLTK installs separate fltk.lib (Release) and
fltkd.lib (Debug) libraries in the same local prefix, with public and
generated headers under include. Use matching configurations and the
same x64 MSVC toolset; do not mix /MT and /MD builds. See
[FLTK's upstream CMake instructions](https://github.com/fltk/fltk/blob/release-1.4.5/README.CMake.txt).
Nothing needs to be installed system-wide.

**2. FLTK path.** By default the checked-in RPR project uses
`ThirdParty/FLTK/fltk-release-1.4.5/install-msvc-x64`, relative to the
repository root. The install commands above populate that location; no
machine-specific setup is required. Extracting the archive alone is not
enough because the project needs generated headers and compiled libraries.

For a custom installation, optionally create the ignored file
`Projects/MSVC/ReflexProbeRemote/ReflexProbeRemote.local.props` with the
absolute installation directory (containing `include` and `lib`):

```xml
<?xml version="1.0" encoding="utf-8"?>
<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <PropertyGroup>
    <RprFltkRoot>C:\Dev\fltk-1.4.5\install-msvc-x64</RprFltkRoot>
  </PropertyGroup>
</Project>
```

Alternatively, set the FLTK_ROOT environment variable to that directory
before starting Visual Studio. The local property sheet takes precedence, followed by `FLTK_ROOT`, then
the repository-relative default. Neither override modifies tracked files.

**3. Build RPR.** Open the checked-in ReflexProbeRemote.sln and build
Release x64 (or Debug x64 if the matching FLTK library was installed).
The executable is placed in `bin\x64\Release\ReflexProbeRemote.exe` at
the repository root. Its Windows file and product version resources use
`Common/Version.h`, the same product version as the controller and DLL. The solution compiles the same three client source
files as the portable CMake target, using /MT for Release and /MTd for
Debug. The MSVC project treats the selected FLTK include root as external
(`/external:I`, `/external:W0`) in both configurations; project code retains
`/W4`, including C4244. Command-line MSBuild defaults to Release x64 through the shared
`Projects/MSVC/Directory.Build.rsp`. Visual Studio remembers the active
configuration locally; select Release x64 in the IDE if necessary.
From the repository root:

```cmd
msbuild Projects\MSVC\ReflexProbeRemote\ReflexProbeRemote.sln /t:Build /p:Configuration=Release /p:Platform=x64
```

Before distribution, inspect the Release executable:

```cmd
dumpbin /dependents bin\x64\Release\ReflexProbeRemote.exe
```

Expected: Windows system DLL dependencies, but no FLTK DLL or separate
MSVC runtime DLL (such as VCRUNTIME140.dll or MSVCP140.dll). Verify the
actual dependencies rather than assuming they are absent. This setting
applies to RPR only; the separate controller and injected DLL retain
their existing runtime requirements. Test the client locally using a
matching controller, including approved read-only and read-write sessions.

The portable CMake project is unchanged; to build the client and its
tests using the Visual Studio generator instead of the checked-in native
solution, configure it against the FLTK build tree:

```cmd
cmake -S Remote -B build-rpr-msvc-x64 ^
  -G "Visual Studio 17 2022" -A x64 ^
  -DFLTK_DIR="%CD%\ThirdParty\FLTK\fltk-release-1.4.5\build-msvc-x64" ^
  "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>"
cmake --build build-rpr-msvc-x64 --config Release
ctest --test-dir build-rpr-msvc-x64 -C Release --output-on-failure
```

For distribution, retain the ReflexProbe license and the third-party
notices, including FLTK's upstream license file. The local
[release packaging helper](../Projects/MSVC/Release.md) prepares the
Windows client archive from a completed Release build. FLTK's [licensing exception](https://www.fltk.org/doc-1.4/intro.html)
permits static linking; use unmodified upstream source and include
relevant third-party notices with the binary archive.

### Reproduce the validated Linux X11 build

The maintainer's Linux build used GCC 15.2, CMake 4.2.3, Ninja,
and upstream FLTK 1.4.5 (tag `release-1.4.5`), on Ubuntu/Lubuntu 26.04 x86-64.
The distribution FLTK development package introduced unnecessary
Wayland-related development dependencies; the successful build used
a separate FLTK source tree with X11 enabled and Wayland disabled.

The commands below reproduce that configuration using the pinned archive
and new repository-local paths (the original test used a separate checkout).
They assume the compiler,
CMake, Ninja, X11 and relevant X11/font/image development libraries are
already present. A minimal fresh-system package list has not been
independently established. Do not interpret this as a complete package
installation recipe.

From the ReflexProbe repository root, extract the same pinned ZIP used
on Windows (skip extraction if the source is already present):

```sh
unzip ThirdParty/FLTK/fltk-1.4.5-source.zip -d ThirdParty/FLTK

cmake -S ThirdParty/FLTK/fltk-release-1.4.5 -B ThirdParty/FLTK/fltk-release-1.4.5/build-linux-x64 -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DFLTK_BACKEND_X11=ON -DFLTK_BACKEND_WAYLAND=OFF \
  -DFLTK_USE_PANGO=OFF -DFLTK_GRAPHICS_CAIRO=OFF \
  -DFLTK_BUILD_SHARED_LIBS=OFF -DFLTK_BUILD_GL=OFF \
  -DFLTK_BUILD_TEST=OFF -DFLTK_BUILD_EXAMPLES=OFF \
  -DFLTK_BUILD_FLUID=OFF -DFLTK_BUILD_FORMS=OFF \
  -DFLTK_OPTION_PRINT_SUPPORT=OFF -DFLTK_OPTION_SVG=OFF

cmake --build ThirdParty/FLTK/fltk-release-1.4.5/build-linux-x64

cmake -S Remote -B build-rpr-static -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DFLTK_DIR="$PWD/ThirdParty/FLTK/fltk-release-1.4.5/build-linux-x64" \
  -DCMAKE_EXE_LINKER_FLAGS="-static-libgcc -static-libstdc++"

cmake --build build-rpr-static
ctest --test-dir build-rpr-static --output-on-failure
ldd build-rpr-static/ReflexProbeRemote
./build-rpr-static/ReflexProbeRemote
```

No FLTK system installation is necessary. The FLTK build tree is used
directly. The original successful command also passed
`-DFLTK_USE_DBUS=OFF`, which was reported unused with the Wayland backend
excluded; it is deliberately omitted above.

The initial validated executable was about 1.4 MiB (before later UI
changes), with FLTK, libstdc++ and libgcc statically linked. It still
dynamically uses system X11, font/image libraries, libc and their
transitive dependencies. The observed dependency list had no Wayland,
D-Bus, Pango or Cairo. This is a single-file application for compatible
X11 systems, **not** a fully static executable or a guarantee of
compatibility with older glibc distributions. Check the actual final
binary's dependencies before distributing it.

Use fresh CMake build directories if migrating from the original sibling
checkout layout; existing CMake caches contain absolute paths.

For subsequent builds in the same checkout:

```sh
git pull --ff-only
cmake --build build-rpr-static
ctest --test-dir build-rpr-static --output-on-failure
```

### Tests without FLTK

```sh
cmake -S Remote -B build-rpr-core -G Ninja -DRPR_BUILD_GUI=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-rpr-core
ctest --test-dir build-rpr-core --output-on-failure
python3 Remote/inspect_state.py --self-test
```

The Python inspector uses only the standard library and is a development
diagnostic, not an application runtime dependency.

## Connect

RPR uses unencrypted TCP. Local approval is connection-specific
authorization, not cryptographic authentication; it does not protect
against interception or manipulation of network traffic. Network
security is the operator's responsibility.

1. Start the Windows Controller (which requires administrator privileges),
   approve the elevation prompt if shown, and open **Remote Management**.
   The native Remote client itself does not require elevation.
   Select an active local IPv4 address, enter one manually, or
   select loopback (127.0.0.1) or all IPv4 interfaces (0.0.0.0).
   If exactly one active non-loopback address is found, it is suggested;
   otherwise select an address explicitly. Enter a port (default 52191).
   The bind address must be assigned locally (or be the wildcard); the
   Controller accepts private and public IPv4 peers. Bind addresses are
   numeric, not hostnames.
2. Click **Start Listening**. Address and port are locked until stopped;
   the main window displays the listening state and peer count (approved
   + pending when applicable). No firewall rules are created by RPR.
3. Start a native client and enter the Controller's IPv4 address or DNS
   hostname (not 0.0.0.0), and its port in the separate field. Click
   **Connect**, or press Enter in either endpoint field. A hostname is
   resolved to the first usable IPv4 address once per connection attempt;
   name resolution may take time. Numeric addresses bypass DNS. IPv6-only
   destinations are not supported. For routed connections, configure
   any required firewall/routing/port forwarding yourself; restrict
   exposure to intended peers or use an encrypted tunnel.
4. Open **Remote Management** if it is not already open.
   Select the pending peer by its source endpoint and choose
   **Read-only** or **Read-write**. The first automatic loopback
   connection is read-only; subsequent loopback connections require
   approval while that automatic connection remains present.
5. The client receives its permission and current snapshot. Both
   permission levels display the same controls; editing requires read-write access.

The modeless management window may remain open during normal operation.
It is movable and initially fixed-size. Local permission actions
update the list immediately; connection events are detected on the
existing nominal 50 ms controller timer. Closing the window does not
change connections. Selecting an approved peer and choosing a different
permission changes its access without disconnecting.

The listener permits at most eight peers, including at most four pending
peers and one pending peer per source IPv4 address. Pending connections
expire 120 seconds after acceptance. Approved connections exchange a
heartbeat even while idle; stalled or unresponsive peers are disconnected. The limits bound application resources; they are not a general
network denial-of-service defense.

**Disconnect** in either interface ends that individual session.
**Stop Listening** disconnects all peers and closes the listener.
Acquisition and target termination do not inherently end any peer
connection. After disconnection the client retains the last snapshot
marked stale. Reconnect explicitly. Endpoint choices are session-only;
no settings file, registry persistence or service is introduced.

If the controller reports Winsock error 10049, verify that the configured
bind address belongs to the Windows machine, not to the client.
Remote protocol versions 1 through 12 are incompatible with this development branch (v13); use matching builds.

### Protocol inspection

On the same Windows machine as the controller, with the loopback
endpoint selected and listening:

```cmd
python Remote/inspect_state.py --self-test
python Remote/inspect_state.py
python Remote/inspect_state.py --live-log
```

The default destination is `127.0.0.1:52191`. To inspect a Controller
listening on a different address or port, specify its actual endpoint, for
example:

```cmd
python Remote/inspect_state.py --host 192.168.0.68 --port 52191 --fg-input-status
```

For non-loopback connections, approve the pending peer as read-only in
Remote Management. If the Controller binds all interfaces (`0.0.0.0`), use
an actual destination address (such as `127.0.0.1` on the same machine).

The inspector prints one JSON line per binary snapshot to stdout. It
responds to heartbeats and makes no setting edits. With `--live-log`,
it subscribes after the first snapshot and writes newly emitted UTF-8
text to stderr. Without that option it generates no log traffic.
The inspector reports the assigned access level; JSON is not the wire format.

## Read the interface

Operational state and configured policy are separate. An accepted or
forwarded request is not proof of actual generated output.

Two operational panes show Reflex/FG and Presentation/Synthetic FG
status. Acquisition state is displayed separately. Click **Functions
Wrapped** to inspect distinct reported function identities; it is not a
call count and the menu does not invoke any function.

The Configuration tab contains four panels arranged in two columns: Reflex,
Presentation (DXGI) and Controller (server) on the left, DLSS Frame
Generation on the right. The three probe panels use their enable checkboxes
as headings, outside the scrolling contents. Associated values follow their overrides.
Exclusive radio pairs use a single Off/On dropdown.

A missing prerequisite or acquisition lock disables the corresponding
widget, with `[unavailable]` or `[locked]` on its caption. Unknown
reasons are non-editable. A read-only or disconnected client cannot edit
any control. Changes are submitted individually, without a general Apply
button. At most one request is outstanding, with controls temporarily
disabled until the result arrives. The client displays confirmed state
rather than assuming an edit succeeded. Rejected changes show brief
non-modal feedback in the configuration heading. The controller
remains the authority for values and availability. The last accepted edit
wins, including edits from other peers or the local controller. Native
modal dialogs or open configuration dropdowns can temporarily reject edits.
An accepted configuration is not necessarily effective in the game until
the relevant game-side call occurs.

The Reflex and DLSS FG headings each have a **Force Apply** button that
mirrors independent Controller readiness. Both are disabled before
connection, for read-only peers, while a transaction is pending, or when
the Controller cannot replay the corresponding pending change.
Reflex supports modern Streamline and native NVAPI requests; FG supports
eligible modern Streamline requests. Neither action enables probing or
wraps additional functions. Accepted means the thread was started;
observe the operational labels, log and actual game output for the outcome.
The client does not reconstruct or send any game-side options.

For Custom FPS, typing preserves a local draft; Enter or focus loss
submits once, and Escape discards it. Incoming snapshots update the
other controls without overwriting a draft while the field remains
editable. Loss of permission, availability or connection cancels
the draft. Selecting another control immediately after submitting an
FPS edit may require another click while the request is outstanding.

Changed configuration rows become bold for 1.5 seconds, independently.
The initial snapshot is not highlighted; disconnection clears highlights.
Before the first snapshot, configuration controls are visible but disabled,
with unchecked checkboxes, blank values and no availability suffixes.
Connection instructions appear in the operational pane. No host defaults
are assumed; refresh choices arrive with the snapshot. On disconnect the
retained snapshot uses disabled controls, explicit stale headings and
last-known acquisition state. Inventory remains inspectable. A fresh snapshot restores normal
presentation without highlighting the baseline. An early connection closure
is reported as "Connection rejected or closed"; no specific rejection
reason is inferred. Operational telemetry is not highlighted. Drag the horizontal splitter
to adjust operational height within its limits. Each configuration panel
scrolls independently when necessary. Window sizing uses font metrics
and visible row counts, with ordinary text alignment retained. The initial
screen-fitted height is the minimum; the window can still be made taller.
The minimum width also accommodates the Reflex heading and action.

### Live log

The **Log** tab shows newly emitted controller text from the time this
connection subscribes. The connection controls and operational state
remain visible. Both read-only and read-write peers can view the log.

A connection that stays on Configuration never subscribes. Visiting Log
during a connection (or connecting with Log selected) opts in when the
connection is approved and its first snapshot has arrived. Once
subscribed, text continues to accumulate even when Configuration is
selected. Disconnecting ends that subscription; reconnecting establishes
a new one independently. No prior controller text is requested or
replayed. Capture Mode on Configuration controls what the controller
emits; Bootstrap Only therefore still works as before.

The client keeps its local text, zoom and Word Wrap across tab switches
and connections, including connections to another controller. No
connection markers are inserted. Text is stored in RAM only, with CRLF
rendered as LF and a 2 MiB UTF-8 history limit; the oldest text is
discarded in coarse chunks, preferably at a line boundary. Clear empties
only this client's history at any time. It does not send a setting
request, clear the controller, affect another viewer or unsubscribe.

The text is read-only; select and copy it using the native display.
Ctrl+wheel and the percentage dropdown adjust the monospaced font from
70% to 200% in 10% steps. Word Wrap and Follow default on. Scroll upward
or interact with text to pause Follow; the view stays anchored to the
same retained text even when new messages arrive or older history is
discarded. Scroll to the bottom without a selection, check Follow, or
press Ctrl+End in the display to resume. Explicitly enabling Follow
clears the selection; Clear resets Follow to on. While a selection is
active, new text still arrives and the bounded history is still trimmed.

The maintainer tested the initial Windows Log view and reported erratic
scrolling and intermittent stalls during Raw Debug. The revised view
uses an incremental visual-row index and explicit follow state. The
maintainer reported responsive Windows Raw Debug viewing after the correction;
stationary text at the oldest retained position advances when a prefix is
evicted. Final toolbar spacing still needs visual confirmation.
See [Development.md](Development.md) for validation scope.

## FG Inputs

The FG Inputs page displays the Controller's current structured input
observations, not a history extracted from the log. Open it during a
connection to subscribe; subsequent reports continue arriving while other
tabs are selected. The retained report is rendered when the tab is opened
again. Both access levels can observe it. To collect game-side observations,
select FG Input Status in Configuration before acquisition. This is independent
of Synthetic FG and capture mode.

The default compact table has Input, Game and Effective columns, with all
15 resource rows (including seven RR inputs) for each displayed tag path.
Unobserved rows remain Unknown; scroll vertically as needed. Check
**Detailed FG Inputs** to additionally display the declared lifetimes,
process-wide frame token and FG SetOptions association. This local view
preference is independent of the Controller, other clients, capture mode,
and access level; the same full report is received in either mode.
Provided, No pointer, Synthetic and Tag only distinguish observed evidence
from Unknown. Declared lifetimes and the stale suffix are informational,
not proof that DLSS-G consumed a valid resource. Frame-correlated and legacy
observations are kept separate. Unlike Log, FG Inputs clears when
disconnected or awaiting a new connection's reports. See
[FG Input Status](../docs/FgInputStatus.md) for the contract and pending
graphical validation.
