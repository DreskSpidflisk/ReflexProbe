# ReflexProbe Remote protocol v13 (development)

This is an independent versioned protocol, not the controller/DLL IPC
protocol. Configuration edits are accepted only from approved read-write
peers; the native client GUI exposes those edits. The server binds an
explicitly chosen local IPv4 address or all IPv4 interfaces (0.0.0.0),
and a TCP port (default 52191), only after Start Listening. Public and
private IPv4 peers are accepted under the same approval rules. The wildcard
is not a client destination. The client resolves DNS hostnames to IPv4
once per explicit connection attempt; this does not change the wire format.

Up to eight connections are retained, including at most four pending
peers and at most one pending peer per source IPv4 address. A pending
peer receives no application data until local approval; the deadline
is 120 seconds from acceptance. A loopback listener may automatically
approve one read-only connection at a time; additional connections
require approval. Denial, expiry and local disconnect close individual
peers. Stop Listening closes every peer and the listener.

Local approval is not cryptographic authentication. TCP traffic is
unencrypted, and the source address is not proof of identity. Network
security is the operator's responsibility. Pending peers and approved
peers that have not received an initial snapshot cannot send application
data. Read-only requests with valid framing are denied without changing
configuration. Malformed messages and a second outstanding setting request
disconnect the offending peer. Pongs and a log subscription may coexist
with a setting transaction.

## Framing

TCP is a byte stream; reads and writes can be fragmented or coalesced.
All integers are unsigned, little-endian, and explicitly serialized.
The fixed 12-byte header is:

| Offset | Size | Field |
| --- | ---: | --- |
| 0 | 4 | ASCII magic RPR1 |
| 4 | 2 | Protocol version (13) |
| 6 | 2 | Message type (see table below) |
| 8 | 4 | Payload length in bytes, 1–4096 |

| Type | Direction | Payload |
| --- | --- | --- |
| 1 | Controller → client | Configuration snapshot |
| 2 | Client → Controller | Setting request |
| 3 | Controller → client | Setting result |
| 4 | Controller → client | Ping, nonzero u32 sequence |
| 5 | Client → Controller | Pong, same u32 sequence |
| 6 | Client → Controller | Live log subscription, one byte with value 1 |
| 7 | Controller → client | Newly emitted UTF-8 log text, 1–4096 bytes |
| 8 | Client → Controller | FG input status subscription, one byte with value 1 |
| 9 | Controller → client | Structured FG input status report, 5–541 payload bytes |

The receiver must reject unsupported versions/types, invalid lengths,
truncated frames, malformed UTF-8 and malformed snapshot fields.
There is no client hello: the server sends the initial approved snapshot
and the client checks its version before issuing any requests. The server
checks the version of every inbound frame.
Versions 1 through 13 are mutually incompatible; rebuild both ends together.
The released v1.2.0 binaries use protocol v4. Version 6 appends one checkbox
to the v5 snapshot checkbox array and adds independent FG status messages.
Existing setting IDs are unchanged; FG Input Status is field ID 30.
The Controller/DLL IPC advanced from 32 to 33 for that release.
Version 7 adds one Reflex Force Apply availability byte before access,
and a fixed action as field ID 31 (IPC 34). Experimental v8 added FG Force Apply
readiness and field 32 (IPC 35). Main's v9 added Suppress Sleep as field 32,
preserving Count Sleep field 3 (IPC 36). Combined development v10 preserves
main's field 32 and moves the FG Force Apply action to field 33. Both readiness
bytes and all 26 checkboxes are present (IPC 37). Version 11 adds
FG mode choice value 2 (Off), keeping all field IDs and snapshot sizes
unchanged; Controller/DLL IPC is 38. Version 12 inserts the multiplier ceiling byte before access (IPC 39).
Version 13 extends the FG status resource arrays from 8 to 15 entries (IPC 40); configuration, settings and authorization are unchanged. These protocol versions are incompatible.

## Snapshot payload

Fields follow each other without padding, in the exact order below.

1. Acquisition state: u8 (0 Idle, 1 Watching, 2 Active).
2. Twenty-six checkbox bytes, each containing bit 0 = checked and
   bits 1–7 = availability reason code. Order:

       reflexProbing, overrideEnable, forceBoost, countReflexSleep,
       fgProbing, fgForceAutoOn, fgMultiplierOverride, fgOverrideOff,
       fgMenuOverride, fgMenuOff, fgMenuOn, fgRetentionOverride,
       fgRetentionOff, fgRetentionOn, fgGetState, fgInputTrace,
       fgSyntheticInputs, fgDetailedDiagnostics, presentationProbing,
       presentationSyncOverride, presentationTearingOverride,
       presentationTearingOff, presentationTearingOn, enableHotkeys, fgInputStatus, suppressReflexSleep

   The hotkey field retains its wire position while the control is
   temporarily disabled and hidden in both applications.

