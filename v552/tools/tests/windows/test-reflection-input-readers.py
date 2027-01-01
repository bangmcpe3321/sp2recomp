"""Bounds, format and failure-path checks for offline reflection input readers."""
from pathlib import Path
import math
import runpy
import struct
import tempfile
import unittest

root = Path(__file__).resolve().parents[3]
pack = runpy.run_path(str(root / 'tools/reflection-shader-inputs.py'))
vertex = runpy.run_path(str(root / 'tools/reflection-vertex-inputs.py'))
material = runpy.run_path(str(root / 'tools/replay-reflection-material.py'))


def module(extra=None):
    words = [0x07230203, 0x00010300, 0, 100, 0]

    def op(code, *args):
        words.extend([((len(args) + 1) << 16) | code, *args])

    def name(target, text):
        data = text.encode() + b'\0'
        data += b'\0' * (-len(data) % 4)
        op(5, target, *struct.unpack('<' + str(len(data) // 4) + 'I', data))

    op(11, 90, *struct.unpack('<4I', b'GLSL.std.450\0\0\0\0'))
    op(15, 0, 40, 0x6e69616d, 0, 20, 21, 22)
    name(23, 'vp_c3')
    op(71, 20, 30, 0)
    op(71, 22, 30, 0)
    op(72, 6, 0, 11, 0)
    op(19, 1)
    op(21, 2, 32, 1)
    op(22, 3, 32)
    op(23, 4, 3, 4)
    op(43, 2, 10, 0)
    op(43, 2, 11, 1)
    op(43, 2, 12, 2)
    op(43, 2, 13, 3)
    op(43, 3, 14, 0x40000000)  # 2.0
    op(43, 3, 15, 0x3f800000)  # 1.0
    op(43, 3, 16, 0xbf800000)  # -1.0
    op(28, 5, 4, 11)
    op(30, 6, 4)
    op(30, 7, 5)
    for typ, storage, target in ((24, 1, 4), (25, 3, 6), (26, 3, 4), (27, 2, 7), (28, 1, 3), (29, 3, 3), (30, 2, 3)):
        op(32, typ, storage, target)
    op(33, 31, 1)
    op(59, 24, 20, 1)
    op(59, 25, 21, 3)
    op(59, 26, 22, 3)
    op(59, 27, 23, 2)
    op(54, 1, 40, 0, 31)
    op(248, 41)
    for index in range(4):
        op(65, 28, 42 + index * 2, 20, 10 + index)
        op(61, 3, 43 + index * 2, 42 + index * 2)
    op(65, 30, 50, 23, 10, 10, 10)
    op(61, 3, 51, 50)
    op(133, 3, 52, 43, 51)
    op(12, 3, 53, 90, 50, 43, 14, 15)
    op(12, 3, 54, 90, 32, 45)
    op(12, 3, 55, 90, 43, 47, 16, 15)
    op(127, 3, 56, 49)
    for index, value in enumerate((52, 45, 47, 49)):
        op(65, 29, 60 + index, 21, 10, 10 + index)
        op(62, 60 + index, value)
    for index, value in enumerate((53, 54, 55, 56)):
        op(65, 29, 64 + index, 22, 10 + index)
        op(62, 64 + index, value)
    if extra:
        op(*extra)
    op(253)
    op(56)
    return struct.pack('<' + str(len(words)) + 'I', *words)


class ReaderTests(unittest.TestCase):
    def test_chart_preserves_varyings_and_original_w(self):
        data = module()
        original = vertex['Program'](data)
        positions = [(0.5, 4., -3.), (0.25, 3., -2.), (0.75, 5., -1.)]
        chart, _ = material['triangle_probe'](data, original, positions)
        replay = vertex['Program'](chart)
        for i, p in enumerate(positions):
            inputs = {0: (*p, 2. + i)}
            uniforms = {0: (4., 0., 0., 0.)}
            a, b = original.execute(inputs, uniforms), replay.execute(inputs, uniforms)
            self.assertEqual(a['0'], b['0'])
            self.assertEqual(b[str(material['PROBE_CLIP_W_LOCATION'])], a['position'][3])
            self.assertEqual(b['position'][2:], (0.5, 1.))
            self.assertTrue(all(abs(x) <= .80001 for x in b['position'][:2]))

    def test_vertex_arithmetic_and_missing_inputs(self):
        p = vertex['Program'](module())
        result = p.execute({0: (0.5, 4., -3., 1.)}, {0: (4., 0., 0., 0.)})
        self.assertEqual(result['position'], (2., 4., -3., 1.))
        self.assertEqual(result['0'], [2., 0.5, -1., -1.])
        with self.assertRaisesRegex(ValueError, 'missing uniform'):
            p.execute({0: (0.5, 4., -3., 1.)}, {})
        with self.assertRaisesRegex(ValueError, 'nonpositive'):
            p.execute({0: (0.5, 0., -3., 1.)}, {0: (4.,)})

    def test_shader_fail_closed(self):
        for data in (b'', module()[:-1], b'bad!' + module()[4:], module((250, 1, 41, 41)), module((57, 1, 80, 40))):
            with self.subTest(size=len(data)), self.assertRaises(ValueError):
                vertex['Program'](data)

    def test_attribute_endpoints_and_bounds(self):
        attr = vertex['attribute']
        self.assertEqual(attr(bytes((0, 127, 128, 255)), 0, 0x26), (0., 1., -1., vertex['f32'](-1 / 127)))
        self.assertEqual(attr(struct.pack('<2H', 0, 65535), 0, 0x12), (0., 1., 0, 1))
        self.assertEqual(attr(struct.pack('<2e', -0.5, 4.), 0, 0x11), (-0.5, 4., 0, 1))
        self.assertEqual(attr(struct.pack('<I', 511 | (512 << 10) | (1023 << 20) | (2 << 30)), 0, 0x69), (1., -1., vertex['f32'](-1 / 511), -1.))
        for fmt in (0, 0xff):
            with self.assertRaises(ValueError):
                attr(b'\0' * 16, 0, fmt)
        with self.assertRaises(ValueError):
            attr(b'\0' * 11, 0, 0x22)
        with self.assertRaises(ValueError):
            attr(b'\0' * 16, -4, 0x25)
        self.assertEqual(attr(bytes((0, 255)), 0, 0x0d), (0., 1., 0, 1))
        with self.assertRaises(ValueError):
            attr(struct.pack('<3f', math.nan, 0, 0), 0, 0x22)

    def test_pack_checksums_and_layout(self):
        shader, metadata = struct.pack('<5I', 0x07230203, 0x00010300, 0, 1, 0), b'{}'
        payload = shader + metadata
        index = struct.pack('<QQIIQ', 0x1234, 96, len(shader), len(metadata), pack['digest'](payload))
        header = struct.pack('<8sIIQQQ', b'SP2PACK1', 1, 1, 96, 96 + len(payload), pack['digest'](index)) + b'\0' * 24
        good = header + index + payload
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'fixture.pack'
            path.write_bytes(good)
            reader = pack['Pack'](path)
            try:
                self.assertEqual(reader.read('0000000000001234'), (shader, metadata))
                self.assertIsNone(reader.read('0000000000001235'))
            finally:
                reader.file.close()
            for at in (0, 8, 12, 16, 24, 32, 40, 64, 72, 80):
                broken = bytearray(good)
                broken[at] ^= 1
                path.write_bytes(broken)
                with self.subTest(offset=at), self.assertRaises(ValueError):
                    pack['Pack'](path)
            path.write_bytes(good[:-1])
            with self.assertRaises(ValueError):
                pack['Pack'](path)
            broken = bytearray(good)
            broken[-1] ^= 1
            path.write_bytes(broken)
            reader = pack['Pack'](path)
            try:
                with self.assertRaisesRegex(ValueError, 'payload checksum'):
                    reader.read('0000000000001234')
            finally:
                reader.file.close()


if __name__ == '__main__':
    unittest.main()
