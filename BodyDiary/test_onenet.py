"""Offline regression tests. No account or network needed."""
import time
import unittest
from serial_transport import Board
from onenet_server import parse_properties

class TestFeed(unittest.TestCase):
    def setUp(self):
        self.device=Board('unused')

    def test_real_stream_contract(self):
        d=self.device
        d.consume('#BOARD,5,0,270,0,0,0,0,5,3,3')
        d.consume('110,0,124,0,-1,-1,29.24,34.56,602.3,0,0,57,65535')
        d.consume('111,0,122,0,-1,-1,29.24,34.56,602.3,0,0,57,0')
        p=parse_properties(d.read_properties())
        self.assertFalse(p['finger_present'])
        self.assertIsNone(p['hr'])
        self.assertIsNone(p['spo2'])
        self.assertEqual(p['ctrl']['scene_id']['value'],5)
        self.assertEqual(p['ctrl']['target_temp']['value'],27)
        self.assertEqual(d.status()['gaps'],0)
        self.assertEqual(d.status()['join_error'],3)
        self.assertEqual(d.status()['accepted'],0)

    def test_lost_data_and_stale_input(self):
        d=self.device
        d.consume('110,0,124,0,88,96,29.24,34.56,602.3,0,-1,1,1')
        p=parse_properties(d.read_properties())
        self.assertIsNone(p['temp'])
        self.assertIsNone(p['light'])
        self.assertIsNone(p['hr'])
        self.assertIsNone(p['ctrl']['is_night']['value'])
        d.stamp-=4000
        with self.assertRaises(RuntimeError):d.read_properties()

    def test_demo_flag_ignored(self):
        self.device.consume('110,0,124,0,88,96,29.24,34.56,602.3,1,0,319,1')
        self.assertEqual(self.device.status()['frames'],0)

    def test_valid_frame(self):
        d=self.device
        d.consume('70000,0,72000,0,88,96,29.24,34.56,602.3,1,0,63,1')
        p=parse_properties(d.read_properties())
        self.assertEqual((p['hr'],p['spo2']),(88,96))
        self.assertTrue(p['light_valid'])
        d.consume('110,0,124,0,-1,-1,29.24,34.56,602.3,0,0,57,2')
        p=parse_properties(d.read_properties())
        self.assertIsNone(p['hr'])
        self.assertIsNone(p['spo2'])

if __name__=='__main__':unittest.main()

