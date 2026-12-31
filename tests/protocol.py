"""Reference GDFU v1 binary codec and receiver session rules."""

from __future__ import annotations

from dataclasses import dataclass
from enum import Enum, IntEnum
import struct
import zlib

MAGIC = b"GDFU"
VERSION = 1
HEADER = struct.Struct(">4sBBBBIQIIH")
CRC = struct.Struct(">I")
MAX_PAYLOAD = 192
FLAG_MORE = 0x01  # DATA in a fast-link session: another DATA frame follows
CAP_FAST_LINK = 0x01  # BEACON byte 1, SET_TX_POWER byte 1, its ACK payload byte 0
CAP_AUTH = 0x02  # BEACON byte 1: the target holds a key (docs/PROTOCOL_AUTH.md)
CAP_AUTH_SUPPORTED = 0x04  # BEACON byte 1: the target supports keys, with or without one set
NACK_AUTH = 16
AUTH_TAG_LEN = 8
AUTH_MAX_PLAIN = MAX_PAYLOAD - AUTH_TAG_LEN


class FrameError(ValueError):
    pass


class Profile(IntEnum):
    MHZ_433 = 1
    MHZ_868 = 2
    MHZ_915 = 3


class PacketType(IntEnum):
    BEACON = 1
    START = 2
    READY = 3
    DATA = 4
    ACK = 5
    NACK = 6
    STATUS = 7
    FINISH = 8
    COMPLETE = 9
    ABORT = 10
    ERROR = 11
    SET_TX_POWER = 12


@dataclass(frozen=True)
class Frame:
    packet_type: PacketType
    profile: Profile
    target_id: int
    session_id: int
    sequence: int
    offset: int
    payload: bytes = b""
    flags: int = 0


def encode_frame(frame: Frame) -> bytes:
    if not 0 <= frame.target_id <= 0xFFFFFFFF:
        raise FrameError("target ID out of range")
    if not 0 <= frame.session_id <= 0xFFFFFFFFFFFFFFFF:
        raise FrameError("session ID out of range")
    if not 0 <= frame.sequence <= 0xFFFFFFFF or not 0 <= frame.offset <= 0xFFFFFFFF:
        raise FrameError("sequence or offset out of range")
    if len(frame.payload) > MAX_PAYLOAD:
        raise FrameError("payload too large")
    if frame.flags & ~FLAG_MORE:
        raise FrameError("unsupported flags")
    raw = HEADER.pack(
        MAGIC,
        VERSION,
        int(frame.packet_type),
        int(frame.profile),
        frame.flags,
        frame.target_id,
        frame.session_id,
        frame.sequence,
        frame.offset,
        len(frame.payload),
    ) + frame.payload
    return raw + CRC.pack(zlib.crc32(raw) & 0xFFFFFFFF)


def decode_frame(raw: bytes) -> Frame:
    if len(raw) < HEADER.size + CRC.size:
        raise FrameError("frame too short")
    header = raw[:HEADER.size]
    magic, version, packet_type, profile, flags, target_id, session_id, sequence, offset, length = HEADER.unpack(header)
    if magic != MAGIC:
        raise FrameError("bad magic")
    if version != VERSION:
        raise FrameError("unsupported version")
    if flags & ~FLAG_MORE:
        raise FrameError("unsupported flags")
    if length > MAX_PAYLOAD or len(raw) != HEADER.size + length + CRC.size:
        raise FrameError("invalid length")
    expected_crc = CRC.unpack(raw[-CRC.size:])[0]
    actual_crc = zlib.crc32(raw[:-CRC.size]) & 0xFFFFFFFF
    if actual_crc != expected_crc:
        raise FrameError("CRC mismatch")
    try:
        return Frame(PacketType(packet_type), Profile(profile), target_id, session_id, sequence, offset, raw[HEADER.size:-CRC.size], flags)
    except ValueError as error:
        raise FrameError("unsupported packet type or profile") from error


def _xtime(a: int) -> int:
    return ((a << 1) ^ (0x1B if a & 0x80 else 0)) & 0xFF

def _make_sbox() -> bytes:
    sbox = bytearray(256)
    p = q = 1
    while True:
        p ^= _xtime(p)  # p *= 3
        for shift in (1, 2, 4):  # q /= 3
            q ^= (q << shift) & 0xFF
        if q & 0x80:
            q ^= 0x09
        rotated = q
        for shift in (1, 2, 3, 4):
            rotated ^= ((q << shift) | (q >> (8 - shift))) & 0xFF
        sbox[p] = rotated ^ 0x63
        if p == 1:
            sbox[0] = 0x63
            return bytes(sbox)

_SBOX = _make_sbox()

