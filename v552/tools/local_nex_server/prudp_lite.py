"""Minimal RFC 6455 WebSocket helpers and NEX PRUDPLite v1 packet codec."""

from __future__ import annotations

import asyncio
import base64
from dataclasses import dataclass, field
import hashlib
import hmac
import os
import struct

WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

WS_OP_CONTINUATION = 0x0
WS_OP_TEXT = 0x1
WS_OP_BINARY = 0x2
WS_OP_CLOSE = 0x8
WS_OP_PING = 0x9
WS_OP_PONG = 0xA

PRUDP_MAGIC = 0x80

PKT_SYN = 0
PKT_CONNECT = 1
PKT_DATA = 2
PKT_DISCONNECT = 3
PKT_PING = 4

FLAG_ACK = 0x0010
FLAG_RELIABLE = 0x0020
FLAG_NEED_ACK = 0x0040
FLAG_HAS_SIZE = 0x0080
FLAG_MULTI_ACK = 0x2000

OPT_SUPPORTED_FUNCTIONS = 0
OPT_CONNECTION_SIGNATURE = 1
OPT_FRAGMENT_ID = 2
OPT_MAX_SUBSTREAM_ID = 3
OPT_MINOR_VERSION = 4
OPT_LITE_SIGNATURE = 0x80

# PRUDPLite v1 (Switch WebSocket) 12-byte little-endian header:
#   0x00 B magic (0x80)
#   0x01 B opt_size
#   0x02 H payload_size
#   0x04 B stream_types (high nibble = src stream type, low nibble = dst stream type)
#   0x05 B src_port
#   0x06 B dst_port
#   0x07 B fragment_id
#   0x08 H type_flags ((flags & 0xFFF0) | (packet_type & 0x000F))
#   0x0A H seq_id
_HEADER_FMT = "<BBHBBBBHH"
_HEADER_SIZE = struct.calcsize(_HEADER_FMT)  # 12 bytes


def swap_stream_types(stream_types: int) -> int:
    """Swap high/low stream type nibbles when constructing a reply header."""
    return ((stream_types & 0x0F) << 4) | ((stream_types >> 4) & 0x0F)


def ws_accept_key(sec_key: str) -> str:
    """Compute RFC 6455 Sec-WebSocket-Accept header value."""
    digest = hashlib.sha1((sec_key.strip() + WS_GUID).encode("ascii")).digest()
    return base64.b64encode(digest).decode("ascii")


def _xor_mask(data: bytes, mask: bytes) -> bytes:
    if not data:
        return b""
    return bytes(b ^ mask[i & 3] for i, b in enumerate(data))


async def ws_server_handshake(
    reader: asyncio.StreamReader,
    writer: asyncio.StreamWriter,
) -> dict[str, str]:
    """Perform an RFC 6455 server-side WebSocket handshake."""
    raw = await reader.readuntil(b"\r\n\r\n")
    lines = raw.decode("iso-8859-1").split("\r\n")
    headers: dict[str, str] = {}
    for line in lines[1:]:
        if ":" in line:
            k, v = line.split(":", 1)
            headers[k.strip().lower()] = v.strip()

    sec_key = headers.get("sec-websocket-key")
    if not sec_key:
        raise ValueError("missing Sec-WebSocket-Key header")

    resp_lines = [
        "HTTP/1.1 101 Switching Protocols",
        "Upgrade: websocket",
        "Connection: Upgrade",
        f"Sec-WebSocket-Accept: {ws_accept_key(sec_key)}",
    ]
    proto = headers.get("sec-websocket-protocol", "")
    if proto:
        offered = [p.strip() for p in proto.split(",") if p.strip()]
        if "NEX" in offered:
            resp_lines.append("Sec-WebSocket-Protocol: NEX")
        elif offered:
            resp_lines.append(f"Sec-WebSocket-Protocol: {offered[0]}")

    response = ("\r\n".join(resp_lines) + "\r\n\r\n").encode("iso-8859-1")
    writer.write(response)
    await writer.drain()
    return headers


async def ws_read_frame(reader: asyncio.StreamReader) -> tuple[int, bytes]:
    """Read a single RFC 6455 frame and return (opcode, payload)."""
    b0, b1 = await reader.readexactly(2)
    opcode = b0 & 0x0F
    masked = bool(b1 & 0x80)
    length = b1 & 0x7F

    if length == 126:
        (length,) = struct.unpack("!H", await reader.readexactly(2))
    elif length == 127:
        (length,) = struct.unpack("!Q", await reader.readexactly(8))

    mask = await reader.readexactly(4) if masked else b""
    payload = await reader.readexactly(length) if length else b""
    if masked:
        payload = _xor_mask(payload, mask)
    return opcode, payload


