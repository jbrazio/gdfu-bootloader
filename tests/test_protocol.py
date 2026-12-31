import unittest

from protocol import (
    CAP_AUTH,
    CAP_AUTH_SUPPORTED,
    CAP_FAST_LINK,
    FLAG_MORE,
    Frame,
    FrameError,
    PacketType,
    Profile,
    TransferEvent,
    TransferState,
    aes128,
    auth_crypt,
    auth_fingerprint,
    auth_session_keys,
    cmac,
    decode_frame,
    encode_frame,
    seal_data,
    seal_start,
)
from vectors import load_auth, load_vectors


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
        self.assertEqual({frame.profile for frame in frames}, set(Profile))

    def test_encoder_refuses_unknown_flags(self) -> None:
        """Catches the encoder emitting flag bits that every decoder rejects."""
        frame = Frame(PacketType.DATA, Profile.MHZ_433, 0x01020304, 1, 7, 192, b"\xAA", 0x02)
        with self.assertRaisesRegex(FrameError, "flags"):
            encode_frame(frame)


class AuthVectorTests(unittest.TestCase):
    """The `auth` section of tests/test-vectors.json (docs/PROTOCOL_AUTH.md)."""

    def setUp(self) -> None:
        self.auth = load_auth()
        self.key, self.challenge, self.nonce, self.k_enc, self.k_mac = (
            bytes.fromhex(self.auth[name]) for name in ("key", "challenge", "app_nonce", "k_enc", "k_mac"))
        self.target_id = int(self.auth["target_id"], 16)

    def frame(self, kind: PacketType, entry: dict, offset: int, session_id: int) -> bytes:
        return encode_frame(Frame(kind, Profile(self.auth["profile"]), self.target_id, session_id,
                                  int(entry.get("sequence", "0"), 16), offset, bytes.fromhex(entry["payload"]),
                                  entry.get("flags", 0)))

    def test_reference_cipher_matches_published_examples(self) -> None:
        """Catches an error in the AES or CMAC reference itself (FIPS 197 C.1, RFC 4493)."""
        self.assertEqual(aes128(bytes(range(16)), bytes.fromhex("00112233445566778899AABBCCDDEEFF")).hex(),
                         "69c4e0d86a7b0430d8cdb78070b4c55a")
        key = bytes.fromhex("2B7E151628AED2A6ABF7158809CF4F3C")
        message = bytes.fromhex("6BC1BEE22E409F96E93D7E117393172AAE2D8A571E03AC9C9EB76FAC45AF8E51"
                                "30C81C46A35CE411E5FBC1191A0A52EFF69F2445DF4F9B17AD2B417BE66C3710")
        for length, expected in ((0, "bb1d6929e95937287fa37d129b756746"), (16, "070a16b46b4d4144f79bdd9dd04a287c"),
                                 (40, "dfa66747de9ae63030ca32611497c827"), (64, "51f0bebf7e3b9d92fc49741779363cfe")):
            self.assertEqual(cmac(key, message[:length]).hex(), expected)

    def test_keys_and_fingerprint(self) -> None:
        """Catches a change of the key derivation, which would lock out every keyed target."""
        self.assertEqual(auth_fingerprint(self.key), bytes.fromhex(self.auth["fingerprint"]))
        self.assertEqual(auth_session_keys(self.key, self.challenge, self.nonce, self.target_id), (self.k_enc, self.k_mac))

    def test_beacon(self) -> None:
        """Catches a change of the 22-byte BEACON payload."""
        beacon = self.auth["beacon"]
        payload = bytes([5, CAP_FAST_LINK | CAP_AUTH | CAP_AUTH_SUPPORTED]) + self.challenge + bytes.fromhex(self.auth["fingerprint"])
        self.assertEqual(payload, bytes.fromhex(beacon["payload"]))
        self.assertEqual(self.frame(PacketType.BEACON, beacon, 0, 0), bytes.fromhex(beacon["hex"]))

    def test_sealed_start_and_data(self) -> None:
        """Catches a change of the tag input, the counter block or the sealed layout."""
        session_id = int(self.auth["session_id"], 16)
        start = self.auth["start"]
        self.assertEqual(seal_start(self.k_mac, bytes.fromhex(start["image"]), self.nonce, start["start_flags"]),
                         bytes.fromhex(start["payload"]))
        self.assertEqual(self.frame(PacketType.START, start, 0, session_id), bytes.fromhex(start["hex"]))
        for data in self.auth["data"]:
            offset, plain, payload = int(data["offset"], 16), bytes.fromhex(data["plain"]), bytes.fromhex(data["payload"])
            self.assertEqual(seal_data(self.k_enc, self.k_mac, offset, plain), payload)
            self.assertEqual(auth_crypt(self.k_enc, offset, payload[:-8]), plain)
            if "hex" in data:
                self.assertEqual(self.frame(PacketType.DATA, data, offset, session_id), bytes.fromhex(data["hex"]))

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
