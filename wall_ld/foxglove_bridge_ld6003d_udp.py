#!/usr/bin/env python3
"""Forward wall_ld Ethernet LD6003D reports to a Foxglove WebSocket."""
import argparse
import json
import math
import socket
import struct
import sys
import time
from pathlib import Path

import foxglove
from foxglove.channels import FrameTransformChannel, PointCloudChannel, SceneUpdateChannel
from foxglove.messages import (
    Color, Duration, FrameTransform, LinePrimitive, LinePrimitiveLineType, PackedElementField,
    PackedElementFieldNumericType, Point3, PointCloud, Pose, Quaternion, SceneEntity,
    SceneUpdate, SpherePrimitive,
    TextPrimitive, Timestamp, Vector3,
)

FRAME_ID = 'radar'
MAX_PAYLOAD = 4096
RECORD_SIZE = 20  # observed <fffii>; actual firmware semantics require verification
IDENTITY = Pose(orientation=Quaternion(w=1))
WHITE = Color(r=1, g=1, b=1, a=1)
COLORS = {
    'detection': Color(r=0.1, g=0.9, b=0.2, a=1),
    'interference': Color(r=1, g=0.35, b=0.05, a=1),
}


def checksum(data):
    result = 0xff
    for byte in data:
        result ^= byte
    return result


def frame(frame_id, kind, payload=b''):
    header = b'\x01' + struct.pack('>HHH', frame_id, len(payload), kind)
    result = header + bytes([checksum(header)])
    return result + payload + bytes([checksum(payload)]) if payload else result


class TFParser:
    """Incremental TF parser with bounded payload and captured XOR checksums."""
    def __init__(self):
        self.buffer = bytearray()
        self.bad_checksums = 0

    def feed(self, data):
        self.buffer.extend(data)
        while True:
            start = self.buffer.find(b'\x01')
            if start < 0:
                self.buffer.clear()
                return
            del self.buffer[:start]
            if len(self.buffer) < 8:
                return
            length = int.from_bytes(self.buffer[3:5], 'big')
            if length > MAX_PAYLOAD or checksum(self.buffer[:8]) != 0:
                self.bad_checksums += 1
                del self.buffer[0]
                continue
            size = 8 + length + bool(length)
            if len(self.buffer) < size:
                return
            if length and checksum(self.buffer[8:size]) != 0:
                self.bad_checksums += 1
                del self.buffer[0]
                continue
            kind = int.from_bytes(self.buffer[5:7], 'big')
            payload = bytes(self.buffer[8:8 + length])
            del self.buffer[:size]
            yield kind, payload


def decode_points(payload):
    if len(payload) < 4:
        raise ValueError('missing record count')
    count = struct.unpack_from('<I', payload)[0]
    if len(payload) != 4 + count * RECORD_SIZE:
        raise ValueError(f'record count {count} does not match {len(payload)} bytes')
    points = []
    for i in range(count):
        x, y, z, doppler, cluster = struct.unpack_from('<fffii', payload, 4 + i * RECORD_SIZE)
        if all(map(math.isfinite, (x, y, z))):
            points.append((x, y, z, doppler, cluster))
    return points


