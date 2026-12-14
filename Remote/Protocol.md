# ReflexProbe Remote protocol v4 (development)

This is an independent versioned protocol, not the controller/DLL IPC
protocol. Configuration edits are accepted only from approved read-write
peers; the native client GUI remains observation-only for now. The server binds an explicitly chosen loopback,
RFC 1918 IPv4 address or all IPv4 interfaces (0.0.0.0), and a TCP port
(default 52191), only after Start Listening. Accepted peer addresses
remain limited to loopback and RFC 1918 IPv4. The wildcard is not a
client destination.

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
configuration. Malformed requests and pipelined requests disconnect the
offending peer.

## Framing

TCP is a byte stream; reads and writes can be fragmented or coalesced.
All integers are unsigned, little-endian, and explicitly serialized.
The fixed 12-byte header is:

| Offset | Size | Field |
| --- | ---: | --- |
| 0 | 4 | ASCII magic RPR1 |
| 4 | 2 | Protocol version (4) |
| 6 | 2 | Message type (1 = snapshot, 2 = setting request, 3 = setting result) |
| 8 | 4 | Payload length in bytes, 1–4096 |

The receiver must reject unsupported versions/types, invalid lengths,
truncated frames, malformed UTF-8 and malformed snapshot fields.
There is no client hello: the server sends the initial approved snapshot
and the client checks its version before issuing any requests. The server
must check the version of every request when request handling is enabled.
Versions 1 through 4 are incompatible; rebuild both ends together.
Phase C integrates message types 2 and 3 in the controller and client
connection layer; FLTK interaction remains a separate milestone.

## Snapshot payload

Fields follow each other without padding, in the exact order below.

1. Acquisition state: u8 (0 Idle, 1 Watching, 2 Active).
2. Twenty-four checkbox bytes, each containing bit 0 = checked and
   bits 1–7 = availability reason code. Order:

       reflexProbing, overrideEnable, forceBoost, countReflexSleep,
       fgProbing, fgForceAutoOn, fgMultiplierOverride, fgOverrideOff,
       fgMenuOverride, fgMenuOff, fgMenuOn, fgRetentionOverride,
       fgRetentionOff, fgRetentionOn, fgGetState, fgInputTrace,
       fgSyntheticInputs, fgDetailedDiagnostics, presentationProbing,
       presentationSyncOverride, presentationTearingOverride,
       presentationTearingOff, presentationTearingOn, enableHotkeys

   The hotkey field retains its wire position while the control is
   temporarily disabled and hidden in both applications.

3. Five choices, each a u8 selected index (255 = no selection) followed
   by a u8 availability reason code (0–127). Order:

       overrideRefreshChoice, fgMultiplierChoice, fgOffModeChoice,
       presentationSyncChoice, captureMode

   FG multiplier index 0 corresponds to 2X; capture mode indices are
   State Changes, Raw Debug, Bootstrap Only. Refresh choice indices
   refer to the list below. Off-mode and presentation choices use their
   existing local UI order.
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
9. u8 assigned connection access (1 Read-only, 2 Read-write). Other
   values are invalid; pending peers do not receive snapshots. The
   permission is authoritative server state, not a client request.
   Changing only access produces a new snapshot for that peer.
   Version 3 added exactly one payload byte to v2. Version 4 retains
   the entire v3 snapshot payload unchanged.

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
included. This is not a native C++ structure or a generic RPC format.

## Configuration messages

The shared schema in Common/RemoteSettings.h encodes one explicit edit
at a time. Field IDs are the stable Common/ControlDescriptions.h IDs,
not positions in the client layout. The hotkey field and radio
continuations are not requestable. No target or acquisition actions,
arbitrary strings, or general command messages are defined.

A type 2 payload begins with a nonzero u32 request ID and a u8 field
ID. A scalar value follows as a u32 (payload length 9):

- Checkbox or logical radio: 0 = Off, 1 = On; a radio uses the pair's
  Off field ID and sets the pair as one logical operation.
- Refresh: actual Hz, 0 = Custom; the controller must check membership
  in its current refresh choices.
- FG multiplier: actual multiplier 2–6.
- FG Off mode: 0 = After Success, 1 = Always.
- Sync interval: 0–4.
- Capture mode: 0 = State Changes, 1 = Raw Debug, 2 = Bootstrap Only.

For FPS (field 29), the remaining payload is 1–63 ASCII bytes, a
nonnegative decimal spelling (optional leading + and decimal exponent).
There is no terminator. The codec checks syntax and length only;
controller-side numeric finiteness, policy validation and application
are mandatory. No partial input is transmitted.

Type 3 has a fixed five-byte payload: the same u32 request ID, then
a u8 outcome: 0 Accepted, 1 Unchanged, 2 Denied, 3 Unavailable,
4 Locked, 5 InvalidValue, 6 Failed. The result reports a controller
decision, never a guarantee of effective game-side state.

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

## Delivery

The controller sends each approved peer an initial snapshot and then
complete snapshots when that peer's serialized representation differs
or a request result needs a preceding snapshot. It samples using the existing nominal 50 ms controller timer
while listening, including idle. No snapshot is encoded
without an approved peer that is ready for a new frame. The common
controller view is read and serialized at most once per tick; the
trailing access byte is set per peer.

Network operations are nonblocking and bounded to at most one accept
per tick, one receive per occupied slot, one complete request per peer
per tick and one scatter/gather send per approved peer. The starting
slot rotates. No worker thread or second timer is created. Each peer
retains one fixed-size snapshot packet (maximum 4,108 bytes) and two
80-byte request/result frame buffers. The common temporary candidate is
shared. Partial frames are immutable. A result can follow its snapshot
in the same send, and an existing partial snapshot is completed first.
Newer state is not queued; the next complete snapshot reflects current
state and access. A partial inbound request or outbound packet exceeding
five seconds disconnects only that peer. The native client abandons an
unanswered request after 15 seconds by disconnecting; its outcome may be
unknown, and it is never retried automatically. TCP may buffer accepted
bytes in the OS.

The client treats connection loss as stale state and must explicitly
reconnect. No heartbeat or automatic reconnection is implemented.
The native client has a five-second TCP connection deadline and a
separate 125-second initial snapshot/approval deadline. An idle
connection is not proof that the remote application is responsive.
