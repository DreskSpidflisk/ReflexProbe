#!/usr/bin/env python3
"""Development-only, read-only RPR v12 client. Python standard library only."""
import argparse
import json
import socket
import struct
import sys
import time

PORT = 52191
VERSION = 13
HEADER = struct.Struct('<4sHHI')
MAX_PAYLOAD = 4096
HEARTBEAT_SECONDS = 20
SNAPSHOT, PING, PONG, LOG_SUBSCRIBE, LIVE_LOG = 1, 4, 5, 6, 7
FG_STATUS_SUBSCRIBE, FG_STATUS = 8, 9
FG_RESOURCES = (
    "Depth", "Motion vectors", "HUD-less color", "UI color and alpha",
    "Linear depth", "High-resolution depth", "Backbuffer tag", "UI alpha",
    "Albedo", "Specular albedo", "Normal / roughness", "Color before transparency",
    "Specular hit distance", "Subsurface scattering guide", "Responsivity mask",
)
FG_PREFIX, FG_VIEWPORT_BYTES, FG_MAX_VIEWPORTS = 5, 7 + 4 * len(FG_RESOURCES), 8
CHECKS = (
    'reflexProbing', 'overrideEnable', 'forceBoost', 'countReflexSleep',
    'fgProbing', 'fgForceAutoOn', 'fgMultiplierOverride', 'fgOverrideOff',
    'fgMenuOverride', 'fgMenuOff', 'fgMenuOn', 'fgRetentionOverride',
    'fgRetentionOff', 'fgRetentionOn', 'fgGetState', 'fgInputTrace',
    'fgSyntheticInputs', 'fgDetailedDiagnostics', 'presentationProbing',
    'presentationSyncOverride', 'presentationTearingOverride',
    'presentationTearingOff', 'presentationTearingOn', 'enableHotkeys', 'fgInputStatus', 'suppressReflexSleep',
)
CHOICES = (
    'overrideRefreshChoice', 'fgMultiplierChoice', 'fgOffModeChoice',
    'presentationSyncChoice', 'captureMode',
)
TEXTS = ('overrideFps', 'reflexLabel', 'fgLabel', 'presentLabel',
         'syntheticLabel', 'wrappedLabel')


class ProtocolError(ValueError):
    pass


def read_exact(sock, count, allow_eof=False):
    data = bytearray()
    while len(data) < count:
        chunk = sock.recv(count - len(data))
        if not chunk:
            if not data and allow_eof:
                return None
            raise ProtocolError('Connection closed mid-frame')
        data.extend(chunk)
    return bytes(data)


def encode_frame(kind, payload):
    return HEADER.pack(b'RPR1', VERSION, kind, len(payload)) + payload


def read_frame(sock, established=False, live_log=False, fg_status=False):
    raw = read_exact(sock, HEADER.size, allow_eof=True)
    if raw is None:
        return None
    magic, version, kind, length = HEADER.unpack(raw)
    if magic != b'RPR1' or version != VERSION:
        raise ProtocolError('Unsupported RPR protocol')
    if not 0 < length <= MAX_PAYLOAD:
        raise ProtocolError('Invalid payload length')
    if kind == SNAPSHOT:
        return kind, decode_snapshot(read_exact(sock, length))
    if not established:
        raise ProtocolError('Initial snapshot required')
    if kind == PING and length == 4:
        payload = read_exact(sock, length)
        if not int.from_bytes(payload, 'little'):
            raise ProtocolError('Invalid heartbeat')
        return kind, payload
    if kind == FG_STATUS and fg_status and FG_PREFIX <= length <= FG_PREFIX + FG_VIEWPORT_BYTES * FG_MAX_VIEWPORTS:
        return kind, decode_fg_status(read_exact(sock, length))
    if kind == LIVE_LOG and live_log:
        payload = read_exact(sock, length)
        payload.decode('utf-8', errors='strict')
        if b'\x00' in payload:
            raise ProtocolError('Embedded NUL in log')
        return kind, payload
    raise ProtocolError('Unsupported RPR message type or length')


