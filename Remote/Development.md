# ReflexProbe Remote — engineering checkpoint

**Development checkpoint: v13 RR input status (December 27, 2026)**

IPC 40 / Remote v13 extend the existing scalar report to 15 resource types.
Both tables use the shared row model and existing vertical scrolling.
The snapshot, subscriptions and authorization are unchanged. Rebuild all
three binaries together.

**Previous checkpoint: v12 multiplier eligibility (December 27, 2026)**

IPC 39 and Remote v12 add the Controller’s multiplier ceiling. FLTK disables
5X/6X items when the ceiling is 4X; the Controller normalizes the selection
and rejects stale requests. No NVIDIA query or extra subscription is needed.
Rebuild Controller, DLL and Remote together.

**v1.4.0 checkpoint: v11 FG mode override (December 27, 2026)**

Field 26 now accepts Off (index 2) in addition to the two On choices.
The Controller normalizes the selection and publishes availability;
Remote rebuilds the choice list only when its items change, deferring
updates during popup interaction. Effective Synthetic FG excludes Off
and locks the mode override checkbox. Force Off disables the Auto and
multiplier controls while preserving their preferences. Controller
validation rejects stale Off requests while Synthetic is selected.
No snapshot growth; IPC 38 and Remote v11 require matching builds. The
snapshot decoder accepts all three FG mode choices, including Off.

**Previous checkpoint: v10 FG Force Apply and Reflex Sleep policies (December 26, 2026)**

The combined experimental branch adds independent FG readiness in the snapshot and
fixed action field 33 to the existing setting request/result transport.
Both header buttons share the presentation and authorization paths, including
the font-measured minimum width. Count Sleep (field 3) and Suppress Sleep
(field 32) use independent ordinary checkbox requests, with the latter appended
to the snapshot check array. Both share one outlined row with the common label
outside. Read-only peers see state; read-write peers may change either when
the Controller permits. The Controller owns acquisition locks; selecting either
at acquisition allows live edits of both. No new messages, timers or workers.
The combined Controller/DLL IPC is 37. Windows GUI and game-side tests for the
combined branch remain pending.

**Previous checkpoint: v7 Reflex Force Apply (December 24, 2026)**

Remote reuses the Controller's readiness and existing start path. One
snapshot byte and fixed action field 31 extend the existing transport;
there is no extra game-side hook, timer or worker. Only approved read-write
peers may request the action. The Reflex heading hosts the button, with
font-measured minimum width and initial screen-fitted height as minimum.
The four portable C++ tests and Python inspector self-test passed at the
implementation checkpoint. The four C++ tests passed again in the merge
review, together with the standalone Reflex replay publication test.
The maintainer confirmed native operation and live Force Apply testing,
including correct button availability when peer access changes between
read-only and read-write; see the December 24 validation below.

The December 18 transport branch preserves the v4 configuration schema and
adds heartbeat, bounded mixed-frame transport and explicitly subscribed
live log text. The v5 transport work did not change the FLTK layout or the controller/DLL IPC v32. The separate FG Input Status branch advances IPC to 33 and Remote to 6; see [the state contract](../docs/FgInputStatus.md).
Release v1.2.0 remains on protocol v4; matching new builds are required.