async def ws_write_frame(
    writer: asyncio.StreamWriter,
    opcode: int,
    payload: bytes = b"",
    mask: bool = False,
) -> None:
    """Write a single RFC 6455 frame (FIN=1)."""
    b0 = 0x80 | (opcode & 0x0F)
    length = len(payload)
    mask_bit = 0x80 if mask else 0x00

    header = bytearray([b0])
    if length < 126:
        header.append(mask_bit | length)
    elif length <= 0xFFFF:
        header.append(mask_bit | 126)
        header.extend(struct.pack("!H", length))
    else:
        header.append(mask_bit | 127)
        header.extend(struct.pack("!Q", length))

    if mask:
        mask_key = os.urandom(4)
        header.extend(mask_key)
        writer.write(bytes(header) + _xor_mask(payload, mask_key))
    else:
        writer.write(bytes(header) + payload)
    await writer.drain()


def calc_connection_signature(access_key: bytes, payload: bytes) -> bytes:
    """Compute PRUDPLite connection signature using HMAC-MD5."""
    return hmac.new(access_key, payload, hashlib.md5).digest()


def encode_options(options: dict[int, bytes]) -> bytes:
    """Encode PRUDPLite TLV options."""
    out = bytearray()
    for opt_id, value in options.items():
        if len(value) > 255:
            raise ValueError(f"option {opt_id} exceeds 255 bytes")
        out.append(opt_id & 0xFF)
        out.append(len(value))
        out.extend(value)
    return bytes(out)


def decode_options(data: bytes) -> dict[int, bytes]:
    """Decode PRUDPLite TLV options."""
    options: dict[int, bytes] = {}
    pos = 0
    end = len(data)
    while pos < end:
        if pos + 2 > end:
            raise ValueError("truncated PRUDPLite option header")
        opt_id = data[pos]
        opt_len = data[pos + 1]
        pos += 2
        if pos + opt_len > end:
            raise ValueError("truncated PRUDPLite option value")
        options[opt_id] = data[pos : pos + opt_len]
        pos += opt_len
    return options


@dataclass
class PrudpLitePacket:
    """NEX PRUDPLite v1 (Switch WebSocket) packet."""

    packet_type: int
    flags: int = 0
    stream_types: int = 0
    src_port: int = 0
    dst_port: int = 0
    fragment_id: int = 0
    seq_id: int = 0
    options: dict[int, bytes] = field(default_factory=dict)
    payload: bytes = b""

    def encode(self) -> bytes:
        opt_bytes = encode_options(self.options)
        type_flags = (self.flags & 0xFFF0) | (self.packet_type & 0x000F)
        header = struct.pack(
            _HEADER_FMT,
            PRUDP_MAGIC,
            len(opt_bytes),
            len(self.payload),
            self.stream_types & 0xFF,
            self.src_port & 0xFF,
            self.dst_port & 0xFF,
            self.fragment_id & 0xFF,
            type_flags,
            self.seq_id & 0xFFFF,
        )
        return header + opt_bytes + self.payload

    @classmethod
    def decode(cls, data: bytes) -> PrudpLitePacket:
        if len(data) < _HEADER_SIZE:
            raise ValueError(f"PRUDPLite packet too short: {len(data)}")
        (
            magic,
            opt_size,
            payload_size,
            stream_types,
            src_port,
            dst_port,
            fragment_id,
            type_flags,
            seq_id,
        ) = struct.unpack(_HEADER_FMT, data[:_HEADER_SIZE])
        if magic != PRUDP_MAGIC:
            raise ValueError(f"invalid PRUDPLite magic: 0x{magic:02x}")
        opt_end = _HEADER_SIZE + opt_size
        payload_end = opt_end + payload_size
        if payload_end > len(data):
            raise ValueError(
                f"truncated PRUDPLite packet: need {payload_end}, got {len(data)}"
            )
        options = decode_options(data[_HEADER_SIZE:opt_end])
        payload = data[opt_end:payload_end]
        return cls(
            packet_type=type_flags & 0x000F,
            flags=type_flags & 0xFFF0,
            stream_types=stream_types,
            src_port=src_port,
            dst_port=dst_port,
            fragment_id=fragment_id,
            seq_id=seq_id,
            options=options,
            payload=payload,
        )