def decode_snapshot(payload):
    offset = 0

    def take(count):
        nonlocal offset
        if count > len(payload) - offset:
            raise ProtocolError('Truncated snapshot')
        result = payload[offset:offset + count]
        offset += count
        return result

    def number(count):
        return int.from_bytes(take(count), 'little')

    def availability(code):
        if not 0 <= code <= 127:
            raise ProtocolError('Invalid availability reason')
        return {'available': code == 0,
                'availability': ('available', 'unavailable', 'locked')[code]
                if code < 3 else f'unknown ({code})',
                'availabilityCode': code}

    acquisition = number(1)
    if acquisition > 2:
        raise ProtocolError('Invalid acquisition state')
    state = {'acquisition': ('Idle', 'Watching', 'Active')[acquisition]}
    for name in CHECKS:
        flags = number(1)
        state[name] = {'checked': bool(flags & 1), **availability(flags >> 1)}
    for name in CHOICES:
        index = number(1)
        state[name] = {'index': -1 if index == 255 else index,
                       **availability(number(1))}
    state['overrideRefreshHz'] = number(4)
    count = number(1)
    if count > 11:
        raise ProtocolError('Too many refresh choices')
    state['refreshChoices'] = [number(4) for _ in range(count)]
    for name, limit in zip(CHOICES, (count, 5, 3, 5, 3)):
        if state[name]['index'] >= limit:
            raise ProtocolError('Invalid choice index')
    fps = availability(number(1))
    state['overrideFpsAvailable'] = fps['available']
    state['overrideFpsAvailability'] = fps['availability']
    state['overrideFpsAvailabilityCode'] = fps['availabilityCode']
    for name in TEXTS:
        state[name] = take(number(2)).decode('utf-8', errors='strict')
        if '\x00' in state[name]:
            raise ProtocolError('Embedded NUL in text')
    state['wrappedFunctionBits'] = number(4)
    for name in ('forceApplyReflexAvailable', 'forceApplyFgAvailable'):
        force_apply = number(1)
        if force_apply not in (0, 1):
            raise ProtocolError('Invalid Force Apply availability')
        state[name] = bool(force_apply)
    max_multiplier = number(1)
    if max_multiplier not in (4, 6):
        raise ProtocolError('Invalid FG multiplier ceiling')
    if state['fgMultiplierChoice']['index'] >= 0 and state['fgMultiplierChoice']['index'] + 2 > max_multiplier:
        raise ProtocolError('FG multiplier exceeds ceiling')
    state['fgMultiplierMax'] = max_multiplier
    access = number(1)
    if access not in (1, 2):
        raise ProtocolError('Invalid access')
    state['access'] = ('read-only', 'read-write')[access - 1]
    if offset != len(payload):
        raise ProtocolError('Unexpected trailing snapshot data')
    return state


