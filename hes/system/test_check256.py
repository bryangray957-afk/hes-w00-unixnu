"""Offline checks for HES measurements. No ADB calls or image writes."""
import unittest
from struct import pack_into
from unittest.mock import patch
from zlib import crc32

import check256 as check
import plan256 as plan


def checkpoint_page(version=12, flags=0x46):
    b = bytearray(plan.B)
    pack_into('<QQQ', b, 0, version, 119494656, 18000000)
    pack_into('<II', b, 132, flags, 5)
    pack_into('<I', b, 164, 4092)
    pack_into('<I', b, 4092, crc32(b[:-4], check.MAGIC ^ 0xffffffff) ^ 0xffffffff)
    return b


class Measurements(unittest.TestCase):
    def test_checkpoint_crc_and_generation(self):
        page = checkpoint_page()
        with patch.object(check, 'blocks', return_value=page):
            self.assertEqual(check.checkpoint('dm-test', 512, 512)['version'], 12)
        bad = page.copy()
        bad[60] ^= 1
        for tail in [bad, checkpoint_page(13)]:
            with patch.object(check, 'blocks', side_effect=[page, tail]):
                with self.assertRaises(ValueError):
                    check.checkpoint('dm-test', 512, 512)

    def test_segment_boundary(self):
        data = (b'format: segment_type|valid_blocks\nheader\n0   ' +
                b'2|512 ' * 9 + b'1|12\n10    0|0  2|500\n')
        result = check.occupancy(data, 12, 9, 512)
        self.assertEqual(result['tail_valid_bytes'], 512 * plan.B)
        self.assertEqual(result['tail_used_segments'], 2)
        for bad in (data[:-8], data.replace(b'10 ', b'11 '), data.replace(b'500', b'513')):
            with self.assertRaises(ValueError):
                check.occupancy(bad, 12, 9, 512)

    def test_gpt_layout_and_corruption(self):
        primary = plan.simulate(0)
        self.assertEqual(primary, plan.simulate(1))
        self.assertEqual(primary[2][65], ('unixnu', 57510400, 124619263))
        self.assertEqual((plan.start - 4573184) * plan.B, 216830836736)
        self.assertEqual(plan.cut * plan.B, 256 * 2**30)
        for i, name in enumerate(['primary', 'backup']):
            prefix = 'gpt_sda_' + name
            h, a = [(plan.root / (prefix + suffix + '.bin')).read_bytes()
                    for suffix in ['_header','_entries']]
            plan.validate(h, a, i)
            for header, entries in [(h, a[:-1]), (h, bytes(len(a))), (bytes(len(h)), a)]:
                with self.assertRaises(ValueError):
                    plan.validate(header, entries, i)


if __name__ == '__main__':
    unittest.main()