Implementation checkpoint: [`05ff662`](https://github.com/DreskSpidflisk/ReflexProbe/commit/05ff662febcd0d52400570e27915fc0d1ebbbca9),
December 14–15, 2026. The maintainer has exercised the Windows controller
and Linux client, including live edits and extended Death Stranding 2
gameplay. See the latest validation entry below. Remote protocol v4 is
independent of controller/DLL IPC v32. Product release v1.2.0 includes
Remote support; neither protocol version changes with this product version.

Remote networking is compiled in by default; listening is off at startup.
The maintainer validated the controller's Remote Support build preference
and both build variants in Visual Studio 2022 17.5.1; changing the local
preference left the tracked Git working tree clean. The remote-control branch
was fast-forwarded into main at `e1d44969`. Native MSVC build definitions
are now organized under `Projects/MSVC/`, with separate controller and
client solutions. The maintainer built both Windows applications and
connected the client with read-write approval on December 17, 2026.
Extended Windows gameplay and targeted multi-peer editing validation remain
unreported. The earlier v4 milestone had no live log delivery.

Historical checkpoints below describe their respective revisions,
not the current feature set.

## Source map and ownership

| Source | Responsibility |
| --- | --- |
| `Common/ControlDescriptions.h` | Shared native/client captions, fixed choices, stable field identities and explicit group order |
| `Common/WrappedFunctions.h` | Shared function inventory identities and wide/narrow names |
| `Common/RemoteProtocol.h` | Remote version, framing limits and extensible availability reasons |
| `Common/RemoteSettings.h` | Typed, bounded configuration request/result codecs |
| `Common/RemoteEndpoint.h` | Numeric IPv4 and port validation |
| `Common/RemoteAdmission.h` | Bounded admission policy, independent of sockets/UI |
| `Controller/ControllerView.*` | On-demand authoritative controller snapshot, including accepted choices and actual control availability |
| `Controller/ReflexProbe.cpp` | Native controller UI, availability decisions, listener lifecycle and peer approval |
| `Controller/RemoteListener.*` | Bounded, nonblocking listener, requests, snapshots, heartbeat and shared live log queue |
| `Remote/Snapshot.*` | Portable mixed-frame decoder and bounded TCP stream assembly |
| `Remote/Connection.*` | Portable connection lifecycle, deadlines, socket polling, single outstanding edit and opt-in log delivery |
| `Remote/Main.cpp` | Native FLTK client interface, rendering and interaction |
| `Remote/Presentation.h` | Logical display rows, radio-pair consolidation, formatting and splitter constraints |
| `Remote/RecentRows.h` | Independent per-field highlight deadlines |
| `Remote/SettingView.h` | Server-derived setting display and editability projection |
| `Remote/CoreTest.cpp`, `Remote/RecentRowsTest.cpp`, `Remote/SettingsTest.cpp`, `Remote/SettingViewTest.cpp` | Dependency-free C++ tests |
| `Remote/inspect_state.py` | Standard-library protocol inspector and self-test |

The controller owns configuration and lifecycle state. The client
presents that state; it does not reconstruct the controller's policy
rules from telemetry. Captions and field identity are shared, while
native control order and remote panel order reflect their respective
layouts. Wire order is not presentation order.

Current wire representation: see [Protocol.md](Protocol.md). Version
changes should reflect actual incompatible changes, not cosmetic
presentation revisions. New availability reason codes fit the existing
seven-bit space; unknown reasons are non-editable. The current inventory
occupied four extra payload bytes compared with v1. Version 3 appends
one per-peer access byte, without changing other fields. Version 4 retains
that snapshot representation and adds typed setting requests and results.
Version 5 retains both payload layouts and adds heartbeat and live log messages.

## Runtime and resource constraints

- No mandatory network service or worker thread. With Listening Mode
  off, no listener or peer sockets, remote polling or snapshot
  serialization. Remote support can be excluded at build time.
- The controller reuses its existing nominal 50 ms timer, including
  while idle if listening. The client polls on its UI thread only
  while connecting or connected. DNS hostnames are resolved on the Remote
  client only when Connect is pressed; numeric IPv4 bypasses DNS.
- One explicitly bound IPv4 endpoint, at most eight peers including
  four pending peers, and one pending peer per source IPv4 address.
  One automatically approved read-only loopback connection at a time.
  Approved peers have no per-address cap beyond total capacity.
  Local approval is specific to the accepted connection, not reusable
  based on its IP. No unsolicited modal interrupts gameplay.
- At most one accept and one receive per occupied slot per tick. Rotate
  the starting slot. One setting transaction and one snapshot/result
  scatter-gather send, one ping send and up to eight log sends per peer.
  The common configuration state is read and serialized at most once per
  tick, only when a peer is ready for a new frame. Each peer retains a
  fixed snapshot packet, two 80-byte setting buffers, and small heartbeat
  and log cursor state. New configuration replaces superseded state.
- TCP connection deadline 5 seconds, initial snapshot deadline 125
  seconds after connection, approval deadline 120 seconds, pending sends
  and partial inbound frame deadlines 5 seconds, and unanswered client
  request deadline 15 seconds. Ping interval 5 seconds, pong deadline
  15 seconds from queuing, client missing-ping deadline 20 seconds from
  initial snapshot or last ping. No automatic retry or reconnect.
- Only typed configuration edits from approved read-write peers can change
  settings; current availability and permission govern acceptance. One
  outstanding edit per client, no replay, acquisition or general commands.
- An approved peer may opt into live-only text. No log work beyond one
  early-out condition per live append without subscriptions, and no log
  code in the compile-out build. One lazily allocated ~1 MiB frame queue
  is shared by all viewers, UTF-8 conversion once for the whole audience,
  independently tracked nonblocking sends. No per-line packet allocations,
  replay, disk capture or waiting for a slow peer. Close an overrun
  subscriber independently; the local log carries on. The configuration
  snapshot still excludes paths/arguments/PIDs; subscribed diagnostic
  text is the same text already emitted locally.
- The initial transport-only FLTK window retained its configuration-only
  behavior; the subsequent Log page uses the existing native connection API.
  `Connection::Poll` supports a caller-owned string for the bounded live
  batch; the inspector can opt in with `--live-log`. Capture mode, log
  subscription and the future structured FG input status are independent.
- Plain TCP with explicit per-connection authorization. No encryption,
  obfuscation, cryptographic authentication or persistent credentials.
  State this concisely in the GUI and documentation; the operator
  determines the network environment. Admission limits bound our
  own resources rather than attempting to provide a network firewall.
- The Linux GUI build intentionally uses X11-only static FLTK and
  static C++ compiler runtimes, not an embedded browser or an
  application framework service. Platform system-library dependencies
  remain. Reproducible configuration is in [README.md](README.md).

These are architectural constraints, not measured CPU, memory or latency
benchmarks.

## UI invariants

- Preserve separation between configured values and effective operational
  state. Do not imply a game consumed a changed policy from a UI update.
- Use authoritative controller availability. Configuration-disabled
  controls are unavailable; acquisition-restricted controls are locked.
  Prerequisites take precedence if both conditions apply.
- Preserve shared captions and logical within-group order. Exclusive
  choices appear as one value rather than redundant selected/not-selected
  rows. There are 31 underlying fields and 27 visible configuration controls
  (three radio continuations and one hidden hotkey field). The three probe
  enable checkboxes are panel headings, leaving 24 interior rows.
- The native main window's Tab/Shift+Tab follows the logical control
  order and skips disabled controls; radio focus alone must not change
  settings. Arrow keys deliberately select an enabled radio alternative.
  Open dropdowns and modal dialogs retain native handling and temporarily
  reject remote edits. Both Remote access levels share native FLTK widgets;
  read-only, unavailable, stale and pending-request controls are non-editable.
  Custom FPS preserves a local draft, commits on Enter or focus loss, and
  cancels on Escape or loss of editability.
- Retain two operational panes and four independent configuration panels.
  Only the horizontal operational/configuration divider is draggable.
  Panels scroll independently when necessary; preserve useful configuration
  space and native widget alignment.
- Highlight a changed displayed configuration row for 1.5 seconds
  independently of other rows. Include availability changes. Do not
  highlight baseline snapshots or operational labels. Do not require
  another incoming snapshot to expire an existing highlight.
- Startup instructions belong in the operational pane. Before the first
  snapshot, show the known controls disabled with blank values, unchecked
  checkboxes and no availability suffixes. Do not assume host defaults.
  A retained stale snapshot stays readable and selectable, with muted data, explicit
  section headings and last-known acquisition. The first fresh snapshot
  after reconnect restores normal colors and establishes a new baseline.
  Report pre-approval closure without inventing a server rejection reason.
- The inventory popup uses shared names and the received bitmask, with
  no request on opening. Defer menu storage replacement until an open
  popup closes. Inventory is observational, not actionable.

## Validation record (historical checkpoints)

### December 13, 2026 — read-only LAN milestone

Implementation checkpoint: [`f0e473b`](https://github.com/DreskSpidflisk/ReflexProbe/commit/f0e473b9ed3775d53b3e844411fc73eaffeee7ad), branch `remote-control`.

### v3 native validation

The maintainer built the Windows controller and Linux FLTK client.
Two concurrent clients from the same source address successfully received
configuration changes, independently changed permissions, disconnected,
and reconnected with a new source port and fresh approval. A third
pending connection prevented a fourth from the same address being
admitted, as designed. Pre-approval closure feedback was insufficient;
the presentation-only follow-up distinguishes it from established-session
disconnection without adding a protocol message.

Still outstanding: native validation of the presentation follow-up,
exhaustive modeless keyboard/focus behavior, full capacity and pending
expiry, loopback automatic approval, v3 target exit and Listening Mode
shutdown. No write requests are expected or accepted. The admission and access-decoding unit tests have been extended;
source changes are not themselves a native runtime result.
A standalone C++17 admission-policy harness passed with the exact
candidate RemoteAdmission.h and RemoteProtocol.h Git blob hashes verified
and GCC warnings treated as errors. The full client/core test suite and
Windows integration have not been executed in the editing environment.


### Maintainer-confirmed native testing

- Windows controller normal builds succeeded through the remote v2
  checkpoint. Linux FLTK client builds succeeded with the static X11
  configuration. The client was launched and connected between two
  physical machines on the private LAN.
- Read-only connection approval and live state/setting synchronization
  worked. Earlier loopback testing discovered a dropdown-hover issue;
  accepted selection tracking was corrected and subsequently retested.
- Client layout was iterated against actual screenshots. The four-panel
  presentation, consolidated radio choices, width and splitter behavior
  were accepted after earlier wrapping and internal repaint problems.
- Temporary bolding was tested and reported working well.
- The final v2 implementation built on both systems. The maintainer
  extensively tested the connection during acquisition and Cyberpunk
  2077 gameplay, including game exit; the client remained connected
  and continued showing changes. Locked/unavailable behavior was
  reported working as designed.
- Overall maintainer assessment: read-only functionality worked as
  designed. This is not an exhaustive per-control test matrix.

### Automated checks at implementation checkpoint

The development session reported successful C++17 core and
presentation tests (warnings treated as errors), Python inspector
self-test and matching tested-source Git blob hashes. The tests cover:

- Fragmented/coalesced frames, malformed data and version rejection.
- Endpoint validation, snapshot field decoding and inventory bits.
- Availability reason precedence, unknown reasons, radio consolidation,
  shared function names and group order.
- Highlight expiry, repeat changes, independent deadlines and baseline
  initialization; numerical splitter constraints.

Re-run these from the current checkout using the commands in the
[build guide](README.md#tests-without-fltk). No CI result is implied.

### Outstanding at the observation checkpoint (historical)

- Windows native remote client build and GUI behavior.
- The compile-out controller build after all recent changes.
- Fresh-system minimum Linux development package set and older
  distribution runtime compatibility; final executable size and
  dependencies should be measured for distribution.
- Exhaustive local keyboard navigation, inventory changes during an
  open popup, approval denial/expiry, malformed peers, slow receivers
  and lifecycle edge cases on the final native build.
- Quantitative timing, resource consumption and long-duration
  reliability measurements.

Do not confuse the read-only remote validation with verification of
every game-side policy or a new game-compatibility result.

## December 14, 2026: Remote Management QoL

The maintainer reported substantial successful native testing of the
previous presentation checkpoint (`5126099`), including edge cases,
and approved proceeding. This is maintainer-reported validation, not
an exhaustive automated test matrix.

This follow-up consolidates endpoint selection, listener lifecycle and
peer management into one modeless dialog. The main-window button is
permanent with a separate listening/peer status. Local private IPv4
addresses are enumerated using Windows IP Helper when the management
dialog opens while stopped or when listening stops. Exactly one
candidate is suggested on first open; otherwise selection is explicit.
Address and port edits survive closing and stopping within the session.
All-interface binding is an explicit local bind option; accepted peer
addresses and client destination validation retain their existing
restrictions. Hotkeys are temporarily hidden and disabled, and the
client omits their display row without changing the v3 wire layout.

Targeted C++17 endpoint and presentation checks passed in the development
environment with warnings treated as errors; the four tested headers
matched their staged Git blob hashes. The complete CTest suite, native
Windows controller and dialog behavior, and native Linux/Windows FLTK
client builds have not been run for this follow-up. Rebuild both and
validate before treating this as a native checkpoint.

## December 14, 2026: Configuration milestone, Phase A

The maintainer accepted the native Remote Management layout at
`ef4197d`, including the button/status alignment at minimum window
width, and approved the next milestone. Keep the existing four-panel
client layout for both access levels.

Decisions for this milestone:

- The controller remains authoritative. The last accepted edit wins;
  there is no ownership, conflict arbitration, general cooldown or
  batch/apply button. A future setting-specific cooldown would be a
  separate feature.
- Preserve existing control availability, prerequisites, acquisition
  restrictions, forced states and logging semantics. Do not introduce
  a second implementation of local policy behavior in the client.
- Use real FLTK controls and one layout for observation and editing.
  Shared captions, stable field identities, logical widget types,
  groups and radio pairing belong in Common/ControlDescriptions.h.
  Presentation metadata is not authorization.
- Numeric edit text and accepted controller configuration are distinct.
  The native custom FPS edit currently commits on focus loss; avoid
  treating partially entered text as accepted configuration.
- Target selection/acquisition, peer management, hotkeys, log history
  and local presentation preferences remain outside this milestone.
- Stale state remains visible but non-editable. Do not replay edits
  after disconnect or imply that accepted configuration is already
  effective in the target.

Phase A shares logical control descriptions with the existing read-only
presentation and adds classification tests. There are 26 logical visible
rows (17 checkboxes, five ordinary choices, one numeric edit, three radio
pairs), three radio continuations and one hidden hotkey field. Stable
field IDs and snapshot layout are unchanged. No native event handlers,
listener, transport, protocol version or injected DLL are changed.
Remote remains observation-only. This is a source-level preparation
checkpoint, not validation of configuration writes.

## December 14, 2026: Configuration milestone, Phase B

The maintainer built both applications at Phase A (`55ad9f1`), tested
a connection and changed settings successfully. Phase B advances the
independent Remote protocol to v4, preserving the snapshot payload.
Common/RemoteSettings.h defines bounded typed request/result codecs and
Remote/SettingsTest.cpp exercises them without a network or GUI.
The native listener and client still exchange snapshots only. No
controller application path, request transport, interactive controls
or injected DLL behavior is added in this checkpoint.

Portable verification: the new settings codec tests passed with GCC
14.2 C++17 at -O2 with warnings as errors, and with Clang at -O1
under AddressSanitizer and UndefinedBehaviorSanitizer. Existing core
tests passed with GCC at -O0 and Clang at -O2, warnings as errors.
All eleven source files used in those builds matched the staged Git
blob hashes. GCC at -O2 emitted an array-bounds warning in the existing
CoreTest vector::back expression; GCC with UBSan rejected an existing
constexpr radio-pair pointer comparison. Neither GCC configuration
produced an executable, so neither is counted as a passing test.
Full CTest, the Python inspector self-test and native builds were not
run for this checkpoint. No live requests have been tested.

## December 14, 2026: Configuration milestone, Phase C

The maintainer reported successful native builds and basic observation
tests at Phase B (`35a0f2f`). Phase C integrates the existing v4 setting
messages in the controller and client connection layer.

The controller checks current peer permission and native availability,
uses the existing local commit helpers, handles the three radio pairs
as logical edits and checks refresh membership and FPS validity.
Local error dialogs retain their existing behavior; remote failures
return a result. Native modal dialogs and open configuration dropdowns
temporarily reject remote edits as Locked rather than committing
transient local selections. No general edit ownership or cooldown is
introduced. The request result is preceded by a fresh snapshot, even
when unchanged or denied. Other peers remain change-driven. One
outstanding request per client, bounded partial I/O, no replay, no
additional threads or timers. The FLTK GUI remains unchanged.

Phase C adds portable mixed-frame decoding and bounded request header
tests. The implementation was source-reviewed, but the development
build container could not retrieve the repository for compilation.
Portable CTest and native builds have not been run for this checkpoint.
Native controller application, permission transitions, multi-peer
request ordering and gameplay behavior require validation. The GUI
still has no edit controls, so native observation is not a test of
request application. No injected DLL changes.

## December 14, 2026: Configuration milestone, Phase D

The maintainer accepted the Phase C development checkpoint after
native regression testing. Actual remote writes were not validated
by the observation-only GUI. Phase D replaces configuration text
displays with widgets derived from the shared field descriptions.
The four panels, independently scrollable contents, horizontal
splitter, operational labels and inventory remain.

Read-only and read-write peers use the same widgets. The portable
SettingView projection exposes server-published values, availability
and stable menu item values, not duplicated policy rules. The client
disables edits while disconnected, unavailable, read-only or awaiting
a result; it restores authoritative values instead of assuming success.
FPS edits preserve a local draft while editable, commit on Enter or
focus loss and cancel on Escape or loss of editability. The client
does only the shared syntax check. Errors use temporary non-modal
configuration-heading feedback. An open choice keeps its menu data
stable through FLTK's nested event loop.

The controller resource caption is updated to describe read-write
access. No controller logic, wire protocol, injected DLL or runtime
dependencies change. The portable SettingViewTest passed with GCC
at -O2, C++17, -Wall -Wextra -Wpedantic -Werror and with Clang at -O1
under AddressSanitizer and UndefinedBehaviorSanitizer, also with
warnings as errors. All seven test-source Git blob hashes matched the
staged tree. The test is included as rpr_setting_view_test in CTest.
The full CTest suite and native FLTK build were not run in the
development container; FLTK and direct GitHub access are unavailable.
Native widget interactions, actual remote writes and multi-peer
convergence remain validation tasks. Checkbox press state and choice
popup state are both protected against snapshot updates until the
native interaction finishes; current access is checked in callbacks.

## December 14–15, 2026: Phase D native gameplay validation

The maintainer built and used the interactive Linux client with the Windows
controller. The first Phase D screenshots exposed caption overdraw; the
presentation-only follow-up (`05ff662`) gives dynamic configuration captions
and heading an opaque background. The maintainer subsequently reported
successful remote interaction and a long gameplay session without problems.

The supplied State Changes capture for Death Stranding 2 records:

- Controller built December 14 at 23:04:18; source tag
  2026-12-11.98-legacy-tag-continuity, IPC protocol 32; Streamline 2.11.1.0.
- Target acquired at 23:12:27, December 14, and exited at 04:18:11,
  December 15: 5 hours, 5 minutes, 44 seconds.
- 289 logged FG state records and 1,428,845 summarized repeated calls,
  totaling 1,429,134 FG SetOptions calls. All logged FG state records
  report result 0; repeats are summarized rather than individually logged.
- 140 Synthetic FG intervention activations and 140 native baseline
  validations, followed by feature unload/intervention disable and exit 0.
- Configuration experiments at 00:50–00:52 armed Reflex limit/Boost changes
  and changed FG multiplier settings. Subsequent FG state records reflect
  the 2X/3X edits; no subsequent Reflex setter is recorded to establish
  game-side consumption of the armed Reflex changes.

This is maintainer-reported native usability validation with corroborating
controller capture, not a network trace, quantified overhead measurement
or exhaustive control/permission test matrix. It does not independently
establish generated frame output or continuous connectivity. No fresh
native compilation or runtime tests were performed by the documentation
reviewer.

## December 17, 2026: Native Windows client validation

The maintainer built the controller and RPR as native Windows x64
applications using Visual Studio 2022. A screenshot at idle showed the
controller listening with one connection and RPR connected with read-write
permission over unencrypted TCP; the initial configuration, operational
labels and acquisition state agreed. This establishes successful Windows
compilation, launch, connection, permission assignment and initial snapshot
presentation. It is not a report of extended Windows gameplay, a complete
permission/edit regression matrix or a dependency audit.

## Remaining release work

- Preserve default-enabled compilation and explicit listener startup.
  Rebuild when changing the validated per-user Remote Support property;
  the scripted MSBuild override remains supported.
- Complete final Release binary packaging and verify dependencies, and
  perform targeted simultaneous editing and remaining lifecycle/permission/focus
  regression tests as needed.
- v1.2.0 includes the Windows client binary; the Linux source build remains
  supported. Portable Linux packaging can be revisited separately.

## Deferred scope

Graphical live log viewing is implemented in the client-only follow-up
below. Structured FG Inputs remain later work. Neither the log transport
nor its presentation adds graphics observation, capture
instrumentation or DLL IPC changes. Local presentation controls remain local.
FG input state will be a separately replaceable observation, not text
history or an expansion of the configuration snapshot. Target selection/acquisition, peer management from the
client, hotkeys, local presentation preferences, automatic reconnection,
persistent credentials and general conflict arbitration remain outside
the configuration milestone. The desired distribution remains a native
single-file companion where practical, without an installation service
or external GUI runtime.

## December 15, 2026: Local build-feature selection

The controller's native XML property-page schema declares a Boolean
Remote Support setting with UserFile persistence and no configuration
condition. The existing ignored .vcxproj.user file is intended to retain
local preferences; the tracked default remains true. MSBuild evaluates
properties and imports before item definitions and items, so the normal
C++ targets' user-file import is used rather than adding a duplicate
explicit import. The existing property controls the C++ and resource
compiler definitions, remote-only libraries, and ExcludedFromBuild
metadata on RemoteListener.cpp. All source/header entries remain visible
in the project. The dialog resource is now conditionally compiled.
Native IDE evaluation, actual exclusion, persistence and both build
variants remain to be tested; no runtime code or protocol changes.


## December 18, 2026: Transport refactor validation checklist

No C++ builds or runtime tests were performed by the editing session.
The existing v4 testing records above are not v5 results.

On December 19 the maintainer reported testing complete and accepted the
transport branch for integration. The supplied loopback inspector output
confirmed initial state, read-only to read-write approval, live log text
for changes to Bootstrap Only and Raw Debug, and a separate snapshot for
each corresponding configuration change without duplicate snapshots.
This is not a measured performance result or a reported exhaustive
multi-peer, timeout or cross-platform test matrix.

Retain the following checklist for future regression testing:

- Build the controller with Remote Support enabled and disabled, and
  rebuild the native Windows and Linux clients using protocol v5.
- Confirm the existing approval, permission changes, setting transactions,
  configuration synchronization, acquisition and disconnection behavior.
- Leave a configuration-only client connected and idle beyond 20 seconds;
  verify it continues responding. Stop one client process temporarily or
  disconnect its network and verify only that connection times out.
- Use the inspector with and without `--live-log` after local approval.
  Check that the first snapshot arrives in both modes; only the subscriber
  receives future text. Test two viewers, one joining mid-session, and
  confirm no replay and identical chronological text thereafter.
- Exercise State Changes, Bootstrap Only and a short Raw Debug run.
  Confirm local text and capture behavior are unchanged, and a deliberately
  stalled log consumer does not block the other viewers or controller.
  Verify Clear and history trimming do not replay old text.
- Run the existing core/settings/inspector tests if desired; new cases cover
  fragmented/coalesced ping, log and setting result frames, maximum frame
  length, invalid direction, duplicate ping, version and UTF-8 rejection.
- Performance is not measured yet. The bounded host work and absence of
  new game-process work are source-level design properties.


## December 19, 2026: Native client Log page

The client-only follow-up places Configuration and Log in a native FLTK
tab group below the existing operational pane and splitter. Configuration
panel layout, editing, availability and stale-state behavior are retained.
The reusable `Remote/LogPane.h` owns its native read-only display, buffer,
local toolbar and bounded history. `ClientWindow` latches the subscription
for the current connection and supplies a reusable text batch to the
existing 50 ms poll. No additional network timer, protocol message,
controller/DLL code, runtime dependency or synchronization path is added.

History is retained until Clear, bounded trimming or process exit.
The 2 MiB UTF-8 cap (not an estimate of total process memory) and coarse
prefix removal limit the work of FLTK's wrapped-text layout. Undo is off.
CRLF is normalized to LF, including across batches. Native selection and
copy are available; the view requests tail scrolling only when already
at the end and not selecting text or holding the pointer. No synthetic
diagnostic lines or connection separators are inserted.

Source review only; the maintainer owns compilation and runtime testing.
Suggested focused checks:

- Build the Windows and/or Linux client with the existing FLTK 1.4.5
  toolchain. The existing v5 controller is sufficient.
- Stay on Configuration through approval; switch to Log and produce a
  new diagnostic. No earlier history should be replayed. Check both
  read-only and read-write sessions, including configuration edits.
- Switch back to Configuration and produce more text, then revisit Log.
  Check chronological accumulation, disconnect/reconnect from both tabs,
  retained previous text, and new live-only subscription behavior.
- Scroll upward or select text during active output; verify new text
  does not drag the reader to the end. Scroll back to resume following.
  Exercise Clear, native copy, text zoom, Ctrl+wheel and Word Wrap.
- Resize and drag the splitter with either tab visible; verify existing
  panel scrolling, keyboard navigation, focus-loss edits and stale-state
  rendering. Briefly exercise Raw Debug with a longer history to assess
  client responsiveness and bounded trimming.
- Verify Clear has no effect on the Controller log or other viewers.
  Compare visible text against the controller/inspector apart from LF
  normalization and the client-side retention limit.

The local Controller diagnostics tabs and actual FG input collection
are deliberately not part of this branch.

### Windows Raw Debug scroll correction

The maintainer reported that the initial client could jump toward the
oldest text, update its scrollbar without visibly updating text, and
stall intermittently during selection or sustained Raw Debug.

Source review of pinned FLTK 1.4.5 found two relevant implementation
details: wrap-to-bounds recalculation revisits the whole buffer, and
wrapped line counts above 16 KiB are estimated rather than exact.
The native modification callback also performs wrap calculations for
selection-only restyling. Because the network poll runs on the same
thread as the display, those costs can delay receiving messages; the
reported behavior alone does not establish a network transport fault.
The existing sender uses nonblocking sockets, TCP_NODELAY and bounded
per-peer sends. No changes are made to the sender or receive protocol.

The Log display now indexes visual row starts, using the same FLTK
measurement routine as its native text renderer and a fixed pixel wrap
margin derived from the allocated view width. Appends index only the
last unfinished physical line and new text. Prefix eviction adjusts
retained offsets and the paused byte anchor; width, wrap and wrapped
font size changes require a reflow. Selection-only changes request
redraw of the selection rather than updating the row index. The log
retains native UTF-8 text, clipboard, scrollbars and mouse selection;
no artificial newlines are inserted for wrapping. The subclass uses
protected FLTK 1.4.5 text-display internals, so recheck this adapter
when upgrading FLTK.

Follow is now explicit, defaults on, and is disabled by scrolling away
or clicking/selecting text. Ctrl+End or checking Follow jumps to live
output, and selecting the bottom via the scrollbar without a text
selection also resumes. Clear resets the history, index, viewport and
Follow. The unchanged 2 MiB text cap excludes the row-index memory;
the thumb naturally becomes small once there are many screenfuls.

Rebuild only the client and exercise the maintainer's Windows Raw Debug
scenario, both with wrapping enabled and disabled. Confirm selection,
copy, scrolling in both directions, Ctrl+End/Follow, Clear during capture,
trim while paused and while following, zoom and resizing of a full
history. If ingress still stalls, compare with a simultaneously
subscribed inspector or the local Controller log before changing
transport scheduling. The correction has had source review only.

### Maintainer follow-up

The maintainer reported that the corrected Windows client remained extremely
responsive, even under sustained Raw Debug. Following the tail continued to
show new diagnostics rapidly. At the oldest retained text, the view stayed
stationary for several seconds, then advanced when older history was evicted;
this is consistent with the existing batched prefix eviction, not evidence
of an ingress stall. The final Follow toolbar spacing adjustment still needs
visual confirmation. The client follow-up was accepted and merged to main.
The local Controller Follow correction is separate and awaits its own native
validation.


## FG input state transport (v6)

The acquisition-time checkbox is field ID 30, first 30 IDs unchanged. The
new checkbox is appended to the checkbox byte array, preserving choice
identities and their relative ordering. Only explicitly subscribed approved
peers receive current-state reports, independently of live text and capture
mode. A report is sampled once on demand per poll, coalesced by its serialized
semantic representation, and buffered in a small fixed frame per peer.
Connection and Stream support a separate optional report destination; the
native graphical client does not request it until the presentation branch.
The inspector and source-only decoder fixtures support the v6 messages.

Validate with matching native builds and the Python inspector. Exercise
simultaneous log / status subscriptions, idle / target transitions, permission
and acquisition lock behavior, fragmented/coalesced frames, slow peers,
status disabled, native-only and Synthetic FG observations. No native build,
decoder test or runtime benchmark was run for this checkpoint.

### Deferred transport considerations (December 21, 2026)

- **FG Input Status subscription:** the graphical client currently subscribes
  on its first visit to FG Inputs and retains the subscription until
  disconnect. Unlike the chronological log, input status represents current
  state only. The planned demand-driven branch should make that subscription
  reversible when the user switches pages, with multiple peers sharing the
  same collector. Reuse the existing poll rather than introducing network
  threads or a timer. Do not stop the ordinary Log subscription on a tab
  switch or alter capture mode. The Controller remains authoritative for
  global diagnostic authorization; read-only peers may request authorized
  observations but not alter the global setting. See the
  [FG input status design](../docs/FgInputStatus.md).
- **Live log throughput:** keep the existing bounded per-peer send work and
  nonblocking sockets. Raw Debug plus Trace FG Inputs at high event rates
  could exceed the current per-poll log budget (up to eight log frames, about
  32 KiB, per nominal 50 ms poll). An overrun currently disconnects the peer.
  Investigate separating log overrun from administrative connection loss
  only if usage or profiling warrants it; an explicit history gap would be
  preferable to silent loss. Compare Controller CPU time and delivery under
  realistic load before changing budgets, buffering or protocol behavior.
  Favor bounded memory over additional CPU work, without waiting on a slow
  peer or adding work to the game thread. No transport change is made here.

## December 22, 2026: routed IPv4 and hostname destinations

Remove the former loopback/RFC 1918 endpoint and peer-admission restrictions.
The Controller enumerates local IPv4 unicast addresses and accepts numeric
local binds; the OS still validates ownership of a bind address. The
Remote host field accepts IPv4 literals or DNS hostnames. Name resolution
uses the OS IPv4 resolver once, synchronously on explicit Connect; a
hostname uses the first usable IPv4 result. Numeric addresses bypass it,
and the nonblocking TCP connect deadline starts after resolution.
No DNS work is added to the Controller, game, idle polling or wire protocol.
Listening remains off at startup; non-loopback listeners require explicit
per-peer approval, with existing capacity and deadline rules unchanged.
TCP remains unencrypted; firewall/routing and network trust are operator
decisions. Endpoint and admission fixtures updated; native builds and
routed connection validation remain with the maintainer.

## December 23–24, 2026: Reflex Force Apply validation (v7 / IPC 34)

The maintainer verified the one-shot action with a modern Streamline
request in Death Stranding 2 and a native NVAPI request in God of War
(see [Test Findings](../docs/TestFindings.md#reflex-force-apply-validation-december-2324-2026)).
The branch closeout checks included restoring the game's limit by removing
the override, changing Force Boost independently, explicit Bootstrap Only
logging, a Remote-initiated action, and clearing readiness across target
exit/relaunch. The maintainer also confirmed that switching peer access
between read-only and read-write updates control availability correctly.
The Controller remains authoritative; a read-only peer cannot invoke
Force Apply, and Accepted reports thread creation rather than a driver
result. The portable tests do not independently establish live driver
behavior or measure game-thread overhead. The fixed action was Reflex-only
at this checkpoint. FG Force Apply is added experimentally in the IPC 35 /
Remote v8 branch, using the same Controller authority.
