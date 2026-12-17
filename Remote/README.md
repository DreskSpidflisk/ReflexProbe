# ReflexProbe Remote

ReflexProbe Remote (RPR) is the optional native companion to the Windows
ReflexProbe controller. It implements observation and authorized configuration
control using independent Remote protocol v4.

The Windows controller and native Linux FLTK client have been built and
tested together by the maintainer, including extended gameplay and live
configuration edits. The intended Windows client build has not yet been
validated. Remote is not included in the published v1.1.1 release.
See [Development.md](Development.md) for the historical checkpoints and
remaining validation.

Current capabilities:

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

The controller accepts configuration requests only from approved
read-write peers. Both access levels use the same native controls;
read-only peers can observe but cannot edit. Live logs, cryptographic
authentication, encryption and automatic reconnection are **not implemented**.
See [development architecture and validation](Development.md) and
[binary protocol v4](Protocol.md).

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
`Controller/ReflexProbe.vcxproj.user` file, not the tracked project.
The maintainer validated the property page, both build variants and a clean
tracked Git working tree on Visual Studio 2022 17.5.1.

For scripted builds, the equivalent command-line override remains
available in an x64 Developer Command Prompt:

```cmd
msbuild ReflexProbe.sln /t:Rebuild /p:Configuration=Release /p:Platform=x64 /p:ReflexProbeRemote=false
```

Rebuild when switching the property because the output paths are shared.
Remote Management, its dialog resource, the listener translation unit
and remote-specific linker dependencies are excluded when disabled.
The source file stays visible in Solution Explorer.

## Native client build

Requirements: C++17, CMake 3.16 or newer (3.21 or newer for the Visual
Studio 2022 generator), FLTK 1.4 and a suitable native toolchain. FLTK is
built or supplied separately; the project does not automatically download
or vendor it. The client does not require the Streamline SDK.

From the repository root, if FLTK is already configured and discoverable:

```sh
cmake -S Remote -B build-rpr -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-rpr
ctest --test-dir build-rpr --output-on-failure
```

Set `FLTK_DIR` to the directory containing `FLTKConfig.cmake` if necessary.
The executable is `ReflexProbeRemote` on Linux and
`ReflexProbeRemote.exe` on Windows.

### Build the Windows x64 client with MSVC

This recipe targets Visual Studio 2022 and upstream FLTK 1.4.5, with
static FLTK and MSVC runtime libraries. It is a proposed Release build
procedure pending the maintainer's first native Windows client build.

Install the Visual Studio **Desktop development with C++** workload
(including MSVC v143 and a Windows SDK), Git, and CMake 3.21 or newer.
Open an **x64 Native Tools Command Prompt for VS 2022** at the ReflexProbe
repository root. FLTK will live in a separate sibling directory, so no
third-party source or generated project files need to be committed.

```cmd
git clone --depth 1 --branch release-1.4.5 https://github.com/fltk/fltk.git ..\fltk-1.4.5

cmake -S ..\fltk-1.4.5 -B ..\fltk-1.4.5\build-msvc-x64 ^
  -G "Visual Studio 17 2022" -A x64 ^
  -DFLTK_BUILD_SHARED_LIBS=OFF -DFLTK_MSVC_RUNTIME_DLL=OFF ^
  -DFLTK_BUILD_GL=OFF -DFLTK_BUILD_TEST=OFF -DFLTK_BUILD_EXAMPLES=OFF ^
  -DFLTK_BUILD_FLUID=OFF -DFLTK_BUILD_FORMS=OFF ^
  -DFLTK_OPTION_PRINT_SUPPORT=OFF -DFLTK_OPTION_SVG=OFF

cmake --build ..\fltk-1.4.5\build-msvc-x64 --config Release
```

Configure and build RPR against that FLTK build tree:

```cmd
cmake -S Remote -B build-rpr-msvc-x64 ^
  -G "Visual Studio 17 2022" -A x64 ^
  -DFLTK_DIR="%CD%\..\fltk-1.4.5\build-msvc-x64" ^
  "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>"

cmake --build build-rpr-msvc-x64 --config Release
ctest --test-dir build-rpr-msvc-x64 -C Release --output-on-failure
```

These commands generate ordinary Visual Studio solutions; after CMake
configuration, you can also open the generated solution in each build
directory and build Release x64 from the IDE. The output is expected at
`build-rpr-msvc-x64\Release\ReflexProbeRemote.exe`. Use matching build
configurations for FLTK and RPR. `FLTK_MSVC_RUNTIME_DLL=OFF` and the
RPR runtime setting select `/MT` for Release and `/MTd` for Debug. Use a
fresh build directory when changing architecture or runtime selection.
See the upstream [FLTK CMake guide](https://github.com/fltk/fltk/blob/release-1.4.5/README.CMake.txt)
and [CMake runtime reference](https://cmake.org/cmake/help/v3.21/variable/CMAKE_MSVC_RUNTIME_LIBRARY.html).

Before distributing, inspect the Release executable:

```cmd
dumpbin /dependents build-rpr-msvc-x64\Release\ReflexProbeRemote.exe
```

Expected: Windows system DLL dependencies, but no FLTK DLL or separate
MSVC runtime DLL (such as `VCRUNTIME140.dll` or `MSVCP140.dll`). Verify
actual dependencies rather than assuming they are absent. This setting
applies to RPR only; the separate controller and injected DLL retain
their existing runtime requirements. Test the client locally using a
matching controller, including approved read-only and read-write sessions.

For distribution, retain the ReflexProbe license and review the license
notices of all linked libraries. FLTK's [licensing exception](https://www.fltk.org/doc-1.4/intro.html)
permits static linking; use the unmodified upstream source and include
relevant third-party notices with the binary archive. This recipe does
not require a system-wide FLTK installation.

### Reproduce the validated Linux X11 build

The maintainer's Linux build used GCC 15.2, CMake 4.2.3, Ninja,
and upstream FLTK 1.4.5 (tag `release-1.4.5`), on Ubuntu/Lubuntu 26.04 x86-64.
The distribution FLTK development package introduced unnecessary
Wayland-related development dependencies; the successful build used
a separate FLTK source tree with X11 enabled and Wayland disabled.

The commands below reproduce that configuration, assuming the compiler,
CMake, Ninja, X11 and relevant X11/font/image development libraries are
already present. A minimal fresh-system package list has not been
independently established. Do not interpret this as a complete package
installation recipe.

From a directory containing the ReflexProbe checkout:

```sh
git clone --depth 1 --branch release-1.4.5 https://github.com/fltk/fltk.git fltk-1.4.5

cmake -S fltk-1.4.5 -B fltk-1.4.5/build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DFLTK_BACKEND_X11=ON -DFLTK_BACKEND_WAYLAND=OFF \
  -DFLTK_USE_PANGO=OFF -DFLTK_GRAPHICS_CAIRO=OFF \
  -DFLTK_BUILD_SHARED_LIBS=OFF -DFLTK_BUILD_GL=OFF \
  -DFLTK_BUILD_TEST=OFF -DFLTK_BUILD_EXAMPLES=OFF \
  -DFLTK_BUILD_FLUID=OFF -DFLTK_BUILD_FORMS=OFF \
  -DFLTK_OPTION_PRINT_SUPPORT=OFF -DFLTK_OPTION_SVG=OFF

cmake --build fltk-1.4.5/build

cd ReflexProbe
cmake -S Remote -B build-rpr-static -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DFLTK_DIR="$PWD/../fltk-1.4.5/build" \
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

1. Start the Windows controller and open **Remote Management**.
   Select an active local private IPv4 address, enter one manually, or
   select loopback (127.0.0.1) or all IPv4 interfaces (0.0.0.0).
   If exactly one active private address is found, it is suggested;
   otherwise select an address explicitly. Enter a port (default 52191).
   Public IPv4 addresses and hostnames are not accepted as explicit binds.
   All-interface binding still accepts only private or loopback peers.
2. Click **Start Listening**. Address and port are locked until stopped;
   the main window displays the listening state and peer count (approved
   + pending when applicable). No firewall rules are created by RPR.
3. Start a native client and enter the controller's actual address and port
   (not 0.0.0.0). Click **Connect**, or press Enter in either endpoint field.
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
expire 120 seconds after acceptance. Approved connections have no idle
deadline. The limits bound application resources; they are not a general
network denial-of-service defense.

**Disconnect** in either interface ends that individual session.
**Stop Listening** disconnects all peers and closes the listener.
Acquisition and target termination do not inherently end any peer
connection. After disconnection the client retains the last snapshot
marked stale. Reconnect explicitly. Endpoint choices are session-only;
no settings file, registry persistence or service is introduced.

If the controller reports Winsock error 10049, verify that the configured
bind address belongs to the Windows machine, not to the client.
Remote protocol versions 1 through 4 are incompatible; use matching builds.

### Loopback protocol inspection

On the same Windows machine as the controller, with the loopback
endpoint selected and listening:

```cmd
python Remote/inspect_state.py --self-test
python Remote/inspect_state.py
```

The inspector prints one JSON line per binary snapshot. It sends no
application data. JSON is not the wire format. The inspector also
reports the connection's assigned access level.

## Read the interface

Operational state and configured policy are separate. An accepted or
forwarded request is not proof of actual generated output.

Two operational panes show Reflex/FG and Presentation/Synthetic FG
status. Acquisition state is displayed separately. Click **Functions
Wrapped** to inspect distinct reported function identities; it is not a
call count and the menu does not invoke any function.

Four configuration panels are arranged in two columns: Reflex,
Presentation (DXGI) and Controller (server) on the left, DLSS Frame
Generation on the right. Associated values follow their overrides.
Exclusive radio pairs use a single Off/On dropdown.

A missing prerequisite or acquisition lock disables the corresponding
widget, with `[unavailable]` or `[locked]` on its caption. Unknown
reasons are non-editable. A read-only or disconnected client cannot edit
any control. Changes are submitted individually, without an Apply
button. At most one request is outstanding, with controls temporarily
disabled until the result arrives. The client displays confirmed state
rather than assuming an edit succeeded. Rejected changes show brief
non-modal feedback in the configuration heading. The controller
remains the authority for values and availability. The last accepted edit
wins, including edits from other peers or the local controller. Native
modal dialogs or open configuration dropdowns can temporarily reject edits.
An accepted configuration is not necessarily effective in the game until
the relevant game-side call occurs.

For Custom FPS, typing preserves a local draft; Enter or focus loss
submits once, and Escape discards it. Incoming snapshots update the
other controls without overwriting a draft while the field remains
editable. Loss of permission, availability or connection cancels
the draft. Selecting another control immediately after submitting an
FPS edit may require another click while the request is outstanding.

Changed configuration rows become bold for 1.5 seconds, independently.
The initial snapshot is not highlighted; disconnection clears highlights.
Before the first snapshot, configuration panels are empty and connection
instructions appear in the operational pane. On disconnect the retained
snapshot uses disabled controls, explicit stale headings and last-known acquisition
state. Inventory remains inspectable. A fresh snapshot restores normal
presentation without highlighting the baseline. An early connection closure
is reported as "Connection rejected or closed"; no specific rejection
reason is inferred. Operational telemetry is not highlighted. Drag the horizontal splitter
to adjust operational height within its limits. Each configuration panel
scrolls independently when necessary. Window sizing uses font metrics
and visible row counts, with ordinary text alignment retained.

Live log delivery is deferred to a separate branch and release.
For engineering details, test scope and the next milestone, see
[Development.md](Development.md).