def decode_areas(payload, kind):
    # Observed firmware reports six floats per area; only X/Y are identified.
    if len(payload) % 24:
        raise ValueError('area payload is not a multiple of 24 bytes')
    result = []
    for i in range(len(payload) // 24):
        x_min, x_max, y_min, y_max, _, _ = struct.unpack_from('<6f', payload, i * 24)
        if all(map(math.isfinite, (x_min, x_max, y_min, y_max))) and x_min < x_max and y_min < y_max:
            result.append(dict(name=f'sensor {kind} {i}', kind=kind,
                               x_min=x_min, x_max=x_max, y_min=y_min, y_max=y_max))
    return result


def load_areas(path):
    with open(path, encoding='utf-8') as f:
        content = json.load(f)
    if not isinstance(content, dict) or not isinstance(content.get('areas'), list):
        raise ValueError('area JSON must contain an areas list')
    result = []
    for i, area in enumerate(content['areas']):
        if not isinstance(area, dict):
            raise ValueError(f'area {i} must be an object')
        kind = area.get('kind', 'detection')
        if kind not in COLORS:
            raise ValueError(f'area {i}: kind must be detection or interference')
        try:
            values = [float(area[key]) for key in ('x_min', 'x_max', 'y_min', 'y_max')]
        except (KeyError, TypeError, ValueError) as exc:
            raise ValueError(f'area {i}: invalid or missing bounds') from exc
        x_min, x_max, y_min, y_max = values
        if not all(map(math.isfinite, values)) or x_min >= x_max or y_min >= y_max:
            raise ValueError(f'area {i}: bounds must be finite and min < max')
        result.append(dict(name=str(area.get('name', f'config {kind} {i}')),
                           kind=kind, x_min=x_min, x_max=x_max, y_min=y_min, y_max=y_max))
    return result


def area_entity(areas):
    lines, texts = [], []
    for a in areas:
        x0, x1, y0, y1 = (a[k] for k in ('x_min', 'x_max', 'y_min', 'y_max'))
        color = COLORS[a['kind']]
        lines.append(LinePrimitive(type=LinePrimitiveLineType.LineLoop, pose=IDENTITY,
            thickness=0.025, color=color, points=[
                Point3(x=x0, y=y0), Point3(x=x1, y=y0),
                Point3(x=x1, y=y1), Point3(x=x0, y=y1)]))
        texts.append(TextPrimitive(pose=Pose(position=Vector3(x=x0, y=y0, z=0.1),
                     orientation=Quaternion(w=1)), billboard=True, font_size=0.18,
                     color=color, text=a['name']))
    return SceneEntity(timestamp=Timestamp.now(), frame_id=FRAME_ID, id='areas',
                       frame_locked=True, lines=lines, texts=texts)


def radar_transform():
    # A local visualization frame, not a measured installation pose.
    return FrameTransform(timestamp=Timestamp.now(), parent_frame_id='world',
                          child_frame_id=FRAME_ID, translation=Vector3(),
                          rotation=Quaternion(w=1))


def targets_entity(points):
    spheres, labels = [], []
    for x, y, z, doppler, cluster in points:
        position = Vector3(x=x, y=y, z=z)
        pose = Pose(position=position, orientation=Quaternion(w=1))
        spheres.append(SpherePrimitive(pose=pose, size=Vector3(x=0.22, y=0.22, z=0.22),
                                      color=Color(r=0.15, g=0.65, b=1, a=1)))
        labels.append(TextPrimitive(pose=pose, billboard=True, font_size=0.16, color=WHITE,
                                    text=f'ID {cluster} (dop {doppler})'))
    return SceneEntity(timestamp=Timestamp.now(), frame_id=FRAME_ID, id='targets',
                       lifetime=Duration(sec=2), frame_locked=True, spheres=spheres, texts=labels)


POINT_FIELDS = [PackedElementField(name=name, offset=i * 4, type=PackedElementFieldNumericType.Float32)
                for i, name in enumerate(('x', 'y', 'z'))]


def cloud_message(points):
    data = b''.join(struct.pack('<fff', x, y, z) for x, y, z, _, _ in points)
    return PointCloud(timestamp=Timestamp.now(), frame_id=FRAME_ID, pose=IDENTITY,
                      point_stride=12, fields=POINT_FIELDS, data=data)


class FragmentAssembler:
    """Bounded reassembly of LD6F datagrams; lost fragments expire."""
    def __init__(self):
        self.pending = {}

    def feed(self, packet, now):
        self.pending = {k: v for k, v in self.pending.items() if now - v[0] < 2}
        if len(packet) < 12:
            return None
        magic, seq, offset, total = struct.unpack_from('<4sIHH', packet)
        data = packet[12:]
        if (magic != b'LD6F' or not 8 <= total <= MAX_PAYLOAD + 9 or
                offset >= total or offset % 1024 or len(data) != min(1024, total - offset)):
            return None
        if seq not in self.pending:
            if len(self.pending) >= 32:
                del self.pending[min(self.pending, key=lambda k: self.pending[k][0])]
            self.pending[seq] = (now, total, {})
        _, expected, parts = self.pending[seq]
        if expected != total:
            del self.pending[seq]
            return None
        if offset in parts and parts[offset] != data:
            del self.pending[seq]
            return None
        parts[offset] = data
        if len(parts) != (total + 1023) // 1024:
            return None
        result = b''.join(parts[i] for i in range(0, total, 1024))
        del self.pending[seq]
        return result


def parse_args(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('device_ip', help='wall_ld board IPv4 address')
    p.add_argument('--device-port', type=int, default=3000, help='board UDP port (default: 3000)')
    p.add_argument('--host', default='0.0.0.0', help='WebSocket bind address (default: %(default)s)')
    p.add_argument('--ws-port', type=int, default=8765)
    p.add_argument('--areas', choices=('sensor', 'config', 'both', 'none'), default='sensor')
    p.add_argument('--area-config', type=Path, help='JSON file for config/both area mode')
    args = p.parse_args(argv)
    if args.areas in ('config', 'both') and not args.area_config:
        p.error('--areas config/both requires --area-config')
    if args.area_config and args.areas not in ('config', 'both'):
        p.error('--area-config requires --areas config or both')
    return args


def main(argv=None):
    args = parse_args(argv)
    try:
        configured = load_areas(args.area_config) if args.area_config else []
    except (ValueError, OSError) as exc:
        print(f'Cannot load areas: {exc}', file=sys.stderr)
        return 2
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(0.1)
    try:
        sock.connect((args.device_ip, args.device_port))
    except OSError as exc:
        print(f'Cannot connect UDP socket: {exc}', file=sys.stderr)
        sock.close()
        return 1
    server = None
    try:
        targets = SceneUpdateChannel('/ld6003d/targets')
        areas_channel = SceneUpdateChannel('/ld6003d/areas')
        transforms = FrameTransformChannel('/ld6003d/transforms')
        cloud = PointCloudChannel('/ld6003d/point_cloud')
        status = foxglove.Channel('/ld6003d/status', message_encoding='json')
        server = foxglove.start_server(name='LD6003D', host=args.host, port=args.ws_port)
        print(f'Foxglove WebSocket listening on {args.host}:{args.ws_port}; frame: {FRAME_ID}', flush=True)
        print(f'Receiving radar TF frames from {args.device_ip}:{args.device_port}', flush=True)
        parser = TFParser()
        assembler = FragmentAssembler()
        next_hello = 0.0
        sensor_areas = {'detection': [], 'interference': []}
        state = {'targets': 0, 'points': 0, 'area_states': None, 'last_report': None}
        next_publish = 0.0
        last_cloud = None
        last_targets = None
        cloud_cleared = True
        while True:
            now = time.monotonic()
            if now >= next_hello:
                sock.send(b'HELLO')
                next_hello = now + 2
            try:
                packet = sock.recv(2048)
            except socket.timeout:
                packet = b''
            complete = assembler.feed(packet, time.monotonic()) if packet else None
            # Each complete UDP group is one TF frame; never join across lost groups.
            parser.buffer.clear()
            for kind, payload in parser.feed(complete or b''):
                now = time.monotonic()
                state['last_report'] = time.time()
                try:
                    if kind == 0x0a04:
                        points = decode_points(payload)
                        state['targets'] = len(points)
                        last_targets = now
                        transforms.log(radar_transform())
                        targets.log(SceneUpdate(entities=[targets_entity(points)]))
                    elif kind == 0x0a08:
                        points = decode_points(payload)
                        state['points'] = len(points)
                        transforms.log(radar_transform())
                        cloud.log(cloud_message(points))
                        last_cloud, cloud_cleared = now, False
                    elif kind in (0x0a0b, 0x0a0c) and args.areas in ('sensor', 'both'):
                        area_kind = 'interference' if kind == 0x0a0b else 'detection'
                        sensor_areas[area_kind] = decode_areas(payload, area_kind)
                        next_publish = 0.0
                    elif kind == 0x0a0a and len(payload) == 16:
                        state['area_states'] = list(struct.unpack('<4I', payload))
                except ValueError as exc:
                    print(f'Ignoring malformed 0x{kind:04X}: {exc}', file=sys.stderr)
            now = time.monotonic()
            if not cloud_cleared and last_cloud is not None and now - last_cloud > 2:
                transforms.log(radar_transform())
                cloud.log(cloud_message([]))
                cloud_cleared = True
                state['points'] = 0
            if now >= next_publish:
                areas = configured + sensor_areas['detection'] + sensor_areas['interference']
                transforms.log(radar_transform())
                areas_channel.log(SceneUpdate(entities=[area_entity(areas)]))
                status.log({**state, 'bad_checksums': parser.bad_checksums,
                            'target_age_s': None if last_targets is None else round(now - last_targets, 2),
                            'cloud_age_s': None if last_cloud is None else round(now - last_cloud, 2),
                            'sensor_areas': len(sensor_areas['detection']) + len(sensor_areas['interference'])})
                next_publish = now + 1
    except KeyboardInterrupt:
        print('\nStopping bridge.')
    except (OSError, RuntimeError) as exc:
        print(f'Bridge error: {exc}', file=sys.stderr)
        return 1
    finally:
        if server is not None:
            server.stop()
        sock.close()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
