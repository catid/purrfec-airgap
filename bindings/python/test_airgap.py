import unittest
import airgap


class Video(unittest.TestCase):
    def test_transfer(self):
        airgap.Receiver(width=160, height=120)
        payload = bytes(range(256)) * 2
        tx, rx = airgap.Sender(payload), airgap.Receiver()
        for fmt in range(8):
            rx.reset()
            frame = tx.render(0, fmt)
            with self.assertRaises(ValueError):
                rx.push(frame[:-1], format=fmt)
            stats = rx.push(frame, format=fmt, discontinuity=True)
            self.assertTrue(stats.transfer_complete)
            self.assertTrue(stats.manifest_ready)
            self.assertEqual(rx.payload(), payload)
        with self.assertRaises(ValueError):
            rx.push(frame, stride=-1)
        with self.assertRaises(ValueError):
            rx.push(frame, width=101, format=airgap.NV21)
