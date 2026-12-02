"""Synthetic tests for the 1.0.0.3850 staticinfo container helpers (no game data)."""
import pathlib, struct, sys, unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import iteminfo_codec as ic  # noqa: E402


class Container3850(unittest.TestCase):
    def setUp(self):
        self.keys = [7, 1990000, 42]
        self.names = {7: b'Alpha', 1990000: b'Climb_IceAxe', 42: b''}
        self.rows = {k: struct.pack('<II', k, i) + bytes(range(i + 3)) for i, k in enumerate(self.keys)}

    def test_round_trip(self):
        body, header = ic.write_table_3850(self.keys, self.rows, self.names)
        keys, rows, names, raw = ic.read_table_3850(body, header)
        self.assertEqual(keys, self.keys)
        self.assertEqual(rows, self.rows)
        self.assertEqual(names, self.names)
        self.assertEqual(b''.join(raw[k] for k in keys), header[2:])
        self.assertEqual(ic.write_table_3850(keys, rows, names), (body, header))

    def test_u16_keys(self):
        body, header = ic.write_table_3850([6600], {6600: b'\xc8\x19' + bytes(6)}, {6600: b'Store_Camp_Equipment'}, key_width=2)
        keys, _, names, _ = ic.read_table_3850(body, header, key_width=2)
        self.assertEqual((keys, names[6600]), ([6600], b'Store_Camp_Equipment'))

    def test_bad_header_rejected(self):
        body, header = ic.write_table_3850(self.keys, self.rows, self.names)
        with self.assertRaises(ic.RowError):
            ic.read_table_3850(body, header + b'\0')
        with self.assertRaises(ic.RowError):
            ic.read_table_3850(body[:-1], header)

    def test_iteminfo_row_conversion(self):
        row32 = struct.pack('<I', 12) + b'Climb_IceAxe' + struct.pack('<I', 1990000) + b'\x00\xff\xff' + bytes(9)
        name, row38 = ic.iteminfo_row_3732_to_3850(row32, 8379)
        self.assertEqual(name, b'Climb_IceAxe')
        self.assertEqual(struct.unpack_from('<II', row38, 0), (1990000, 8379))
        self.assertEqual(ic.static_info_index(row38), 8379)
        self.assertEqual(len(row38), len(row32) - 4 - 12 + 4)
        self.assertEqual(ic.iteminfo_row_3850_to_3732(name, row38), row32)


if __name__ == '__main__':
    unittest.main()
