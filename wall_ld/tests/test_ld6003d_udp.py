import importlib.util
import struct
import unittest
from pathlib import Path

spec = importlib.util.spec_from_file_location('bridge', Path(__file__).resolve().parents[1] / 'foxglove_bridge_ld6003d_udp.py')
b = importlib.util.module_from_spec(spec)
spec.loader.exec_module(b)

class DatagramTests(unittest.TestCase):
    def test_reassembly_and_tf(self):
        payload = bytes([42]) * 2500
        frame = b.frame(9, 0x0a08, payload)
        packets = [struct.pack('<4sIHH', b'LD6F', 3, off, len(frame)) + frame[off:off+1024]
                   for off in range(0, len(frame), 1024)]
        a = b.FragmentAssembler()
        self.assertIsNone(a.feed(packets[2], 1.0))
        self.assertIsNone(a.feed(packets[0], 1.1))
        self.assertIsNone(a.feed(packets[0], 1.2))
        self.assertEqual(a.feed(packets[1], 1.3), frame)
        self.assertEqual(list(b.TFParser().feed(frame)), [(0x0a08, payload)])
        self.assertIsNone(a.feed(packets[0], 2.0))
        self.assertIsNone(a.feed(packets[1], 5.0))  # first fragment expired
    def test_invalid_fragments(self):
        a = b.FragmentAssembler()
        self.assertIsNone(a.feed(b'x'*11, 0))
        self.assertIsNone(a.feed(struct.pack('<4sIHH', b'LD6F', 1, 10, 20) + b'x'*10, 0))
        self.assertIsNone(a.feed(struct.pack('<4sIHH', b'LD6F', 2, 0, 5000) + b'x'*1024, 0))

if __name__ == '__main__': unittest.main()
