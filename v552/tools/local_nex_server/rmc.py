"""Minimal NEX binary stream reader/writer and RMC framing helpers."""

from __future__ import annotations

from dataclasses import dataclass
import datetime
import hashlib
import hmac
import secrets
import struct


class StreamOut:
    """Little-endian NEX binary stream writer."""

    def __init__(self) -> None:
        self._buf = bytearray()

    def raw(self, data: bytes) -> StreamOut:
        self._buf.extend(data)
        return self

    def u8(self, value: int) -> StreamOut:
        self._buf.append(value & 0xFF)
        return self

    def u16(self, value: int) -> StreamOut:
        self._buf.extend(struct.pack("<H", value & 0xFFFF))
        return self

    def u32(self, value: int) -> StreamOut:
        self._buf.extend(struct.pack("<I", value & 0xFFFFFFFF))
        return self

    def u64(self, value: int) -> StreamOut:
        self._buf.extend(struct.pack("<Q", value & 0xFFFFFFFFFFFFFFFF))
        return self

    def pid(self, value: int) -> StreamOut:
        """Write a Switch NEX 4.x PID (uint64)."""
        return self.u64(value)

    def datetime(self, value: int) -> StreamOut:
        """Write a packed NEX DateTime (uint64)."""
        return self.u64(value)

    def bool(self, value: bool) -> StreamOut:
        return self.u8(1 if value else 0)

    def string(self, value: str) -> StreamOut:
        encoded = value.encode("utf-8") + b"\x00"
        self.u16(len(encoded))
        self._buf.extend(encoded)
        return self

    def buffer(self, value: bytes) -> StreamOut:
        self.u32(len(value))
        self._buf.extend(value)
        return self

    def qbuffer(self, value: bytes) -> StreamOut:
        self.u16(len(value))
        self._buf.extend(value)
        return self

    def structure(self, version: int, body: bytes) -> StreamOut:
        """Write a versioned NEX 4.x Structure (u8 version + u32 len + body)."""
        return self.u8(version).buffer(body)

    def data(self) -> bytes:
        return bytes(self._buf)


class StreamIn:
    """Little-endian NEX binary stream reader."""

    def __init__(self, data: bytes) -> None:
        self._data = data
        self._pos = 0

    def _take(self, n: int) -> bytes:
        end = self._pos + n
        if end > len(self._data):
            raise ValueError(f"stream underflow: need {n}, have {len(self._data) - self._pos}")
        chunk = self._data[self._pos : end]
        self._pos = end
        return chunk

    def raw(self, n: int) -> bytes:
        return self._take(n)

    def u8(self) -> int:
        return self._take(1)[0]

    def u16(self) -> int:
        return struct.unpack("<H", self._take(2))[0]

    def u32(self) -> int:
        return struct.unpack("<I", self._take(4))[0]

    def u64(self) -> int:
        return struct.unpack("<Q", self._take(8))[0]

    def bool(self) -> bool:
        return self.u8() != 0

    def string(self) -> str:
        length = self.u16()
        raw = self._take(length)
        if raw.endswith(b"\x00"):
            raw = raw[:-1]
        return raw.decode("utf-8", errors="replace")

    def buffer(self) -> bytes:
        return self._take(self.u32())

    def qbuffer(self) -> bytes:
        return self._take(self.u16())

    def remaining(self) -> bytes:
        data = self._data[self._pos :]
        self._pos = len(self._data)
        return data

    def available(self) -> int:
        return len(self._data) - self._pos


@dataclass
class RmcRequest:
    """Decoded NEX RMC request."""

    proto_id: int
    call_id: int
    method_id: int
    params: bytes


def _write_proto_id(out: StreamOut, proto_id: int) -> None:
    if proto_id < 0x7F:
        out.u8(proto_id)
    else:
        out.u8(0x7F).u16(proto_id)


def decode_rmc_request(data: bytes) -> RmcRequest:
    """Decode an RMC request frame."""
    outer = StreamIn(data)
    size = outer.u32()
    body = StreamIn(outer.raw(size))
    proto_byte = body.u8()
    proto_id = proto_byte & 0x7F
    if proto_id == 0x7F:
        proto_id = body.u16()
    call_id = body.u32()
    method_id = body.u32()
    return RmcRequest(
        proto_id=proto_id,
        call_id=call_id,
        method_id=method_id,
        params=body.remaining(),
    )


def encode_rmc_request(proto_id: int, call_id: int, method_id: int, params: bytes = b"") -> bytes:
    """Encode an RMC request frame (bit 7 set on proto_byte)."""
    inner = StreamOut()
    if proto_id < 0x7F:
        inner.u8(0x80 | proto_id)
    else:
        inner.u8(0xFF).u16(proto_id)
    inner.u32(call_id).u32(method_id).raw(params)
    payload = inner.data()
    return StreamOut().u32(len(payload)).raw(payload).data()


