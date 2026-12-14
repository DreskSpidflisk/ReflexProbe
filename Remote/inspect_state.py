#!/usr/bin/env python3
"""Development-only, read-only RPR v4 client. Python standard library only."""
import argparse
import json
import socket
import struct
import sys

PORT = 52191
VERSION = 4
HEADER = struct.Struct('<4sHHI')
MAX_PAYLOAD = 4096
CHECKS = (
    'reflexProbing', 'overrideEnable', 'forceBoost', 'countReflexSleep',
    'fgProbing', 'fgForceAutoOn', 'fgMultiplierOverride', 'fgOverrideOff',
    'fgMenuOverride', 'fgMenuOff', 'fgMenuOn', 'fgRetentionOverride',
    'fgRetentionOff', 'fgRetentionOn', 'fgGetState', 'fgInputTrace',
    'fgSyntheticInputs', 'fgDetailedDiagnostics', 'presentationProbing',
    'presentationSyncOverride', 'presentationTearingOverride',
    'presentationTearingOff', 'presentationTearingOn', 'enableHotkeys',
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


def read_frame(sock):
    raw = read_exact(sock, HEADER.size, allow_eof=True)
    if raw is None:
        return None
    magic, version, kind, length = HEADER.unpack(raw)
    if magic != b'RPR1' or version != VERSION or kind != 1:
        raise ProtocolError('Unsupported RPR protocol or message type')
    if not 0 < length <= MAX_PAYLOAD:
        raise ProtocolError('Invalid payload length')
    return decode_snapshot(read_exact(sock, length))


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
    for name, limit in zip(CHOICES, (count, 5, 2, 5, 3)):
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
    access = number(1)
    if access not in (1, 2):
        raise ProtocolError('Invalid access')
    state['access'] = ('read-only', 'read-write')[access - 1]
    if offset != len(payload):
        raise ProtocolError('Unexpected trailing snapshot data')
    return state


def self_test():
    text = ('157.778', 'Reflex: On → On + Boost', 'FG', 'Present', 'Synthetic', 'Wrapped')
    payload = (bytes([2, 1, 5, 14] + [1] * (len(CHECKS) - 3) + [255, 1] * len(CHOICES))
               + struct.pack('<IBII', 165, 2, 0, 165) + b'\x01')
    for value in text:
        encoded = value.encode('utf-8')
        payload += struct.pack('<H', len(encoded)) + encoded
    payload += struct.pack('<IB', 0x20000001, 1)
    expected = decode_snapshot(payload)
    assert expected['acquisition'] == 'Active'
    assert expected['access'] == 'read-only'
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
    for bad in (payload[:-1], payload + b'\x00', b'\x03' + payload[1:], payload[:-1] + b'\x00', payload[:-1] + b'\x03'):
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
    assert read_frame(source) == expected
    assert read_frame(source) == expected
    assert read_frame(source) is None
    for bad in (frame[:-1], HEADER.pack(b'RPR1', 1, 1, len(payload)),
                HEADER.pack(b'RPR1', 2, 1, len(payload)),
                HEADER.pack(b'RPR1', 3, 1, len(payload)),
                HEADER.pack(b'RPR1', VERSION, 1, MAX_PAYLOAD + 1)):
        try:
            read_frame(Fragmented(bad))
        except ProtocolError:
            pass
        else:
            raise AssertionError('Malformed frame accepted')
    print('RPR v4 decoder self-test passed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--self-test', action='store_true')
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return 0
    try:
        with socket.create_connection(('127.0.0.1', PORT), timeout=5) as sock:
            sock.settimeout(125)
            print('Connected; waiting for snapshots / approval.', file=sys.stderr, flush=True)
            while True:
                state = read_frame(sock)
                if state is None:
                    print('Disconnected; last state is stale.', file=sys.stderr)
                    return 0
                sock.settimeout(None)
                print(json.dumps(state, ensure_ascii=True), flush=True)
    except KeyboardInterrupt:
        return 0
    except (OSError, ValueError) as error:
        print(f'RPR: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
