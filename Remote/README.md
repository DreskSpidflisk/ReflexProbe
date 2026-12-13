# ReflexProbe Remote

**Status:** development branch, read-only loopback/LAN listener and
protocol inspector. Controller networking is included by default in
development builds; Listening Mode remains off at startup. The initial
loopback inspector and dropdown behavior have been tested on Windows.
The native client has been built on Linux. The Windows controller and
read-only LAN state synchronization have been tested together by the
maintainer on Windows and Linux. The four-panel presentation has been validated by the maintainer across
Idle, Watching and Active states. Remote protocol v2 adds availability
reasons and the wrapped-function inventory; rebuild both applications.

ReflexProbe Remote (RPR) is an optional companion to the existing
standalone ReflexProbe controller. The intended executable is
`ReflexProbeRemote` (`ReflexProbeRemote.exe` on Windows).

## Architecture and build decisions

- The controller remains a standalone Win32 application. No mandatory
  network layer, browser, or change to the injected DLL is planned.
- Remote support is to be conditionally compiled into the controller
  using the MSBuild property ReflexProbeRemote (true by default during
  development). Listening Mode is off at startup.
  Disabled means no listening sockets, network worker, additional
  polling or serialization. Disabling it closes connections.
- The client lives here in `Remote/` and builds independently with
  CMake, C++17 and FLTK 1.4. Ninja is the preferred build executor.
  Linux (GCC initially) and Windows (MSVC) are the intended targets.
  FLTK acquisition, linking, and packaging remain to be evaluated.
- The local controller owns application state and determines control
  availability. Client presentation is explicit, not a dynamically
  generated GUI or dependency engine.
- The client displays configuration separately from effective runtime
  status. Changing a configured value is not proof the game consumed it.

## Intended behavior

The same client interface serves monitoring and authorized control.
Read-only connections can observe state and subscribe to live logs.
Control-authorized connections can change supported existing settings,
including pre-acquisition choices when available and all capture modes.
Acquisition, target paths, executable arguments and process selection
remain local. Local and remote views must agree with the controller's
existing availability and forced-state rules.

Changes are handled in order by the controller; no distributed
transactions or control ownership system is planned. On connection
loss, mark displayed state stale, disable editing, and report the loss.
Retain locally displayed logs. Reconnection obtains fresh state; do
not queue disconnected edits or automatically undo accepted changes.

Log viewing is opt-in and live-only. No server-side remote history or
replay on connection/subscription is planned. Clear, wrap and zoom are
client-local presentation choices. Capture Mode remains a controller
setting. Slow consumers must not stall the controller.

## Development sequence

1. Prepare shared controller operations without changing ordinary GUI
   behavior. Start with capture mode and Detailed FG Diagnostics.
2. Verify local behavior before introducing networking.
3. Establish conditional build infrastructure and bounded read-only
   loopback telemetry; evaluate Winsock lifecycle and resource costs.
4. Build and test a minimal cross-platform client.
5. Review authorization and supported setting changes separately.
   Keep all acquisition operations local.
6. Evaluate live log delivery, multiple connections and optional
   stream integration after the core interface is validated.

The initial protocol is described in [Protocol.md](Protocol.md).
Authentication, dependency packaging, and measured resource budgets are
not yet finalized. No internet-facing listener
or remote process acquisition is part of the initial milestone.

## First validation checkpoint

Build the existing controller using its normal Visual Studio
configuration. Verify the default State Changes selection, transitions
among all three capture modes, and Detailed FG Diagnostics preference
restoration after leaving State Changes. Check that existing operational
labels update independently of capture mode. Check behavior both idle
and with a target, including target exit during a capture preference
change. No client executable is expected at this stage.

## Initial listener checkpoint

Ordinary Visual Studio Debug and Release builds now include remote
support. To explicitly exclude it, use a Developer Command Prompt:

    msbuild ReflexProbe.sln /t:Rebuild /p:Configuration=Release /p:Platform=x64 /p:ReflexProbeRemote=false

Use Rebuild when switching the property, since the output paths are
shared. The Listening Mode checkbox is in the same position next to
the Game Executable caption in both builds. It is unchecked at startup
and disabled in a build without remote support. A supported build defaults
to 127.0.0.1:52191; Remote setup allows changing the explicit bind address
and port before enabling Listening Mode. Only loopback and RFC 1918
addresses are accepted; no wildcard bind. The existing 50 ms timer is retained while listening,
including idle. No network worker or second timer is added. Unchecking
closes the listener and peer, releases Winsock, and restores the normal
idle timer behavior. It does not stop an active target.

The development-only Python 3 inspector uses only the standard library;
Python is not a controller or eventual GUI runtime dependency. Run from
the repository root, on the **same Windows machine** as the controller:

    python Remote/inspect_state.py --self-test
    python Remote/inspect_state.py

The inspector prints one JSON line per binary snapshot for easy inspection
(JSON is not the network format). It sends no application data. Test idle
configuration changes, acquisition state, disconnect/reconnect, and
Listening Mode off. Unchanged state should produce no extra lines.
The Python inspector remains useful for protocol diagnostics.

## Native client checkpoint

The native client uses C++17, CMake 3.16 or newer, and FLTK 1.4 with
its CMake package configuration. FLTK is supplied separately; there
is no automatic dependency download or vendored library. The client
uses the static FLTK core target, with the platform libraries required
by that FLTK build. No FLTK dependency is added to the controller.