def encode_rmc_success(proto_id: int, call_id: int, method_id: int, body: bytes = b"") -> bytes:
    """Encode a successful RMC response frame."""
    inner = StreamOut()
    _write_proto_id(inner, proto_id)
    inner.u8(1).u32(call_id).u32(method_id | 0x8000).raw(body)
    payload = inner.data()
    return StreamOut().u32(len(payload)).raw(payload).data()


def encode_rmc_error(proto_id: int, call_id: int, error_code: int) -> bytes:
    """Encode an error RMC response frame."""
    inner = StreamOut()
    _write_proto_id(inner, proto_id)
    inner.u8(0).u32(error_code).u32(call_id)
    payload = inner.data()
    return StreamOut().u32(len(payload)).raw(payload).data()


def nex_datetime(dt: datetime.datetime | None = None) -> int:
    """Encode a UTC datetime into the packed 64-bit NEX DateTime format."""
    if dt is None:
        dt = datetime.datetime.now(datetime.timezone.utc)
    return (
        (dt.second & 0x3F)
        | ((dt.minute & 0x3F) << 6)
        | ((dt.hour & 0x1F) << 12)
        | ((dt.day & 0x1F) << 17)
        | ((dt.month & 0x0F) << 22)
        | (dt.year << 26)
    )


def rc4(key: bytes, data: bytes) -> bytes:
    """Minimal RC4 stream cipher (used by NEX Kerberos tickets)."""
    s = list(range(256))
    j = 0
    key_len = len(key)
    for i in range(256):
        j = (j + s[i] + key[i % key_len]) & 0xFF
        s[i], s[j] = s[j], s[i]
    out = bytearray(len(data))
    i = 0
    j = 0
    for idx, byte in enumerate(data):
        i = (i + 1) & 0xFF
        j = (j + s[i]) & 0xFF
        s[i], s[j] = s[j], s[i]
        out[idx] = byte ^ s[(s[i] + s[j]) & 0xFF]
    return bytes(out)


def kerberos_encrypt(key: bytes, data: bytes) -> bytes:
    """Encrypt a NEX Kerberos payload: RC4(key, data) || HMAC-MD5(key, encrypted)."""
    encrypted = rc4(key, data)
    mac = hmac.new(key, encrypted, hashlib.md5).digest()
    return encrypted + mac


def kerberos_decrypt(key: bytes, data: bytes) -> bytes:
    """Verify HMAC-MD5 and decrypt a NEX Kerberos payload."""
    if len(data) < 0x10:
        raise ValueError("Kerberos buffer too short")
    encrypted, mac = data[:-0x10], data[-0x10:]
    expected = hmac.new(key, encrypted, hashlib.md5).digest()
    if not hmac.compare_digest(mac, expected):
        raise ValueError("Invalid Kerberos HMAC-MD5 checksum")
    return rc4(key, encrypted)


def derive_kerberos_key_new(password: bytes, pid: int) -> bytes:
    """NEX KeyDerivationNew(base_count=1, pid_count=1)."""
    key = hashlib.md5(password).digest()
    return hashlib.md5(key + struct.pack("<Q", pid)).digest()


def build_client_ticket(
    *,
    source_key: bytes,
    server_key: bytes,
    source_pid: int,
    target_pid: int = 2,
    session_key: bytes | None = None,
    timestamp: int | None = None,
) -> tuple[bytes, bytes]:
    """Build an encrypted Switch NEX 4.x ClientTicket (ticket_version=1, pid_size=8, key_size=32)."""
    if session_key is None:
        session_key = secrets.token_bytes(32)
    if len(session_key) != 32:
        raise ValueError(f"session_key must be 32 bytes, got {len(session_key)}")
    if timestamp is None:
        timestamp = nex_datetime()

    # ServerTicket plaintext: DateTime(u64) + source(pid u64) + session_key(32B)
    server_plain = (
        StreamOut()
        .datetime(timestamp)
        .pid(source_pid)
        .raw(session_key)
        .data()
    )
    ticket_key = secrets.token_bytes(16)
    final_server_key = hashlib.md5(server_key + ticket_key).digest()
    server_encrypted = kerberos_encrypt(final_server_key, server_plain)
    internal = StreamOut().buffer(ticket_key).buffer(server_encrypted).data()

    # ClientTicket plaintext: session_key(32B) + target(pid u64) + internal(buffer)
    client_plain = (
        StreamOut()
        .raw(session_key)
        .pid(target_pid)
        .buffer(internal)
        .data()
    )
    return kerberos_encrypt(source_key, client_plain), session_key
