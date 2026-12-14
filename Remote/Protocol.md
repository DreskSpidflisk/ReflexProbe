# ReflexProbe Remote protocol v3 (development)

This is an independent versioned protocol, not the controller/DLL IPC
protocol. It is currently observation-only, including for peers assigned
read-write access. The server binds an explicitly chosen loopback,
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
security is the operator's responsibility. No client application data
is accepted in v3, regardless of assigned access; sending any bytes or
closing the connection disconnects that peer.

## Framing

TCP is a byte stream; reads and writes can be fragmented or coalesced.
All integers are unsigned, little-endian, and explicitly serialized.
The fixed 12-byte header is:

| Offset | Size | Field |
| --- | ---: | --- |
| 0 | 4 | ASCII magic RPR1 |
| 4 | 2 | Protocol version (3) |
| 6 | 2 | Message type (1 = complete controller snapshot) |
| 8 | 4 | Payload length in bytes, 1–4096 |

The receiver must reject unsupported versions/types, invalid lengths,
truncated frames, malformed UTF-8 and malformed snapshot fields.
There is no client hello in this read-only version: compatibility is
checked by the receiving client on the initial frame. Versions 1, 2
and 3 are incompatible; rebuild both ends together. A future protocol
with client requests will need negotiation and authorization.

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
   Version 3 adds exactly one payload byte to v2.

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

## Delivery

The controller sends each approved peer an initial snapshot and then
complete snapshots only when that peer's serialized representation
differs. It samples using the existing nominal 50 ms controller timer
while listening, including idle. No snapshot is encoded
without an approved peer that is ready for a new frame. The common
controller view is read and serialized at most once per tick; the
trailing access byte is set per peer.

Network operations are nonblocking and bounded to at most one accept
per tick, one receive probe per occupied slot and one send per approved
peer. The starting slot rotates. No worker thread or second timer is
created. Each peer retains one fixed-size packet (maximum 4,108 bytes)
for comparison and partial writes; the common temporary candidate is
shared. While a packet is partially sent it is immutable. Newer state
is not queued; the next complete snapshot reflects the latest state
and access. A pending packet exceeding five seconds is abandoned by
disconnecting only that peer. TCP may buffer accepted bytes in the OS.

The client treats connection loss as stale state and must explicitly
reconnect. No heartbeat or automatic reconnection is implemented.
The native client has a five-second TCP connection deadline and a
separate 125-second initial snapshot/approval deadline. An idle
connection is not proof that the remote application is responsive.