def decode_fg_status(payload):
    if len(payload) < FG_PREFIX:
        raise ProtocolError('Truncated FG status')
    activity, flags, count = payload[:3]
    if activity > 2 or flags & ~3 or count > FG_MAX_VIEWPORTS or len(payload) != FG_PREFIX + count * FG_VIEWPORT_BYTES:
        raise ProtocolError('Invalid FG status header')
    offset = 3

    def value(raw, game, resource=False, backbuffer=False):
        state, lifetime, stale = raw & 7, (raw >> 3) & 3, bool(raw & 32)
        if (raw & 192 or state > 4 or (game and state == 3) or
                (state == 4 and not backbuffer) or (not resource and lifetime) or
                (not state and (lifetime or stale))):
            raise ProtocolError('Invalid FG input value')
        return {'state': ('unknown', 'game', 'no native pointer', 'synthetic', 'backbuffer tag only')[state],
                'lifetime': ('unknown', 'only now', 'until evaluate', 'until present')[lifetime],
                'stale': stale}

    def pair(resource=False, backbuffer=False):
        nonlocal offset
        game, effective = payload[offset:offset + 2]
        offset += 2
        return {'game': value(game, True, resource, backbuffer),
                'effective': value(effective, False, resource, backbuffer)}

    def empty(p):
        return p['game']['state'] == p['effective']['state'] == 'unknown'

    token = pair()
    if (activity != 2 and (count or not empty(token))) or (activity == 0 and flags):
        raise ProtocolError('Invalid inactive FG report')
    viewports = []
    ids = set()
    for _ in range(count):
        viewport_id, scope = struct.unpack_from('<IB', payload, offset)
        offset += 5
        if scope & ~15 or viewport_id in ids or (scope & 4 and not scope & 2):
            raise ProtocolError('Invalid FG viewport')
        ids.add(viewport_id)
        constants = pair()
        frames = {name: pair(True, i == 6) for i, name in enumerate(FG_RESOURCES)}
        legacy = {name: pair(True, i == 6) for i, name in enumerate(FG_RESOURCES)}
        if ((not scope & 2 and not empty(constants)) or
                (not scope & 4 and any(not empty(x) for x in frames.values())) or
                (not scope & 8 and any(not empty(x) for x in legacy.values()))):
            raise ProtocolError('Inconsistent FG viewport scope')
        viewports.append({'viewport': viewport_id, 'fgOptionsSeen': bool(scope & 1),
                          'frameKnown': bool(scope & 2), 'frameTagsSeen': bool(scope & 4),
                          'legacyTagsSeen': bool(scope & 8), 'constants': constants,
                          'frameTags': frames, 'legacyTags': legacy})
    return {'fgInputStatus': {'activity': ('disabled', 'waiting', 'observed')[activity],
                              'observationGap': bool(flags & 1),
                              'viewportOverflow': bool(flags & 2),
                              'frameToken': token, 'viewports': viewports}}