3. Five choices, each a u8 selected index (255 = no selection) followed
   by a u8 availability reason code (0–127). Order:

       overrideRefreshChoice, fgMultiplierChoice, fgOffModeChoice,
       presentationSyncChoice, captureMode

   FG multiplier index 0 corresponds to 2X; capture mode indices are
   State Changes, Raw Debug, Bootstrap Only. Refresh choice indices
   refer to the list below. FG mode indices are 0 = On (After Success),
   1 = On (Always), 2 = Off. Presentation choices are 0–4.
4. u32 overrideRefreshHz (0 = Custom).
5. u8 refreshChoiceCount (0–11), then that many u32 refresh choices,
   in displayed order (0 = Custom).
6. u8 overrideFpsAvailability reason code (0–127).
7. Six UTF-8 strings, each preceded by its u16 **byte** length, with no
   terminating NUL. An empty string has length zero. Order:

       overrideFps, reflexLabel, fgLabel, presentLabel,
       syntheticLabel, wrappedLabel

8. u32 wrapped-function inventory bitmask. The shared inventory identities
   and names are defined in Common/WrappedFunctions.h; bit positions match
   the existing controller/DLL inventory. Unknown bits remain visible as
   unnamed entries. No request is needed to display the inventory.
9. u8 Reflex Force Apply availability (0 disabled, 1 enabled). Other
   values are invalid. This is the native Controller button state, not
   peer authorization; read-only peers must not invoke the action.
10. u8 FG Force Apply availability (0 disabled, 1 enabled). Other values
    are invalid. Like Reflex readiness, this is Controller state, independent
    of peer authorization.
11. u8 FG multiplier ceiling (4 or 6). The selected multiplier index must fit the ceiling (or be 255). Pending discovery and idle report 6; the DLL provisionally caps high overrides to 4 until verified. A restricted client must show 5X/6X as unavailable.
12. u8 assigned connection access (1 Read-only, 2 Read-write). Other
   values are invalid; pending peers do not receive snapshots. The
   permission is authoritative server state, not a client request.
   Changing only access produces a new snapshot for that peer.
   Version 3 added exactly one payload byte to v2. Versions 4 and 5 retain
   the entire v3 snapshot payload unchanged; v6 adds the status checkbox.
   v7 inserts the Reflex Force Apply byte before access; v8 inserts the
   FG Force Apply byte between Reflex readiness and access. v9 appends Suppress
   Sleep to the checkbox array. v10 combines both additions. v12 inserts the multiplier ceiling before access.

Availability reason codes: 0 = available, 1 = unavailable (configuration
prerequisite), 2 = locked (acquisition lifecycle), 3–127 reserved for future
non-editable reasons. An unknown reason is treated as unavailable without
rejecting the frame. The controller uses the same decision for native
control enablement and the published reason; prerequisites take precedence
when a setting would be disabled even while idle. No per-setting bytes
were added in v2; the inventory added exactly four payload bytes.

The FPS string is visible edit text, not necessarily a committed policy.
Dropdown indices report accepted selections, not temporary hover
highlights while a native list is open. Capture mode reports the
controller's committed capture mode. Other state continues updating
while a list is open.
Checkboxes include their actual forced/disabled state. Operational labels
are the actual controller strings, not independently inferred state.
No process identifiers, paths, executable arguments or log history are
included in the configuration snapshot. This is not a native C++ structure or a generic RPC format.

## Configuration messages

The shared schema in Common/RemoteSettings.h encodes one explicit edit
at a time. Field IDs are the stable Common/ControlDescriptions.h IDs,
not positions in the client layout. The hotkey field and radio
continuations are not requestable. Reflex and FG Force Apply are the two fixed
actions that can invoke an API in the current target. Target selection,
acquisition, arbitrary strings and general command messages remain excluded.

A type 2 payload begins with a nonzero u32 request ID and a u8 field
ID. A scalar value follows as a u32 (payload length 9):

- Checkbox or logical radio: 0 = Off, 1 = On; a radio uses the pair's
  Off field ID and sets the pair as one logical operation.
- Refresh: actual Hz, 0 = Custom; the controller must check membership
  in its current refresh choices.
- FG multiplier: actual multiplier 2–6, not exceeding the current Controller ceiling. Stale requests beyond it are rejected.
- FG mode (field 26): 0 = On (After Success), 1 = On (Always), 2 = Off.
  Off is not available when Synthetic FG is effectively selected (both
  probes and Synthetic checked). The Controller rejects it even from a
  stale read-write client. Field 7 remains the mode override checkbox.
