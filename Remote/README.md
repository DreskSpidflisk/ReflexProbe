# ReflexProbe Remote

**Status:** development branch, initial read-only loopback listener and
protocol inspector. Controller networking is included by default in
development builds; Listening Mode remains off at startup. The initial
loopback inspector and dropdown behavior have been tested on Windows.
The FLTK client is not implemented yet.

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
and disabled in a build without remote support. A supported build binds
only to 127.0.0.1:52191
when enabled. The existing 50 ms timer is retained while listening,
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
The final FLTK/C++ client and non-loopback access remain future work.
