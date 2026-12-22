"""Tests of the real FL script with fake host modules. No actual MIDI or FL is exercised."""
import importlib.util
import pathlib
import sys
import types
import unittest
from unittest.mock import patch

PATH = pathlib.Path(__file__).resolve().parents[1] / "fl_bridge/BitHop/device_BitHop.py"


def packet(op=1, session=1337, seq=1, expected=0, desired=0, flags=0):
    def pack(v, n):
        return [(v >> (7 * j)) & 127 for j in range(n)]
    return bytes([240, 125, 66, 72, 1, op, *pack(session, 3), *pack(seq, 2),
                  *pack(expected, 2), *pack(desired, 2), flags, 247])


class BridgeTests(unittest.TestCase):
    def setUp(self):
        self.bpm, self.play, self.rec = 113.125, False, False
        self.assigned, self.safe, self.api = True, True, 38
        self.sent, self.sets = [], []
        self.after = None
        def put(bpm):
            self.sets.append(bpm)
            self.bpm = bpm if self.after is None else self.after
        hooks = {
            "device": types.SimpleNamespace(isAssigned=lambda: self.assigned, midiOutSysex=self.sent.append),
            "mixer": types.SimpleNamespace(setCurrentTempo=put, getCurrentTempo=lambda: self.bpm),
            "transport": types.SimpleNamespace(isPlaying=lambda: self.play, isRecording=lambda: self.rec),
            "general": types.SimpleNamespace(safeToEdit=lambda: self.safe, getVersion=lambda: self.api)
        }
        spec = importlib.util.spec_from_file_location("bridge", PATH)
        self.bridge = importlib.util.module_from_spec(spec)
        with patch.dict(sys.modules, hooks):
            spec.loader.exec_module(self.bridge)
        self.bridge.OnInit()

    def send(self, raw):
        e = types.SimpleNamespace(sysex=raw, handled=False)
        self.sent.clear()
        self.bridge.OnSysEx(e)
        return self.sent[-1] if self.sent else None

    def hello(self):
        self.assertEqual(self.send(packet()), packet(65, expected=1131, desired=1131))

    def apply(self, i=2, expected=1131, desired=1285, flags=1, sid=1337):
        return self.send(packet(2, sid, i, expected, desired, flags))

    def test_roundtrip_exact_restore_even_for_fractional_start(self):
        self.hello()
        self.assertEqual(self.apply(), packet(66, seq=2, expected=1131, desired=1285))
        self.assertEqual(self.send(packet(3, seq=3, expected=1285, flags=1)),
                         packet(67, seq=3, expected=1285, desired=1131))
        self.assertEqual(self.sets, [128.5, 113.125])

    def test_protocol_version_truncation_non_7bit_reserved_zero_ids_and_garbage(self):
        good = packet()
        for raw in (b"", good[:-1], good[1:], good + b"x", packet(seq=0),
                    packet(session=0), good[:4]+b"\x02"+good[5:],
                    good[:6]+b"\x83"+good[7:], packet(op=97)):
            self.assertIsNone(self.send(raw))
        self.assertEqual(self.sets, [])

    def test_capability_gate_and_unassigned_output(self):
        self.api = 37
        self.assertEqual(self.send(packet())[-2], 1)
        self.api = 38
        self.assigned = False
        self.assertIsNone(self.send(packet()))
        self.assertIsNone(self.apply())
        self.assertFalse(self.sets)

    def test_no_owner_or_wrong_owner_busy_lease(self):
        self.assertEqual(self.apply()[-2], 2)
        self.hello()
        self.assertEqual(self.send(packet(session=123))[-2], 7)
        self.assertEqual(self.apply(sid=123)[-2], 2)
        self.assertFalse(self.sets)

    def test_stopped_editable_and_confirmed_even_for_restore(self):
        self.hello()
        self.play = True
        self.assertEqual(self.apply()[-2], 3)
        self.play = False
        self.assertEqual(self.apply()[-2], 2)  # same packet cannot replay later
        self.rec = True
        self.assertEqual(self.apply(3)[-2], 3)
        self.rec, self.safe = False, False
        self.assertEqual(self.apply(4)[-2], 3)
        self.safe = True
        self.assertEqual(self.apply(5, flags=0)[-2], 4)
        self.assertEqual(self.apply(6, flags=3)[-2], 4)
        self.assertFalse(self.sets)
        self.assertEqual(self.apply(7)[-2], 0)
        self.assertEqual(self.send(packet(3, seq=8, expected=1285))[-2], 4)
        self.assertEqual(self.sets, [128.5])

    def test_compare_and_swap_rejects_stale_ui_and_bad_values(self):
        self.hello()
        self.bpm = 117
        self.assertEqual(self.apply()[-2], 5)
        self.assertEqual(self.apply(3, 1170, 100)[-2], 5)
        self.assertEqual(self.apply(4, 1170, 4001)[-2], 5)
        self.assertFalse(self.sets)

    def test_restore_refuses_tiny_external_change_below_display_precision(self):
        self.hello()
        self.apply()
        self.bpm = 128.51
        self.assertEqual(self.send(packet(3, seq=3, expected=1285, flags=1))[-2], 6)
        self.assertEqual(self.sets, [128.5])

    def test_bad_readback_and_restore_fail_closed(self):
        self.hello()
        self.after = 126
        self.assertEqual(self.apply(), packet(66, seq=2, expected=1131, desired=1260, flags=6))
        self.assertEqual(self.send(packet(3, seq=3, expected=1260, flags=1))[-2], 6)
        self.assertEqual(self.sets, [128.5])

    def test_duplicate_writes_and_stale_sequence_are_ignored(self):
        self.hello()
        self.apply()
        self.assertEqual(self.apply()[-2], 2)
        self.assertEqual(self.send(packet())[-2], 2)
        self.assertEqual(self.sets, [128.5])

    def test_release_allows_another_session_without_premature_handoff(self):
        self.hello()
        self.assertIsNone(self.send(packet(4, session=17, seq=2)))
        self.assertEqual(self.send(packet(session=17))[-2], 7)
        self.assertIsNone(self.send(packet(4, seq=1)))
        self.assertEqual(self.send(packet(session=17))[-2], 7)
        self.assertIsNone(self.send(packet(4, seq=2)))
        self.assertEqual(self.send(packet(session=17))[-2], 0)
        self.assertEqual(self.apply()[-2], 2)
        self.assertFalse(self.sets)

    def test_loading_and_expiry_revoke_and_require_fresh_session(self):
        self.hello()
        self.bridge.OnProjectLoad(0)
        self.assertEqual(self.send(packet(session=999))[-2], 2)
        self.bridge.OnProjectLoad(100)
        self.assertEqual(self.apply()[-2], 2)
        self.assertEqual(self.send(packet())[-2], 2)
        self.assertEqual(self.send(packet(session=999))[-2], 0)
        with patch.object(self.bridge.time, "monotonic", return_value=self.bridge._seen + 301):
            self.assertEqual(self.apply(sid=999)[-2], 2)
            self.assertEqual(self.send(packet(session=998))[-2], 0)
        self.assertFalse(self.sets)


if __name__ == "__main__":
    unittest.main()