- Sync interval: 0–4.
- Capture mode: 0 = State Changes, 1 = Raw Debug, 2 = Bootstrap Only.
- Reflex Sleep Count (field 3) and Suppress (field 32): independent 0/1 values, live only if wrapping was requested at acquisition. The Controller supplies availability; read-only clients cannot edit.
- Reflex Force Apply (field 31): 1 = press; all other values invalid.
- FG Force Apply (field 33): 1 = press; all other values invalid.

For FPS (field 29), the remaining payload is 1–63 ASCII bytes, a
nonnegative decimal spelling (optional leading + and decimal exponent).
There is no terminator. The codec checks syntax and length only;
controller-side numeric finiteness, policy validation and application
are mandatory. No partial input is transmitted.

Type 3 has a fixed five-byte payload: the same u32 request ID, then
a u8 outcome: 0 Accepted, 1 Unchanged, 2 Denied, 3 Unavailable,
4 Locked, 5 InvalidValue, 6 Failed. The result reports a controller
decision, never a guarantee of effective game-side state.

For either Force Apply action, Accepted means the Controller created the existing
one-shot target thread, not that the API or driver accepted the call.
Failed means thread creation failed; Unchanged means no change remains
pending; Unavailable means there is no eligible target/request/entry;
Locked means the thread is already running, the button has not settled,
or the ordinary local UI edit lock applies. Read-only peers receive Denied.
The Controller rechecks eligibility at execution, regardless of the
client's snapshot. API results and subsequent status are reported through
the existing log and operational labels, not a new network message.

Current peer access and control availability are checked at execution
time, dynamic values are validated and existing native setting commit
paths are used. Malformed messages disconnect the peer; well-formed
requests that fail dynamic validation receive InvalidValue. Native
configuration dropdown browsing and modal dialogs temporarily produce
Locked to avoid committing transient local UI state. Remote validation
and allocation failures do not open modal warnings. The FPS edit is
committed even if its visible text matches, since visible text may not
yet represent committed policy.

A requester receives an authoritative snapshot before its correlated
result (including no-op and rejected edits); other peers receive normal
change-driven snapshots. The snapshot reflects the latest controller
state, including any other edits accepted in the same poll. IDs are
connection-local; one outstanding request per client, no replay or
queued edits on disconnect. The last accepted edit wins. An Accepted
result is not an assertion that a later edit has not already superseded
that value, nor that the game has adopted the policy.

## Heartbeat

After the initial snapshot has been submitted to TCP, the controller
schedules the first ping in five seconds. An approved peer must echo
the nonzero little-endian sequence in a pong. Only one ping is outstanding;
an unsolicited, duplicate or mismatched pong is invalid. The server
schedules the next ping five seconds after the previous ping was queued,
but waits for its response before starting another. Heartbeats are
independent of settings and log traffic.

A ping not answered within 15 seconds from queuing disconnects that peer.
A ping pending submission for five seconds also disconnects that peer.
The native client disconnects when 20 seconds elapse from its initial
snapshot or last valid ping without another ping. Pending approval is
not subject to the established-session heartbeat.

## Live log

An approved read-only or read-write connection can send type 6 once,
after receiving its initial snapshot. This subscribes that individual
connection until disconnect; a duplicate subscription is invalid. There
is no acknowledgement packet, history replay, compression, disk capture
or implicit subscription on a configuration-only connection. The v5
FLTK client opts in when its Log tab is visited during a connection; it
continues receiving until disconnect even after changing tabs. The
development inspector can also opt in with `--live-log`.

Type 7 is the exact newly formatted diagnostic text from
`AppendLiveStatus`, converted from UTF-16 to UTF-8 (including timestamps
and original CR/LF). Each frame is valid UTF-8 without embedded NUL;
a frame need not coincide with a line or an original append. Concatenate
the payloads in order. Text is not reinterpreted as settings or commands.
Log messages may include identifying information already displayed by
the local controller. Local history replay, log trimming and Clear's
startup replay are not sent. Capture mode controls which text is emitted
in the first place; subscription does not alter capture mode.

The host allocates a single shared queue on the first subscription:
256 sealed frame slots and one writable slot (approximately 1 MiB).
An existing partial batch is sealed before admitting a new subscriber,
so the new subscriber starts with future text. Each peer has an independent
sequence and byte offset. Frames are immutable once sealed; if they are
superseded in the ring before a peer finishes sending, that peer is
disconnected rather than silently losing text. The queue is released
when the last subscriber is disconnected. No per-line/per-peer heap
allocation or conversion occurs. The host stops conversion when every
subscriber has overrun; oversized or unconvertible text ends affected
subscriptions without altering the local log.

## Delivery

