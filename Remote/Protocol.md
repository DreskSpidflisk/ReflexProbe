# ReflexProbe Remote protocol v2 (development)

This is an independent versioned protocol, not the controller/DLL IPC
protocol. It is currently observation-only. The server binds one explicitly
configured loopback or RFC 1918 IPv4 address and TCP port (default
127.0.0.1:52191), only when Listening Mode is checked. One client is
accepted; additional clients are closed. Loopback retains immediate
read-only observation by local processes. A LAN peer is held pending
for up to 60 seconds; no snapshot is encoded or sent before explicit
local approval of that particular connection. Denial, expiry, or local
disconnect closes the peer. Disabling Listening Mode closes both sockets.

Local approval is not cryptographic authentication. The IP address is
not a proof of identity, traffic is plaintext, and neither side verifies
the other cryptographically. Use only a trusted LAN; do not publish or
forward this development endpoint. No client application data is accepted;
sending any bytes or closing the connection disconnects that peer.

## Framing

TCP is a byte stream; reads and writes can be fragmented or coalesced.
All integers are unsigned, little-endian, and explicitly serialized.
The fixed 12-byte header is:

| Offset | Size | Field |
| --- | ---: | --- |
| 0 | 4 | ASCII magic RPR1 |
| 4 | 2 | Protocol version (2) |
| 6 | 2 | Message type (1 = complete controller snapshot) |
| 8 | 4 | Payload length in bytes, 1–4096 |

The receiver must reject unsupported versions/types, invalid lengths,
truncated frames, malformed UTF-8 and malformed snapshot fields.
There is no client hello in this read-only version: compatibility is
checked by the receiving client on the initial frame. Version 1 and 2
are incompatible; rebuild both ends together. A future protocol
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

Availability reason codes: 0 = available, 1 = unavailable (configuration
prerequisite), 2 = locked (acquisition lifecycle), 3–127 reserved for future
non-editable reasons. An unknown reason is treated as unavailable without
rejecting the frame. The controller uses the same decision for native
control enablement and the published reason; prerequisites take precedence
when a setting would be disabled even while idle. No per-setting bytes
were added; the inventory adds exactly four payload bytes.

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

The controller sends an initial snapshot and then complete snapshots
only when the serialized representation differs. It samples with the
existing nominal 50 ms controller timer while Listening Mode is on,
including idle; no snapshot is encoded without an approved peer.

Network operations are nonblocking and bounded to at most one accept,
one receive probe and one send per tick. No worker thread is created.
One fixed-size packet is retained for comparison and partial writes.
While it is pending, newer state is not queued; the next complete
snapshot reflects the latest state. A pending packet exceeding five
seconds is abandoned by disconnecting the peer. TCP may buffer already
accepted bytes in the OS. The client treats connection loss as stale
state and must explicitly reconnect. No heartbeats or automatic
reconnection are implemented in v2; the native client has a five-second
TCP connection deadline and a separate 65-second initial snapshot/approval
deadline. An idle connection is not a guarantee
that the remote application is responsive.
