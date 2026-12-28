"""Cross-language Big-Endian 48-byte VoltFrame wire codec matching C++17 Module 1 & 2."""

from dataclasses import dataclass, field
from enum import IntEnum
import hashlib
import hmac
import struct

PROTOCOL_VERSION = 1
VOLT_FRAME_SIZE = 48
AUTH_PAYLOAD_SIZE = 32
AUTH_TAG_SIZE = 16
MIN_FREQ_MHZ = 40000
MAX_FREQ_MHZ = 60000

PAYLOAD_FMT = ">BBHQIiiII"
FRAME_FMT = ">BBHQIiiII16s"

assert struct.calcsize(PAYLOAD_FMT) == AUTH_PAYLOAD_SIZE
assert struct.calcsize(FRAME_FMT) == VOLT_FRAME_SIZE


class FrameType(IntEnum):
    TELEMETRY = 0x1
    BID = 0x2
    ASK = 0x3
    CLEAR = 0x4
    FAULT = 0x5


class PriorityTier(IntEnum):
    LIFE_SAFETY = 0
    ESSENTIAL = 1
    COMMERCIAL_RESIDENTIAL = 2
    DEFERRABLE = 3


class ClearingMode(IntEnum):
    BALANCED = 0
    PREDICTIVE_CLEAR = 1
    DROOP_FALLBACK = 2


@dataclass
class VoltFrame:
    version: int = PROTOCOL_VERSION
    frame_type: FrameType = FrameType.TELEMETRY
    priority_tier: PriorityTier = PriorityTier.COMMERCIAL_RESIDENTIAL
    node_id: int = 0
    timestamp_us: int = 0
    freq_mHz: int = 50000
    power_delta_W: int = 0
    predicted_5s_W: int = 0
    price_tick: int = 0
    seq_nonce: int = 0
    auth_tag: bytes = field(default_factory=lambda: b"\x00" * AUTH_TAG_SIZE)


def validate_fields(frame: VoltFrame) -> None:
    if frame.version != PROTOCOL_VERSION:
        raise ValueError(f"Unsupported version: {frame.version}")
    try:
        ftype = FrameType(int(frame.frame_type))
    except ValueError as exc:
        raise ValueError(f"Invalid frame type: {frame.frame_type}") from exc
    if not (0 <= int(frame.priority_tier) <= 3):
        raise ValueError(f"Invalid priority tier: {frame.priority_tier}")
    if ftype == FrameType.FAULT and frame.freq_mHz == 0:
        return
    if not (MIN_FREQ_MHZ <= frame.freq_mHz <= MAX_FREQ_MHZ):
        raise ValueError(f"Frequency out of bounds: {frame.freq_mHz}")


def sign_and_pack(frame: VoltFrame | dict, key_bytes: bytes) -> bytes:
    if isinstance(frame, dict):
        vf = VoltFrame(
            version=frame.get("version", PROTOCOL_VERSION),
            frame_type=FrameType(frame["frame_type"]),
            priority_tier=PriorityTier(frame["priority_tier"]),
            node_id=int(frame["node_id"]),
            timestamp_us=int(frame["timestamp_us"]),
            freq_mHz=int(frame["freq_mHz"]),
            power_delta_W=int(frame["power_delta_W"]),
            predicted_5s_W=int(frame.get("predicted_5s_W", 0)),
            price_tick=int(frame.get("price_tick", 0)),
            seq_nonce=int(frame["seq_nonce"]),
        )
    else:
        vf = frame

    validate_fields(vf)
    version_flags = ((vf.version & 0x0F) << 4) | (int(vf.frame_type) & 0x0F)
    payload_32 = struct.pack(
        PAYLOAD_FMT,
        version_flags,
        int(vf.priority_tier),
        vf.node_id,
        vf.timestamp_us,
        vf.freq_mHz,
        vf.power_delta_W,
        vf.predicted_5s_W,
        vf.price_tick,
        vf.seq_nonce,
    )
    tag_16 = hmac.new(key_bytes, payload_32, hashlib.sha256).digest()[:AUTH_TAG_SIZE]
    return payload_32 + tag_16


def verify_and_unpack(raw_bytes: bytes, key_bytes: bytes) -> VoltFrame:
    if len(raw_bytes) != VOLT_FRAME_SIZE:
        raise ValueError(f"Invalid frame size: {len(raw_bytes)} (expected 48)")

    payload_32 = raw_bytes[:AUTH_PAYLOAD_SIZE]
    recv_tag = raw_bytes[AUTH_PAYLOAD_SIZE:]
    expected_tag = hmac.new(key_bytes, payload_32, hashlib.sha256).digest()[:AUTH_TAG_SIZE]
    if not hmac.compare_digest(recv_tag, expected_tag):
        raise ValueError("AUTH_TAG_MISMATCH")

    (
        version_flags,
        priority_tier_raw,
        node_id,
        timestamp_us,
        freq_mHz,
        power_delta_W,
        predicted_5s_W,
        price_tick,
        seq_nonce,
        auth_tag,
    ) = struct.unpack(FRAME_FMT, raw_bytes)

    version = (version_flags >> 4) & 0x0F
    frame_type_raw = version_flags & 0x0F

    vf = VoltFrame(
        version=version,
        frame_type=FrameType(frame_type_raw),
        priority_tier=PriorityTier(priority_tier_raw),
        node_id=node_id,
        timestamp_us=timestamp_us,
        freq_mHz=freq_mHz,
        power_delta_W=power_delta_W,
        predicted_5s_W=predicted_5s_W,
        price_tick=price_tick,
        seq_nonce=seq_nonce,
        auth_tag=auth_tag,
    )
    validate_fields(vf)
    return vf


if __name__ == "__main__":
    dev_key = bytes.fromhex(
        "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
    )
    sample = VoltFrame(
        frame_type=FrameType.BID,
        priority_tier=PriorityTier.DEFERRABLE,
        node_id=4096,
        timestamp_us=1735382400123456,
        freq_mHz=49850,
        power_delta_W=-22000,
        predicted_5s_W=-18000,
        price_tick=125,
        seq_nonce=42,
    )
    wire = sign_and_pack(sample, dev_key)
    assert len(wire) == 48, f"Expected 48 bytes, got {len(wire)}"

    decoded = verify_and_unpack(wire, dev_key)
    assert decoded.node_id == 4096
    assert decoded.power_delta_W == -22000
    assert decoded.predicted_5s_W == -18000
    assert decoded.frame_type == FrameType.BID
    assert decoded.priority_tier == PriorityTier.DEFERRABLE

    # Verify negative int32 extremes
    neg_frame = VoltFrame(
        frame_type=FrameType.BID,
        priority_tier=PriorityTier.COMMERCIAL_RESIDENTIAL,
        node_id=7,
        timestamp_us=1000,
        freq_mHz=50000,
        power_delta_W=-2147483648,
        predicted_5s_W=2147483647,
        price_tick=1,
        seq_nonce=1,
    )
    neg_wire = sign_and_pack(neg_frame, dev_key)
    neg_decoded = verify_and_unpack(neg_wire, dev_key)
    assert neg_decoded.power_delta_W == -2147483648
    assert neg_decoded.predicted_5s_W == 2147483647

    # Verify tamper rejection
    tampered = bytearray(wire)
    tampered[19] ^= 0x01
    try:
        verify_and_unpack(bytes(tampered), dev_key)
        raise AssertionError("Tampered frame was not rejected!")
    except ValueError as exc:
        assert "AUTH_TAG_MISMATCH" in str(exc)

    print("[PASS] volt_wire.py self-test: 48-byte BE codec, negative int32, HMAC tamper rejection OK")