The controller sends each approved peer an initial snapshot and then
complete snapshots when that peer's serialized representation differs
or a request result needs a preceding snapshot. It samples using the
existing nominal 50 ms controller timer while listening, including idle.
No snapshot is encoded without an approved peer ready for a new frame.
The common controller view is read and serialized at most once per tick;
the trailing access byte is set per peer.

Network operations are nonblocking and bounded: at most one accept and
one receive per occupied slot per tick, one setting transaction per peer
per tick, and at most one snapshot/result scatter-gather send, one ping
send, one FG status send and eight log-frame sends per approved peer per tick. The starting
slot rotates. A partial frame (or snapshot/result group) finishes before
another begins. A due ping and current configuration take precedence
over new FG status frames, followed by new log frames. Accepted TCP bytes cannot be reordered.

No networking worker thread, mutex, second timer or queue of superseded
configuration/status snapshots. Each peer retains one fixed snapshot
packet (maximum 4,108 bytes), two 80-byte request/result buffers, a small
heartbeat frame, one fixed FG status frame and log cursors. The common snapshot candidate is shared.
A partial inbound frame or pending outbound frame exceeding five
seconds disconnects only that peer. Kernel-buffered bytes do not prove
application responsiveness; heartbeat covers the established session.

The client performs at most eight bounded receives per existing poll,
stopping at the first would-block. Configuration, result, heartbeat and
optional text and FG input state are processed independently, maintaining the request/result
correlation across read boundaries. An unanswered setting request times
out after 15 seconds; its outcome may be unknown, and it is never
retried automatically. Connection loss marks state stale; reconnect
explicitly. Initial TCP connection and approval deadlines remain five
and 125 seconds respectively.

## FG input status

Type 8 is an independent, connection-scoped subscription by an approved
read-only or read-write peer after its initial configuration snapshot. Payload
is exactly one byte with value 1. A duplicate or malformed subscription is
rejected. It never changes the FG Input Status checkbox or acquisition policy.
A requester may edit checkbox field 30 through the existing typed setting
path only with read-write access while acquisition controls are unlocked.

Type 9 carries the latest coherent observation, including Disabled or Waiting.
It sends a complete report on subscription and subsequently only when the
serialized semantic data changes. Frame numbers and timestamps are internal
correlation/freshness evidence, not wire delta keys. There is no history or
requirement to deliver intermediate states.

All multi-byte values are unsigned little-endian. Payload prefix (5 bytes):

- u8 activity: 0 Disabled, 1 Waiting, 2 Observed.
- u8 flags: bit 0 observation gap, bit 1 viewport capacity exceeded.
- u8 viewport count, 0–8.
- two u8 evidence values: latest process-wide frame-token game/effective
  observations (not correlated to a viewport).

Each viewport then occupies exactly 67 bytes, in this order:

- u32 viewport ID, u8 flags: bit 0 accepted FG SetOptions seen, bit 1
  explicit frame identity known, bit 2 frame-tagged observation seen,
  bit 3 legacy tag observation seen.
- two u8 values: game/effective constants for the explicit frame (or latest
  constants if no frame tags have been seen).
- fifteen game/effective u8 pairs for the latest explicit tagged frame.
- fifteen game/effective u8 pairs for the latest uncorrelated legacy tags.

Both resource arrays use order: depth, motion vectors, HUD-less color,
UI color and alpha, linear depth, high-resolution depth, backbuffer tag,
UI alpha, albedo, specular albedo, normal / roughness, color before
transparency, specular hit distance, subsurface scattering guide and
responsivity mask. Value bits 0–2 encode 0 Unknown, 1 Game, 2 No native pointer,
3 Synthetic, 4 Backbuffer tag only. Bits 3–4 encode declared lifetime
(0 Unknown, 1 Only now, 2 Until evaluate, 3 Until present). Bit 5 means
last observation is at least 1000 ms old; bits 6–7 are reserved zero.
Unknown carries neither lifetime nor stale. Synthetic is not valid in the
game column. Constants and tokens have no resource lifetime. Backbuffer
tag only is valid solely for the backbuffer row: final color may be supplied
via Streamline's swap chain without a tagged resource pointer.

Report sizes must exactly match the count; duplicate viewport IDs, invalid
enums/flags, inconsistent scope, or unsolicited status are rejected.
Only successful submissions establish positive evidence. The data describes
API observations, not actual resource validity at Present or DLSS-G consumption.

The Controller lazily samples at most once per existing Remote poll when a
subscribed peer can accept a new frame. A busy writer defers publication,
not the game. Each peer retains at most one 553-byte FG status frame and
offset; complete a pending frame before any other outgoing frame, keep
the existing five-second send deadline, then coalesce to the current report.
A stalled subscriber never blocks other peers; no status encoding or
transmission occurs without an FG status subscription.
