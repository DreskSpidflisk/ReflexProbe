# ReflexProbe Remote

ReflexProbe Remote (RPR) is the optional native companion to the Windows
ReflexProbe controller. The `remote-control` branch reached its working
read-only LAN milestone on December 13, 2026, at implementation commit
[`f0e473b`](https://github.com/DreskSpidflisk/ReflexProbe/commit/f0e473b9ed3775d53b3e844411fc73eaffeee7ad).

The controller runs on Windows; the native client is intended for Linux
and Windows. The Windows controller and Linux client have been built
and tested together by the maintainer. The Windows **client** build is
not yet validated. This development feature is not in release v1.1.1.

Current capabilities:

- Observe acquisition state, all four operational labels, controller
  configuration and the wrapped-function inventory.
- Distinguish settings locked by acquisition from settings unavailable
  because of configuration dependencies.
- Observe changes during Idle, Watching and Active states, including
  continued updates after a target exits.
- Connect to one explicitly configured local endpoint, with local
  approval required for a LAN peer. Disconnect without stopping the target.

Remote editing, live logs, cryptographic authentication, encryption,
multiple peers, and automatic reconnection are **not implemented**.
See [development architecture and validation](Development.md) and
[binary protocol v2](Protocol.md).

## Controller build

Use the ordinary x64 Visual Studio build described in the
[main README](../README.md#requirements-and-building).
Debug and Release include remote support by default on this branch.
No FLTK dependency is added to the controller.

Listening Mode is always unchecked at startup. To compile without
remote networking, use an x64 Developer Command Prompt:

```cmd
msbuild ReflexProbe.sln /t:Rebuild /p:Configuration=Release /p:Platform=x64 /p:ReflexProbeRemote=false
```

Rebuild when switching the property because the output paths are shared.
The Listening Mode checkbox stays in its normal location but is disabled
in a build without remote support. This build variant still needs its
own final validation.

## Native client build

Requirements: C++17, CMake 3.16 or newer, FLTK 1.4 and a suitable native
toolchain. Ninja is preferred. FLTK is built or supplied separately;
the project does not automatically download or vendor it.

From the repository root, if FLTK is already configured and discoverable:

```sh
cmake -S Remote -B build-rpr -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-rpr
ctest --test-dir build-rpr --output-on-failure
```

Set `FLTK_DIR` to the directory containing FLTKConfig.cmake if necessary.
On Windows, the intended procedure uses the x64 Visual Studio Developer
Command Prompt. The executable is `ReflexProbeRemote` on Linux and
`ReflexProbeRemote.exe` on Windows. The Windows client remains untested.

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

Use only a trusted LAN or loopback. This development transport is
plaintext; local approval and source IP are not cryptographic proof of
identity. Do not expose it to the internet or forward its port.

1. Start the Windows controller. While Listening Mode is unchecked,
   open **Remote setup...**. Enter the controller machine's own private
   IPv4 address and a port (default 52191). For local-only observation
   retain 127.0.0.1. Wildcard binds, public IPv4 addresses and hostnames
   are not accepted.
2. Check **Listening Mode**. The adjacent button becomes **Waiting for
   peer**. If Windows Firewall requests permission, keep access scoped
   to the trusted private network. RPR does not create firewall rules.
3. Start the native client. Enter that controller address and port.
   Click **Connect**, or press Enter in either endpoint field.
4. For LAN connections, the controller button becomes **Approve peer...**.
   Click it, verify the source address, and explicitly approve your
   own client. A pending peer receives no snapshots. Approval expires
   after 60 seconds. Loopback connections do not require this step.
5. The client displays **Connected (read-only)** and the current snapshot.
   Change settings on the controller to observe the corresponding updates.

There is one peer at a time. **Disconnect peer** on the controller, or
**Disconnect** on the client, ends the observation session. Unchecking
Listening Mode closes the listener and the peer. Acquisition and target
termination do not inherently end the remote connection.

After disconnection the client retains the last snapshot marked stale.
Reconnect explicitly. Endpoint choices are session-only; no settings
file, registry persistence or service is introduced by the remote feature.

If the controller reports Winsock error 10049, verify that the configured
bind address belongs to the Windows machine, not to the client. The
native client and controller must use matching remote protocol versions;
v1 and v2 are incompatible.

### Loopback protocol inspection

On the same Windows machine as the controller, with the default loopback
endpoint listening:

```cmd
python Remote/inspect_state.py --self-test
python Remote/inspect_state.py
```

The inspector prints one JSON line per binary snapshot. It sends no
application data. JSON is not the wire format. Close any existing peer
first.

## Read the interface

Operational state and configured policy are separate. An accepted or
forwarded request is not proof of actual generated output.

Two operational panes show Reflex/FG and Presentation/Synthetic FG
status. Acquisition state is displayed separately. Click **Functions
Wrapped** to inspect distinct reported function identities; it is not a
call count and the menu does not invoke any function.

Four configuration panels are arranged in two columns: NVIDIA Reflex,
DXGI Presentation and Controller (server) on the left, DLSS Frame
Generation on the right. Associated values follow their overrides.
Exclusive radio pairs display only their selected value.

- No suffix: editable at the local controller.
- `[unavailable]`: a configuration prerequisite is not satisfied.
- `[locked]`: an acquisition lifecycle restriction prevents editing.

A missing prerequisite takes precedence over a lifecycle lock. Unknown
future reasons are treated as unavailable. The client remains read-only
regardless of the reported setting availability.

Changed configuration rows become bold for 1.5 seconds, independently.
The initial snapshot is not highlighted; disconnection clears highlights.
Operational telemetry is not highlighted. Drag the horizontal splitter
to adjust operational height within its limits. Each configuration panel
scrolls independently when necessary. Window sizing uses font metrics
and visible row counts, with ordinary text alignment retained.

For engineering details, test scope and the next milestone, see
[Development.md](Development.md).