def self_test():
    text = ('157.778', 'Reflex: On → On + Boost', 'FG', 'Present', 'Synthetic', 'Wrapped')
    payload = (bytes([2, 1, 5, 14] + [1] * (len(CHECKS) - 3) + [255, 1] * len(CHOICES))
               + struct.pack('<IBII', 165, 2, 0, 165) + b'\x01')
    for value in text:
        encoded = value.encode('utf-8')
        payload += struct.pack('<H', len(encoded)) + encoded
    payload += struct.pack('<IBBBB', 0x20000001, 1, 0, 6, 1)
    expected = decode_snapshot(payload)
    assert expected['acquisition'] == 'Active'
    assert expected['access'] == 'read-only'
    assert expected['forceApplyReflexAvailable']
    assert not expected['forceApplyFgAvailable']
    assert expected['fgMultiplierMax'] == 6
    assert decode_snapshot(payload[:-2] + b'\x04' + payload[-1:])['fgMultiplierMax'] == 4
    multiplier_offset = 1 + len(CHECKS) + 2
    limited = payload[:-2] + b'\x04' + payload[-1:]
    for index in (2, 3, 4):
        candidate = limited[:multiplier_offset] + bytes([index]) + limited[multiplier_offset + 1:]
        if index == 2:
            assert decode_snapshot(candidate)['fgMultiplierChoice']['index'] == 2
        else:
            try:
                decode_snapshot(candidate)
            except ProtocolError:
                pass
            else:
                raise AssertionError('Multiplier exceeds ceiling')
    fg_only = decode_snapshot(payload[:-4] + b'\x00\x01' + payload[-2:])
    assert not fg_only['forceApplyReflexAvailable'] and fg_only['forceApplyFgAvailable']
    assert decode_snapshot(payload[:-1] + b'\x02')['access'] == 'read-write'
    assert expected['reflexProbing'] == {'checked': True, 'available': True,
                                         'availability': 'available', 'availabilityCode': 0}
    assert expected['overrideEnable']['availability'] == 'locked'
    assert expected['forceBoost']['availabilityCode'] == 7
    assert not expected['forceBoost']['available']
    assert expected['captureMode']['index'] == -1
    assert not expected['captureMode']['available']
    assert expected['overrideFpsAvailability'] == 'unavailable'
    assert expected['wrappedFunctionBits'] == 0x20000001
    assert expected['refreshChoices'] == [0, 165]
    assert expected['reflexLabel'] == text[1]
    # Exercise all legal indices and the first invalid index in the
    # snapshot, rather than only the no-selection sentinel.
    for pos, (name, count) in enumerate(zip(CHOICES, (2, 5, 3, 5, 3))):
        offset = 1 + len(CHECKS) + pos * 2
        for index in range(count):
            candidate = payload[:offset] + bytes([index]) + payload[offset + 1:]
            assert decode_snapshot(candidate)[name]['index'] == index
        bad = payload[:offset] + bytes([count]) + payload[offset + 1:]
        try:
            decode_snapshot(bad)
        except ProtocolError:
            pass
        else:
            raise AssertionError('Invalid choice index accepted')
    for bad in (payload[:-4] + b'\x02' + payload[-3:], payload[:-3] + b'\x02' + payload[-2:], payload[:-2] + b'\x05' + payload[-1:], payload[:-1], payload + b'\x00', b'\x03' + payload[1:], payload[:-1] + b'\x00', payload[:-1] + b'\x03'):
        try:
            decode_snapshot(bad)
        except ProtocolError:
            pass
        else:
            raise AssertionError('Malformed payload accepted')
    # Force fragmented reads without a real network or a thread.
    class Fragmented:
        def __init__(self, data):
            self.data = data

        def recv(self, count):
            count = min(count, 3)
            chunk, self.data = self.data[:count], self.data[count:]
            return chunk

    frame = HEADER.pack(b'RPR1', VERSION, 1, len(payload)) + payload
    source = Fragmented(frame + frame)
    assert read_frame(source) == (SNAPSHOT, expected)
    assert read_frame(source) == (SNAPSHOT, expected)
    assert read_frame(source) is None
    for bad in (frame[:-1], HEADER.pack(b'RPR1', 1, 1, len(payload)),
                HEADER.pack(b'RPR1', 2, 1, len(payload)),
                HEADER.pack(b'RPR1', 3, 1, len(payload)),
                HEADER.pack(b'RPR1', 4, 1, len(payload)),
                HEADER.pack(b'RPR1', 5, 1, len(payload)),
                HEADER.pack(b'RPR1', 6, 1, len(payload)),
                HEADER.pack(b'RPR1', 7, 1, len(payload)),
                HEADER.pack(b'RPR1', VERSION, 1, MAX_PAYLOAD + 1)):
        try:
            read_frame(Fragmented(bad))
        except ProtocolError:
            pass
        else:
            raise AssertionError('Malformed frame accepted')
    ping = struct.pack('<I', 42)
    log = 'line one\r\nline two →\r\n'.encode('utf-8')
    mixed = Fragmented(frame + encode_frame(PING, ping) +
                       encode_frame(LIVE_LOG, log) + frame)
    assert read_frame(mixed) == (SNAPSHOT, expected)
    assert read_frame(mixed, True) == (PING, ping)
    assert read_frame(mixed, True, True) == (LIVE_LOG, log)
    assert read_frame(mixed, True, True) == (SNAPSHOT, expected)
    assert read_frame(mixed, True, True) is None
    for bad, established, subscribed in (
            (encode_frame(PING, ping), False, False),
            (encode_frame(PING, b'\0' * 4), True, False),
            (encode_frame(PING, b'abc'), True, False),
            (encode_frame(PONG, ping), True, False),
            (encode_frame(LIVE_LOG, log), True, False),
            (encode_frame(LIVE_LOG, b'\xff'), True, True),
            (encode_frame(LIVE_LOG, b'\0'), True, True)):
        try:
            read_frame(Fragmented(bad), established, subscribed)
        except ValueError:
            pass
        else:
            raise AssertionError('Malformed or unexpected frame accepted')
    # One correlated viewport with a native clear replaced by a synthetic
    # depth submission, a game-provided motion-vector tag, and a separate
    # legacy set. A backbuffer tag alone is not proof of missing final color.
    status = (bytes([2, 0, 1, 1, 1]) + struct.pack('<IB', 7, 15) +
              bytes([1, 1, 2 | 24, 3 | 24, 1 | 24, 1 | 24]) +
              bytes(8) + bytes([4, 4]) + bytes(2) +
              bytes(12) + bytes([1 | 8, 1 | 8]) +
              bytes(16) + bytes([2 | 16, 2 | 16]) + bytes(12))
    observed = decode_fg_status(status)
    viewport = observed['fgInputStatus']['viewports'][0]
    assert viewport['viewport'] == 7
    assert viewport['frameTags']['Depth']['game']['state'] == 'no native pointer'
    assert viewport['frameTags']['Depth']['effective']['state'] == 'synthetic'
    assert viewport['frameTags']['Backbuffer tag']['effective']['state'] == 'backbuffer tag only'
    assert viewport['legacyTags']['Depth']['effective']['state'] == 'unknown'
    assert viewport['frameTags']['Responsivity mask']['game']['state'] == 'game'
    assert viewport['legacyTags']['Albedo']['effective']['state'] == 'no native pointer'
    packet = encode_frame(FG_STATUS, status)
    assert read_frame(Fragmented(packet), True, False, True) == (FG_STATUS, observed)
    for data in (status[:-1], status + b'\0', bytes([3]) + status[1:],
                 status[:3] + b'\x03' + status[4:]):
        try:
            decode_fg_status(data)
        except ProtocolError:
            pass
        else:
            raise AssertionError('Malformed FG status accepted')
    for established, subscribed in ((False, True), (True, False)):
        try:
            read_frame(Fragmented(packet), established, False, subscribed)
        except ProtocolError:
            pass
        else:
            raise AssertionError('Unexpected FG status accepted')
    print(f'RPR v{VERSION} decoder self-test passed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', default='127.0.0.1',
                        help='Controller IPv4 address or hostname (default: 127.0.0.1)')
    parser.add_argument('--port', type=int, default=PORT,
                        help=f'Controller port (default: {PORT})')
    parser.add_argument('--self-test', action='store_true')
    parser.add_argument('--live-log', action='store_true',
                        help='Subscribe to newly emitted text (stderr); snapshots remain JSON on stdout')
    parser.add_argument('--fg-input-status', action='store_true',
                        help='Subscribe to structured FG input observations (JSON on stdout)')
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error('--port must be between 1 and 65535')
    if args.self_test:
        self_test()
        return 0
    try:
        with socket.create_connection((args.host, args.port), timeout=5) as sock:
            sock.settimeout(125)
            established = False
            heartbeat_deadline = 0
            print('Connected; waiting for snapshots / approval.', file=sys.stderr, flush=True)
            while True:
                if established:
                    remaining = heartbeat_deadline - time.monotonic()
                    if remaining <= 0:
                        raise ProtocolError('Server heartbeat timed out')
                    sock.settimeout(remaining)
                frame = read_frame(sock, established, args.live_log, args.fg_input_status)
                if frame is None:
                    print('Disconnected; last state is stale.', file=sys.stderr)
                    return 0
                kind, payload = frame
                if kind == SNAPSHOT:
                    if not established:
                        established = True
                        heartbeat_deadline = time.monotonic() + HEARTBEAT_SECONDS
                        sock.settimeout(HEARTBEAT_SECONDS)
                        if args.live_log:
                            sock.sendall(encode_frame(LOG_SUBSCRIBE, b'\x01'))
                        if args.fg_input_status:
                            sock.sendall(encode_frame(FG_STATUS_SUBSCRIBE, b'\x01'))
                    print(json.dumps(payload, ensure_ascii=True), flush=True)
                elif kind == FG_STATUS:
                    print(json.dumps(payload, ensure_ascii=True), flush=True)
                elif kind == PING:
                    sock.sendall(encode_frame(PONG, payload))
                    heartbeat_deadline = time.monotonic() + HEARTBEAT_SECONDS
                elif kind == LIVE_LOG:
                    sys.stderr.buffer.write(payload)
                    sys.stderr.buffer.flush()
    except KeyboardInterrupt:
        return 0
    except (OSError, ValueError) as error:
        print(f'RPR ({args.host}:{args.port}): {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