def aes128(key: bytes, block: bytes) -> bytes:
    """AES-128 encryption of one block. Test reference only: not constant-time."""
    round_key, state, rcon = bytearray(key), [a ^ b for a, b in zip(block, key, strict=True)], 1
    for round_index in range(1, 11):
        state = [_SBOX[state[(i + 4 * (i % 4)) % 16]] for i in range(16)]  # SubBytes and ShiftRows
        if round_index < 10:
            for c in range(0, 16, 4):
                col = state[c:c + 4]
                every = col[0] ^ col[1] ^ col[2] ^ col[3]
                state[c:c + 4] = [col[r] ^ every ^ _xtime(col[r] ^ col[(r + 1) % 4]) for r in range(4)]
        for i in range(16):
            if i < 4:
                round_key[i] ^= _SBOX[round_key[12 + (i + 1) % 4]] ^ (rcon if i == 0 else 0)
            else:
                round_key[i] ^= round_key[i - 4]
        rcon = _xtime(rcon)
        state = [a ^ b for a, b in zip(state, round_key)]
    return bytes(state)

def cmac(key: bytes, message: bytes) -> bytes:
    """AES-CMAC (RFC 4493)."""
    def double(value: bytes) -> bytes:
        number = int.from_bytes(value, "big") << 1
        return ((number & (1 << 128) - 1) ^ (0x87 if number >> 128 else 0)).to_bytes(16, "big")

    subkey = double(aes128(key, bytes(16)))
    whole = len(message) > 0 and len(message) % 16 == 0
    if not whole:
        subkey = double(subkey)
        message += b"\x80" + bytes(-(len(message) + 1) % 16)
    state = bytes(16)
    for i in range(0, len(message), 16):
        block = message[i:i + 16]
        if i + 16 == len(message):
            block = bytes(a ^ b for a, b in zip(block, subkey))
        state = aes128(key, bytes(a ^ b for a, b in zip(state, block)))
    return state

def auth_fingerprint(key: bytes) -> bytes:
    return cmac(key, b"\x03")[:4]

def auth_session_keys(key: bytes, challenge: bytes, app_nonce: bytes, target_id: int) -> tuple[bytes, bytes]:
    """Returns (K_enc, K_mac)."""
    context = challenge + app_nonce + target_id.to_bytes(4, "big")
    return cmac(key, b"\x01" + context), cmac(key, b"\x02" + context)

def auth_tag(k_mac: bytes, packet_type: PacketType, offset: int, body: bytes) -> bytes:
    return cmac(k_mac, bytes([packet_type]) + offset.to_bytes(4, "big") + body)[:AUTH_TAG_LEN]

def auth_crypt(k_enc: bytes, offset: int, data: bytes) -> bytes:
    """AES-128-CTR; encryption and decryption are the same operation."""
    stream = b"".join(aes128(k_enc, offset.to_bytes(4, "big") + bytes(11) + bytes([i])) for i in range((len(data) + 15) // 16))
    return bytes(a ^ b for a, b in zip(data, stream))

def seal_start(k_mac: bytes, image: bytes, app_nonce: bytes, start_flags: int = 0) -> bytes:
    body = image + bytes([start_flags, 0, 0, 0]) + app_nonce
    return body + auth_tag(k_mac, PacketType.START, 0, body)

def seal_data(k_enc: bytes, k_mac: bytes, offset: int, plain: bytes) -> bytes:
    if not 0 < len(plain) <= AUTH_MAX_PLAIN:
        raise FrameError("invalid plain length")
    body = auth_crypt(k_enc, offset, plain)
    return body + auth_tag(k_mac, PacketType.DATA, offset, body)

class TransferPhase(Enum):
    ADVERTISING = "advertising"
    RECEIVING = "receiving"
    FAILED = "failed"


@dataclass(frozen=True)
class TransferEvent:
    kind: str
    session_id: int
    sequence: int = 0
    offset: int = 0
    length: int = 0

    @classmethod
    def accept(cls, session_id: int) -> "TransferEvent":
        return cls("accept", session_id)

    @classmethod
    def data(cls, session_id: int, sequence: int, offset: int, length: int) -> "TransferEvent":
        return cls("data", session_id, sequence, offset, length)


@dataclass(frozen=True)
class ReceiveResult:
    confirmed_offset: int
    duplicate: bool


class TransferState:
    def __init__(self, target_id: int, profile: Profile) -> None:
        self.target_id = target_id
        self.profile = profile
        self.phase = TransferPhase.ADVERTISING
        self.session_id: int | None = None
        self.confirmed_offset = 0
        self._last_sequence: int | None = None
        self._last_offset: int | None = None

    def apply(self, event: TransferEvent) -> ReceiveResult:
        if event.kind == "accept":
            if self.phase is not TransferPhase.ADVERTISING or event.session_id == 0:
                raise FrameError("invalid session acceptance")
            self.phase = TransferPhase.RECEIVING
            self.session_id = event.session_id
            return ReceiveResult(self.confirmed_offset, False)
        if event.kind != "data" or self.phase is not TransferPhase.RECEIVING:
            raise FrameError("invalid transfer event")
        if event.session_id != self.session_id:
            raise FrameError("wrong session")
        if not 0 < event.length <= MAX_PAYLOAD:
            raise FrameError("invalid data length")
        if event.sequence == self._last_sequence and event.offset == self._last_offset:
            return ReceiveResult(self.confirmed_offset, True)
        if event.offset != self.confirmed_offset:
            raise FrameError("unexpected offset")
        self.confirmed_offset += event.length
        self._last_sequence = event.sequence
        self._last_offset = event.offset
        return ReceiveResult(self.confirmed_offset, False)