From the repository root, with a compiler, CMake, Ninja and FLTK
installed or built:

    cmake -S Remote -B build-rpr -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build-rpr
    ctest --test-dir build-rpr --output-on-failure

If FLTK is not discovered automatically, pass
`-DFLTK_DIR=/path/to/directory/containing/FLTKConfig.cmake`.
On Windows use an x64 Visual Studio Developer Command Prompt for
the Ninja build with MSVC. The executable is ReflexProbeRemote
(.exe on Windows).

To build and test just the dependency-free core, without FLTK:

    cmake -S Remote -B build-rpr-core -G Ninja -DRPR_BUILD_GUI=OFF -DCMAKE_BUILD_TYPE=Release
    cmake --build build-rpr-core
    ctest --test-dir build-rpr-core --output-on-failure

The first GUI is a read-only text presentation, not the final interactive
control layout. It displays actual controller values and availability,
acquisition state, and all five operational labels. Connect explicitly;
on disconnect, retain the last display and mark it stale. Reconnect
explicitly for fresh state. No commands or log subscription are sent.
The client polls its nonblocking socket only while connecting/connected;
no separate thread is used. The TCP connection deadline is five seconds; the initial snapshot/approval
deadline after connecting is 65 seconds. There is no established-session
heartbeat in v2.

## Read-only LAN checkpoint

1. On the Windows controller, while Listening Mode is off, open Remote
   setup. Enter the controller's own private LAN IPv4 address and port
   (52191 by default). Enable Listening Mode.
2. On the native client, enter that same destination and port and Connect.
3. On the controller, click Approve peer... and confirm the displayed
   source address if it is your client. No unsolicited modal dialog is
   opened by incoming connections. Approval expires after 60 seconds.
   Deny with No, or use Disconnect peer after approval. A disconnected
   client must reconnect and be approved again. Turning off Listening
   Mode closes everything. Endpoint choices are session-only.
4. Verify the initial snapshot, live label and setting updates, unchanged
   state suppression, disconnect/reconnect, denial, and expiry. Loopback
   remains usable with the updated inspector without manual approval.

Local approval is not cryptographic authentication, and the traffic is
not encrypted. Keep this milestone on a trusted LAN, not an internet
listener or port forward. If Windows Firewall prompts, use the appropriate
private-network scope, not public access. No firewall rules are created
by ReflexProbe. No remote commands, acquisition or log streaming are
implemented. No new runtime dependency has been added.

The Linux static FLTK build, Windows compilation, and live read-only LAN
integration were validated before the client-only presentation update.

## Client presentation

Operational state uses two equal-width text panes: Reflex/FG on the left,
Present/Synthetic FG Inputs on the right. Acquisition and wrapped-function
count remain separate. Drag only the horizontal splitter between operational
state and configuration. The body explicitly recomputes widget rectangles
and repaints the window; no Fl_Tile intersections are used. Ordinary window
growth retains the preferred operational height. The splitter uses only
spare height above the complete configuration panels, capped at six
operational text lines plus insets. On a smaller window, configuration
scrolling remains available but dragging cannot reduce it further.

Four separately bounded, independently scrolling configuration panels:
Reflex, DXGI Presentation and Controller down the left, DLSS Frame
Generation on the right. Their tops align; subsequent headings follow
their own panel heights. The initial size uses the actual regular/bold
font metrics, measured ordinary formatted rows and per-panel visible
row counts. Each visual column has its own aligned value position.
When space is limited, the left panels share the available height and
long lines wrap without unnecessary horizontal scrollbars.

Common/ControlDescriptions.h is the source of native wide and client narrow
captions, fixed choices and explicit field order within groups. Field
identities remain separate from presentation order. Associated choices
and radio selections follow their overrides. Remote/Presentation.h
coalesces each exclusive pair into one Off/On row (27 visible rows in
total), without changing the native control identities or wire format.
The row is editable on the controller only if both alternatives are
available; neither or both selected are shown explicitly as none or invalid. The main Windows window's
Tab/Shift+Tab traversal uses that group order, following its own stacked
layout, skipping unavailable controls and leaving open dropdowns/modal
dialogs alone. Radio pairs are one tab stop at their selected member;
arrow keys deliberately select the other enabled member. Focus-only
navigation suppresses automatic radio clicks. The native client's widget creation order follows its
column-major layout; its read-only text panes are not interactive settings.
Enter or keypad Enter in either endpoint field uses the Connect path and
cannot disconnect an established connection. The wrapped-function count
opens a read-only inventory popup, populated locally from the shared
32-bit inventory and rebuilt only when the mask changes. Updates during
an open popup are deferred until it closes.

Changed configuration values or availability are temporarily bold for
1.5 seconds per field, independently. Initial snapshots are a baseline;
highlights expire without additional snapshots and clear on disconnect.
Operational state is not highlighted. Availability is shown as [locked]
for lifecycle restrictions and [unavailable] for missing prerequisites.
Unknown future reason codes fall back to unavailable. Protocol v2 adds
four bytes per snapshot and replaces availability flags with reason codes;
controller policy and controller/DLL IPC version are unchanged.

The recent-row timing and presentation-order tests run without FLTK.
Actual native keyboard behavior, FLTK rendering and divider repaint
require visual validation.
