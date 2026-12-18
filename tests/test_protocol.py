import unittest

from protocol import (
    FLAG_MORE,
    Frame,
    FrameError,
    PacketType,
    Profile,
    TransferEvent,
    TransferState,
    decode_frame,
    encode_frame,
)
from vectors import load_vectors


class FrameTests(unittest.TestCase):
    def test_set_tx_power_frame_round_trips(self) -> None:
        """Catches packet-type drift for target power synchronization."""
        frame = Frame(
            packet_type=PacketType.SET_TX_POWER,
            profile=Profile.MHZ_433,
            target_id=0x01020304,
            session_id=1,
            sequence=1,
            offset=0,
            payload=b"\x16",
        )
        self.assertEqual(decode_frame(encode_frame(frame)), frame)

class VectorTests(unittest.TestCase):
    """Wire bytes live in tests/test-vectors.json, shared with gdfu-proxy and gdfu."""

    def test_valid_vectors_decode_to_their_fields_and_encode_back(self) -> None:
        """Catches endian, length, flag, profile, and CRC regressions in RF framing."""
        for vector in load_vectors():
            if vector.frame is None:
                continue
            with self.subTest(vector=vector.name):
                self.assertEqual(decode_frame(vector.raw), vector.frame)
                self.assertEqual(encode_frame(vector.frame), vector.raw)

    def test_invalid_vectors_are_rejected_with_their_error(self) -> None:
        """Catches corrupt CRCs, unknown flags, or bad lengths reaching packet processing."""
        for vector in load_vectors():
            if vector.frame is not None:
                continue
            with self.subTest(vector=vector.name):
                with self.assertRaisesRegex(FrameError, vector.error):
                    decode_frame(vector.raw)

    def test_vectors_cover_fast_link_and_every_profile(self) -> None:
        """Catches the shared file losing coverage of MORE or a radio profile."""
        frames = [vector.frame for vector in load_vectors() if vector.frame is not None]
        self.assertTrue(any(frame.flags & FLAG_MORE for frame in frames))
        self.assertTrue({Profile.MHZ_433, Profile.MHZ_915} <= {frame.profile for frame in frames})

    def test_encoder_refuses_unknown_flags(self) -> None:
        """Catches the encoder emitting flag bits that every decoder rejects."""
        frame = Frame(PacketType.DATA, Profile.MHZ_433, 0x01020304, 1, 7, 192, b"\xAA", 0x02)
        with self.assertRaisesRegex(FrameError, "flags"):
            encode_frame(frame)


class TransferStateTests(unittest.TestCase):
    def test_receiving_duplicate_data_does_not_advance_confirmed_offset(self) -> None:
        """Catches duplicate RF DATA being treated as fresh flash input."""
        state = TransferState(target_id=0x01020304, profile=Profile.MHZ_433)
        state.apply(TransferEvent.accept(session_id=1))
        state.apply(TransferEvent.data(session_id=1, sequence=0, offset=0, length=16))

        result = state.apply(
            TransferEvent.data(session_id=1, sequence=0, offset=0, length=16)
        )

        self.assertEqual(result.confirmed_offset, 16)
        self.assertTrue(result.duplicate)

    def test_wrong_session_cannot_change_active_transfer(self) -> None:
        """Catches nearby radio traffic changing a selected target session."""
        state = TransferState(target_id=0x01020304, profile=Profile.MHZ_433)
        state.apply(TransferEvent.accept(session_id=1))

        with self.assertRaisesRegex(FrameError, "session"):
            state.apply(TransferEvent.data(session_id=2, sequence=0, offset=0, length=16))

        self.assertEqual(state.confirmed_offset, 0)


if __name__ == "__main__":
    unittest.main()
