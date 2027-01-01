"""Minimal asyncio local NEX server (Auth + Secure) over loopback WebSocket."""

from __future__ import annotations

import argparse
import asyncio
import hashlib
import logging
import secrets
import socket
import struct
from typing import Any

from .prudp_lite import (
    FLAG_ACK,
    FLAG_MULTI_ACK,
    FLAG_NEED_ACK,
    FLAG_RELIABLE,
    OPT_CONNECTION_SIGNATURE,
    OPT_SUPPORTED_FUNCTIONS,
    PKT_CONNECT,
    PKT_DATA,
    PKT_DISCONNECT,
    PKT_PING,
    PKT_SYN,
    PrudpLitePacket,
    WS_OP_BINARY,
    WS_OP_CLOSE,
    WS_OP_PING,
    WS_OP_PONG,
    calc_connection_signature,
    swap_stream_types,
    ws_read_frame,
    ws_server_handshake,
    ws_write_frame,
)
from .rmc import (
    RmcRequest,
    StreamIn,
    StreamOut,
    build_client_ticket,
    decode_rmc_request,
    derive_kerberos_key_new,
    encode_rmc_error,
    encode_rmc_request,
    encode_rmc_success,
    kerberos_decrypt,
    nex_datetime,
)

RESULT_OK = 0x00010001
ERROR_NOT_IMPLEMENTED = 0x80010002
ERROR_NOT_FOUND = 0x80010003

PROTO_NAT_TRAVERSAL = 0x03
PROTO_AUTH = 0x0A
PROTO_SECURE = 0x0B
PROTO_NOTIFICATION = 0x0E
PROTO_MATCHMAKING = 0x15
PROTO_MATCHMAKE_EXT = 0x6D
PROTO_UTILITY = 0x6E
PROTO_RANKING = 0x70
PROTO_DATASTORE = 0x73

NOTIFY_PARTICIPATION_JOIN = 3001

NNCS1_IP = "127.0.0.1"
NNCS2_IP = "127.0.0.2"
DEFAULT_NNCS_PORTS: tuple[int, ...] = (10025, 10125, 33334)
NNCS_SINKHOLE_PORTS: frozenset[int] = frozenset({33334, 33335})
NNCS_ALT_SAME_IP_TYPES: frozenset[int] = frozenset({3, 102})
NNCS_ALT_OTHER_IP_TYPES: frozenset[int] = frozenset({2})
NNCS_VALID_TYPES: frozenset[int] = frozenset({1, 2, 3, 4, 5, 101, 102, 103})

log = logging.getLogger("local_nex")


def _ip_to_u32_be(ip: str) -> int:
    return struct.unpack("!I", socket.inet_aton(ip))[0]


def encode_nncs_packet(msg_type: int, port: int, client_ip: str, server_ip: str) -> bytes:
    """Encode a 16-byte big-endian NNCS NAT-check datagram."""
    return struct.pack(
        "!IIII",
        msg_type & 0xFFFFFFFF,
        port & 0xFFFFFFFF,
        _ip_to_u32_be(client_ip),
        _ip_to_u32_be(server_ip),
    )


class _NncsProtocol(asyncio.DatagramProtocol):
    """Loopback UDP NNCS (NAT Check Server) responder matching PretendoNetwork/nncs."""

    def __init__(
        self,
        server_ip: str,
        port: int,
        transports: dict[tuple[str, int], asyncio.DatagramTransport],
        alt_transports: dict[str, asyncio.DatagramTransport],
        *,
        is_alternate: bool = False,
    ) -> None:
        self.server_ip = server_ip
        self.port = port
        self.transports = transports
        self.alt_transports = alt_transports
        self.is_alternate = is_alternate
        self.transport: asyncio.DatagramTransport | None = None

    def connection_made(self, transport: asyncio.BaseTransport) -> None:
        assert isinstance(transport, asyncio.DatagramTransport)
        self.transport = transport
        sockname = transport.get_extra_info("sockname")
        if isinstance(sockname, tuple) and len(sockname) >= 2:
            self.server_ip = str(sockname[0])
            self.port = int(sockname[1])
        if self.is_alternate:
            self.alt_transports[self.server_ip] = transport
        else:
            self.transports[(self.server_ip, self.port)] = transport

    def datagram_received(self, data: bytes, addr: tuple[str, int]) -> None:
        if self.is_alternate or self.port in NNCS_SINKHOLE_PORTS:
            _emit(
                f"[local-nex] nncs ip={self.server_ip} port={self.port} rx peer={addr} "
                f"len={len(data)} hex={data.hex()} (ignored)"
            )
            return
        _emit(
            f"[local-nex] nncs ip={self.server_ip} port={self.port} rx peer={addr} "
            f"len={len(data)} hex={data.hex()}"
        )
        if len(data) < 4 or self.transport is None:
            return
        msg_type = struct.unpack_from("!I", data, 0)[0]
        if msg_type not in NNCS_VALID_TYPES:
            return
        client_ip, client_port = addr[0], int(addr[1])
        resp = encode_nncs_packet(msg_type, client_port, client_ip, self.server_ip)

        tx_transport = self.transport
        tx_ip = self.server_ip
        tx_port = self.port
        if msg_type in NNCS_ALT_OTHER_IP_TYPES:
            other_ip = NNCS2_IP if self.server_ip == NNCS1_IP else NNCS1_IP
            alt = self.alt_transports.get(other_ip)
            if alt is not None:
                tx_transport = alt
                tx_ip = other_ip
                sockname = alt.get_extra_info("sockname")
                tx_port = int(sockname[1]) if isinstance(sockname, tuple) and len(sockname) >= 2 else 0
            else:
                for (ip, p), tr in self.transports.items():
                    if ip == other_ip and p not in NNCS_SINKHOLE_PORTS:
                        tx_transport = tr
                        tx_ip = ip
                        tx_port = p
                        break
        elif msg_type in NNCS_ALT_SAME_IP_TYPES:
            alt = self.alt_transports.get(self.server_ip)
            if alt is not None:
                tx_transport = alt
                tx_ip = self.server_ip
                sockname = alt.get_extra_info("sockname")
                tx_port = int(sockname[1]) if isinstance(sockname, tuple) and len(sockname) >= 2 else 0
            else:
                for (ip, p), tr in self.transports.items():
                    if ip == self.server_ip and p != self.port and p not in NNCS_SINKHOLE_PORTS:
                        tx_transport = tr
                        tx_ip = ip
                        tx_port = p
                        break

        tx_transport.sendto(resp, addr)
        _emit(
            f"[local-nex] nncs tx_ip={tx_ip} tx_port={tx_port} "
            f"rx_ip={self.server_ip} rx_port={self.port} peer={addr} "
            f"type={msg_type} len={len(resp)} hex={resp.hex()}"
        )

_PKT_NAMES = {
    PKT_SYN: "SYN",
    PKT_CONNECT: "CONNECT",
    PKT_DATA: "DATA",
    PKT_DISCONNECT: "DISCONNECT",
    PKT_PING: "PING",
}


def _emit(msg: str) -> None:
    print(msg, flush=True)


def _fmt_pkt(pkt: PrudpLitePacket, raw: bytes) -> str:
    name = _PKT_NAMES.get(pkt.packet_type, f"UNK({pkt.packet_type})")
    opts = ",".join(f"{k}:{v.hex()}" for k, v in pkt.options.items())
    return (
        f"type={name}({pkt.packet_type}) flags=0x{pkt.flags:04x} "
        f"st=0x{pkt.stream_types:02x} src={pkt.src_port} dst={pkt.dst_port} "
        f"frag={pkt.fragment_id} seq={pkt.seq_id} opts=[{opts}] "
        f"plen={len(pkt.payload)} len={len(raw)} hex={raw.hex()}"
    )


def _parse_numeric_pid(username: str) -> int | None:
    """Return positive u64 PID when username is a Switch NetworkServiceAccountId string."""
    if username.isascii() and username.isdigit():
        val = int(username, 10)
        if 0 < val <= 0xFFFFFFFFFFFFFFFF:
            return val
    return None


def _encode_any_data_holder(name: str, body: bytes) -> bytes:
    """Encode a Switch NEX 4.x AnyDataHolder wrapping a serialized structure."""
    return StreamOut().string(name).u32(len(body) + 4).buffer(body).data()


def _parse_and_rewrite_matchmake_session(
    params: bytes,
    *,
    gid: int,
    pid: int,
    session_key: bytes,
) -> tuple[dict[str, Any], bytes]:
    """Parse Gathering + MatchmakeSession (Switch NEX 4.x, struct_header=1) and rewrite host/session fields."""
    s = StreamIn(params)
    # AutoMatchmakeWithSearchCriteria_Postpone (0x6D.40) wraps the request body in an outer struct header.
    if len(params) >= 5 and params[0] == 0 and struct.unpack_from("<I", params, 1)[0] == len(params) - 5:
        s.u8()
        s = StreamIn(s.buffer())

    g_ver = s.u8()
    gb = StreamIn(s.buffer())
    _id_gathering = gb.u32()
    _pid_owner = gb.u64()
    _pid_host = gb.u64()
    min_participants = gb.u16()
    max_participants = gb.u16()
    participation_policy = gb.u32()
    policy_argument = gb.u32()
    flags = gb.u32()
    g_state = gb.u32()
    description = gb.string()
    if gb.available() != 0:
        raise ValueError(f"unexpected trailing bytes in Gathering: {gb.available()}")

    m_ver = s.u8()
    mb = StreamIn(s.buffer())
    game_mode = mb.u32()
    attribs = [mb.u32() for _ in range(mb.u32())]
    open_participation = mb.bool()
    matchmake_system = mb.u32()
    application_buffer = mb.buffer()
    _participation_count = mb.u32()
    progress_score = mb.u8()
    _old_session_key = mb.buffer()
    option0 = mb.u32()
    param_ver = mb.u8()
    param_body = mb.buffer()
    started_time = mb.u64()
    user_password = mb.string()
    refer_gid = mb.u32()
    user_password_enabled = mb.bool()
    system_password_enabled = mb.bool()
    code_word = mb.string()
    if mb.available() != 0:
        raise ValueError(f"unexpected trailing bytes in MatchmakeSession: {mb.available()}")

    g_out = (
        StreamOut()
        .u32(gid)
        .pid(pid)
        .pid(pid)
        .u16(min_participants)
        .u16(max_participants)
        .u32(participation_policy)
        .u32(policy_argument)
        .u32(flags)
        .u32(g_state)
        .string(description)
        .data()
    )
    m_out = StreamOut().u32(game_mode).u32(len(attribs))
    for attr in attribs:
        m_out.u32(attr)
    m_out = (
        m_out.bool(open_participation)
        .u32(matchmake_system)
        .buffer(application_buffer)
        .u32(1)
        .u8(progress_score)
        .buffer(session_key)
        .u32(option0)
        .structure(param_ver, param_body)
        .u64(started_time)
        .string(user_password)
        .u32(refer_gid)
        .bool(user_password_enabled)
        .bool(system_password_enabled)
        .string(code_word)
        .data()
    )
    sess_bytes = StreamOut().structure(g_ver, g_out).structure(m_ver, m_out).data()
    meta = {
        "gid": gid,
        "host_pid": pid,
        "owner_pid": pid,
        "name": description,
        "attr": attribs[0] if attribs else 0,
        "game_mode": game_mode,
        "min_participants": min_participants,
        "max_participants": max_participants,
        "session_key": session_key,
        "members": [pid],
    }
    return meta, sess_bytes


class LocalNexServer:
    """Loopback-only local NEX Auth and Secure server using PRUDPLite v1 over WebSocket."""

    def __init__(
        self,
        auth_port: int = 60000,
        secure_port: int = 60001,
        access_key: bytes = b"4eb18d39",
        game_server_id: int = 0x2DF33D01,
        host: str = "127.0.0.1",
        nncs_ports: tuple[int, ...] | list[int] | None = None,
    ) -> None:
        if host != "127.0.0.1":
            raise ValueError(f"LocalNexServer must bind to 127.0.0.1 only, got {host!r}")
        self.host = host
        self.auth_port = auth_port
        self.secure_port = secure_port
        self.access_key = access_key
        self.game_server_id = game_server_id
        self.nncs_ports: tuple[int, ...] = tuple(nncs_ports) if nncs_ports is not None else ()

        self.auth_server: asyncio.AbstractServer | None = None
        self.secure_server: asyncio.AbstractServer | None = None
        self.nncs_transports: dict[tuple[str, int], asyncio.DatagramTransport] = {}
        self.nncs_alt_transports: dict[str, asyncio.DatagramTransport] = {}
        self.actual_auth_port = auth_port
        self.actual_secure_port = secure_port
        self.actual_nncs_ports: list[int] = []
        self.actual_nncs_endpoints: list[tuple[str, int]] = []
        self.actual_nncs_alt_ports: dict[str, int] = {}

        self._next_session_id = 1
        self._next_pid = 10001
        self._next_conn_id = 1
        self._next_unique_id = 1
        self._next_gid = 1
        self.sessions: dict[int, dict[str, Any]] = {}
        self.errors: list[Exception] = []

    def _alloc_session_id(self) -> int:
        sid = self._next_session_id
        self._next_session_id = (self._next_session_id % 255) + 1
        return sid

    def _alloc_pid(self) -> int:
        pid = self._next_pid
        self._next_pid += 1
        return pid

    def _alloc_conn_id(self) -> int:
        cid = self._next_conn_id
        self._next_conn_id += 1
        return cid

    def _alloc_unique_id(self) -> int:
        uid = self._next_unique_id
        self._next_unique_id += 1
        return uid

    def _alloc_gid(self) -> int:
        gid = self._next_gid
        self._next_gid += 1
        return gid

    async def start(self) -> None:
        self.auth_server = await asyncio.start_server(
            lambda r, w: self._handle_client(r, w, "auth"),
            self.host,
            self.auth_port,
        )
        self.secure_server = await asyncio.start_server(
            lambda r, w: self._handle_client(r, w, "secure"),
            self.host,
            self.secure_port,
        )
        self.actual_auth_port = self.auth_server.sockets[0].getsockname()[1]
        self.actual_secure_port = self.secure_server.sockets[0].getsockname()[1]
        loop = asyncio.get_running_loop()
        self.actual_nncs_ports = []
        self.actual_nncs_endpoints = []
        self.actual_nncs_alt_ports = {}
        if self.nncs_ports:
            for nncs_ip in (NNCS1_IP, NNCS2_IP):
                try:
                    alt_tr, alt_proto = await loop.create_datagram_endpoint(
                        lambda ip=nncs_ip: _NncsProtocol(
                            ip,
                            0,
                            self.nncs_transports,
                            self.nncs_alt_transports,
                            is_alternate=True,
                        ),
                        local_addr=(nncs_ip, 0),
                    )
                    self.nncs_alt_transports[nncs_ip] = alt_tr  # type: ignore[assignment]
                    self.actual_nncs_alt_ports[nncs_ip] = alt_proto.port
                except OSError as exc:
                    _emit(f"[local-nex] nncs alt bind skipped ip={nncs_ip}: {exc}")
                for port in self.nncs_ports:
                    try:
                        transport, proto = await loop.create_datagram_endpoint(
                            lambda ip=nncs_ip, p=port: _NncsProtocol(
                                ip,
                                p,
                                self.nncs_transports,
                                self.nncs_alt_transports,
                            ),
                            local_addr=(nncs_ip, port),
                        )
                        self.actual_nncs_endpoints.append((nncs_ip, proto.port))
                        if proto.port not in self.actual_nncs_ports:
                            self.actual_nncs_ports.append(proto.port)
                        self.nncs_transports[(nncs_ip, proto.port)] = transport  # type: ignore[assignment]
                    except OSError as exc:
                        _emit(f"[local-nex] nncs bind skipped ip={nncs_ip} port={port}: {exc}")
        log.info(
            "[local-nex] listening auth=%s:%d secure=%s:%d nncs=%s nncs_alt=%s game_server_id=0x%08x",
            self.host,
            self.actual_auth_port,
            self.host,
            self.actual_secure_port,
            self.actual_nncs_endpoints,
            self.actual_nncs_alt_ports,
            self.game_server_id,
        )

    async def stop(self) -> None:
        for transport in list(self.nncs_transports.values()):
            transport.close()
        for transport in list(self.nncs_alt_transports.values()):
            transport.close()
        self.nncs_transports.clear()
        self.nncs_alt_transports.clear()
        self.actual_nncs_ports.clear()
        self.actual_nncs_endpoints.clear()
        self.actual_nncs_alt_ports.clear()
        for srv in (self.auth_server, self.secure_server):
            if srv is not None:
                srv.close()
                await srv.wait_closed()
        self.auth_server = None
        self.secure_server = None

    async def serve_forever(self) -> None:
        await self.start()
        try:
            assert self.auth_server is not None and self.secure_server is not None
            await asyncio.gather(
                self.auth_server.serve_forever(),
                self.secure_server.serve_forever(),
            )
        finally:
            await self.stop()

    async def _handle_client(
        self,
        reader: asyncio.StreamReader,
        writer: asyncio.StreamWriter,
        role: str,
    ) -> None:
        peer = writer.get_extra_info("peername")
        peer_port = peer[1] if isinstance(peer, tuple) and len(peer) >= 2 else 0
        state: dict[str, Any] = {
            "role": role,
            "session_id": self._alloc_session_id(),
            "server_seq_id": 1,
            "server_call_id": 1,
            "pid": 10001,
            "username": "player",
            "peer_port": peer_port,
        }
        try:
            headers = await ws_server_handshake(reader, writer)
            _emit(
                f"[local-nex] {role} ws_upgrade peer={peer} "
                f"proto={headers.get('sec-websocket-protocol', '')!r} "
                f"sid={state['session_id']}"
            )
            while True:
                try:
                    opcode, payload = await ws_read_frame(reader)
                except asyncio.IncompleteReadError:
                    _emit(f"[local-nex] {role} ws_eof peer={peer} sid={state['session_id']}")
                    break
                if opcode == WS_OP_PING:
                    await ws_write_frame(writer, WS_OP_PONG, payload)
                elif opcode == WS_OP_CLOSE:
                    _emit(f"[local-nex] {role} ws_close peer={peer} sid={state['session_id']}")
                    await ws_write_frame(writer, WS_OP_CLOSE, payload)
                    break
                elif opcode == WS_OP_BINARY:
                    pkt = PrudpLitePacket.decode(payload)
                    _emit(
                        f"[local-nex] {role} rx sid={state['session_id']} "
                        f"{_fmt_pkt(pkt, payload)}"
                    )
                    should_close = await self._handle_packet(writer, pkt, state)
                    if should_close:
                        break
        except Exception as exc:
            self.errors.append(exc)
            _emit(f"[local-nex] {role} client error: {exc!r}")
            log.exception("[local-nex] %s client error: %s", role, exc)
        finally:
            writer.close()
            try:
                await writer.wait_closed()
            except Exception:
                pass

    async def _send_packet(
        self,
        writer: asyncio.StreamWriter,
        pkt: PrudpLitePacket,
        state: dict[str, Any],
    ) -> None:
        raw = pkt.encode()
        _emit(
            f"[local-nex] {state['role']} tx sid={state['session_id']} "
            f"{_fmt_pkt(pkt, raw)}"
        )
        await ws_write_frame(writer, WS_OP_BINARY, raw)

    async def _handle_packet(
        self,
        writer: asyncio.StreamWriter,
        pkt: PrudpLitePacket,
        state: dict[str, Any],
    ) -> bool:
        reply_st = swap_stream_types(pkt.stream_types)

        if pkt.packet_type == PKT_SYN:
            sig = calc_connection_signature(self.access_key, pkt.payload)
            supported_functions = (
                struct.pack("<I", 0)
                if state["role"] == "secure"
                else pkt.options.get(OPT_SUPPORTED_FUNCTIONS, struct.pack("<I", 0))
            )
            reply = PrudpLitePacket(
                packet_type=PKT_SYN,
                flags=FLAG_ACK,
                stream_types=reply_st,
                src_port=pkt.dst_port,
                dst_port=pkt.src_port,
                fragment_id=0,
                seq_id=pkt.seq_id,
                options={
                    OPT_SUPPORTED_FUNCTIONS: supported_functions,
                    OPT_CONNECTION_SIGNATURE: sig,
                },
            )
            await self._send_packet(writer, reply, state)
            return False

        if pkt.packet_type in (PKT_CONNECT, PKT_PING, PKT_DISCONNECT):
            reply_payload = b""
            if pkt.packet_type == PKT_CONNECT and state["role"] == "secure" and pkt.payload:
                reply_payload = self._handle_secure_connect(pkt.payload, state)
            reply = PrudpLitePacket(
                packet_type=pkt.packet_type,
                flags=FLAG_ACK,
                stream_types=reply_st,
                src_port=pkt.dst_port,
                dst_port=pkt.src_port,
                fragment_id=0,
                seq_id=pkt.seq_id,
                payload=reply_payload,
            )
            await self._send_packet(writer, reply, state)
            return pkt.packet_type == PKT_DISCONNECT

        if pkt.packet_type == PKT_DATA:
            if pkt.flags & (FLAG_ACK | FLAG_MULTI_ACK):
                return False

            ack = PrudpLitePacket(
                packet_type=PKT_DATA,
                flags=FLAG_ACK,
                stream_types=reply_st,
                src_port=pkt.dst_port,
                dst_port=pkt.src_port,
                fragment_id=0,
                seq_id=pkt.seq_id,
            )
            await self._send_packet(writer, ack, state)

            if pkt.payload:
                if len(pkt.payload) >= 5 and (pkt.payload[4] & 0x80) == 0:
                    _emit(
                        f"[local-nex] {state['role']} rmc_resp sid={state['session_id']} "
                        f"proto=0x{pkt.payload[4] & 0x7F:02x} plen={len(pkt.payload)} "
                        f"hex={pkt.payload.hex()}"
                    )
                    return False

                req = decode_rmc_request(pkt.payload)
                _emit(
                    f"[local-nex] {state['role']} rmc proto=0x{req.proto_id:02x} "
                    f"method={req.method_id} call_id={req.call_id} plen={len(req.params)}"
                )
                resp_payload = self._dispatch_rmc(req, state)
                seq_id = state["server_seq_id"]
                state["server_seq_id"] = (seq_id + 1) & 0xFFFF
                data_reply = PrudpLitePacket(
                    packet_type=PKT_DATA,
                    flags=FLAG_RELIABLE | FLAG_NEED_ACK,
                    stream_types=reply_st,
                    src_port=pkt.dst_port,
                    dst_port=pkt.src_port,
                    fragment_id=0,
                    seq_id=seq_id,
                    payload=resp_payload,
                )
                await self._send_packet(writer, data_reply, state)

                pending_notify = state.pop("pending_notification", None)
                if pending_notify is not None:
                    await self._send_notification_event(
                        writer,
                        pkt,
                        reply_st,
                        state,
                        **pending_notify,
                    )
            return False

        return False

    @staticmethod
    def _encode_notification_event(
        *,
        source_pid: int,
        event_type: int,
        param1: int,
        param2: int,
        str_param: str = "",
        param3: int = 1,
    ) -> bytes:
        """Encode a Switch NEX 4.x NotificationEvent structure (ver=0, struct_header=1, pid_size=8)."""
        body = (
            StreamOut()
            .pid(source_pid)
            .u32(event_type)
            .u64(param1)
            .u64(param2)
            .string(str_param)
            .u64(param3)
            .data()
        )
        return StreamOut().structure(0, body).data()

    async def _send_notification_event(
        self,
        writer: asyncio.StreamWriter,
        req_pkt: PrudpLitePacket,
        reply_st: int,
        state: dict[str, Any],
        *,
        event_type: int,
        gid: int,
        pid: int,
        participant_count: int = 1,
    ) -> None:
        call_id = state["server_call_id"]
        state["server_call_id"] = (call_id + 1) & 0xFFFFFFFF
        params = self._encode_notification_event(
            source_pid=pid,
            event_type=event_type,
            param1=gid,
            param2=pid,
            str_param="",
            param3=participant_count,
        )
        rmc_req = encode_rmc_request(PROTO_NOTIFICATION, call_id, 1, params)
        seq_id = state["server_seq_id"]
        state["server_seq_id"] = (seq_id + 1) & 0xFFFF
        notify_pkt = PrudpLitePacket(
            packet_type=PKT_DATA,
            flags=FLAG_RELIABLE | FLAG_NEED_ACK,
            stream_types=reply_st,
            src_port=req_pkt.dst_port,
            dst_port=req_pkt.src_port,
            fragment_id=0,
            seq_id=seq_id,
            payload=rmc_req,
        )
        _emit(
            f"[local-nex] {state['role']} notify proto=0x{PROTO_NOTIFICATION:02x} "
            f"method=1 call_id={call_id} type={event_type} gid={gid} pid={pid} "
            f"count={participant_count}"
        )
        await self._send_packet(writer, notify_pkt, state)

    def _source_key(self, username: str) -> bytes:
        # 32-byte Switch Kerberos source key returned as hex string in LoginEx (pSourceKey).
        return hashlib.sha256(f"local-nex-src:{username}".encode("utf-8")).digest()

    def _build_ticket(self, username: str, source_pid: int) -> tuple[bytes, bytes]:
        source_key = self._source_key(username)
        server_key = derive_kerberos_key_new(b"securepasswordplz1", 2)
        ticket, _session_key = build_client_ticket(
            source_key=source_key,
            server_key=server_key,
            source_pid=source_pid,
            target_pid=2,
        )
        return ticket, source_key

    def _handle_secure_connect(self, payload: bytes, state: dict[str, Any]) -> bytes:
        """Parse Secure CONNECT Kerberos challenge payload and return CONNECT|ACK response."""
        s = StreamIn(payload)
        ticket_internal = s.buffer()
        req_data_enc = s.buffer()
        if s.available() != 0:
            raise ValueError(f"unexpected trailing bytes in secure CONNECT: {s.available()}")

        ti = StreamIn(ticket_internal)
        ticket_key = ti.buffer()
        server_encrypted = ti.buffer()
        if ti.available() != 0:
            raise ValueError(f"unexpected trailing bytes in server ticket: {ti.available()}")

        server_key = derive_kerberos_key_new(b"securepasswordplz1", 2)
        final_server_key = hashlib.md5(server_key + ticket_key).digest()
        sp = StreamIn(kerberos_decrypt(final_server_key, server_encrypted))
        _timestamp = sp.u64()
        source_pid = sp.u64()
        session_key = sp.raw(32)
        if sp.available() != 0:
            raise ValueError(
                f"unexpected trailing bytes in ServerTicket plaintext: {sp.available()}"
            )

        rd = StreamIn(kerberos_decrypt(session_key, req_data_enc))
        pid = rd.u64()
        cid = rd.u32()
        check_value = rd.u32()
        if rd.available() != 0:
            raise ValueError(f"unexpected trailing bytes in CONNECT request_data: {rd.available()}")

        state["pid"] = pid
        state["session_key"] = session_key
        state["cid"] = cid
        response_value = (check_value + 1) & 0xFFFFFFFF
        _emit(
            f"[local-nex] secure connect_challenge sid={state['session_id']} "
            f"src_pid={source_pid} pid={pid} cid={cid} "
            f"check=0x{check_value:08x} reply=0x{response_value:08x}"
        )
        return StreamOut().buffer(struct.pack("<I", response_value)).data()

    def _dispatch_rmc(self, req: RmcRequest, state: dict[str, Any]) -> bytes:
        proto = req.proto_id
        method = req.method_id

        if proto == PROTO_NAT_TRAVERSAL:
            return self._handle_nat_traversal(req, state)
        if proto == PROTO_AUTH:
            return self._handle_auth(req, state)
        if proto == PROTO_SECURE:
            return self._handle_secure(req, state)
        if proto == PROTO_UTILITY:
            return self._handle_utility(req, state)
        if proto == PROTO_MATCHMAKING:
            return self._handle_matchmaking(req, state)
        if proto == PROTO_MATCHMAKE_EXT:
            return self._handle_matchmake(req, state)
        if proto == PROTO_RANKING:
            return self._handle_ranking(req)
        if proto == PROTO_DATASTORE:
            _emit(
                f"[local-nex] {state['role']} datastore method={method} "
                f"call_id={req.call_id} plen={len(req.params)} -> empty success"
            )
            return encode_rmc_success(proto, req.call_id, method, b"")

        return self._unhandled_rmc(req)

    def _unhandled_rmc(self, req: RmcRequest) -> bytes:
        _emit(
            f"[local-nex] UNHANDLED rmc proto=0x{req.proto_id:02x} "
            f"method={req.method_id} call_id={req.call_id} "
            f"plen={len(req.params)} hex={req.params.hex()}"
        )
        return encode_rmc_error(req.proto_id, req.call_id, ERROR_NOT_IMPLEMENTED)

    def _handle_auth(self, req: RmcRequest, state: dict[str, Any]) -> bytes:
        if req.method_id in (1, 2):  # ValidateAndRequestTicket / WithCustomData (Login / LoginEx)
            if req.params:
                try:
                    state["username"] = StreamIn(req.params).string()
                except ValueError:
                    pass
            parsed_pid = _parse_numeric_pid(state["username"])
            pid = parsed_pid if parsed_pid is not None else self._alloc_pid()
            state["pid"] = pid
            ticket, source_key = self._build_ticket(state["username"], pid)
            rv_url = (
                f"prudps:/address=127.0.0.1;port={self.actual_secure_port}"
                f";CID=1;PID=2;sid=1;stream=10;type=2"
            )
            # RVConnectionData (NEX 4.x Switch: struct_header=1, nex.version>=30500 => version=1):
            #   main_station (StationURL string)
            #   special_protocols (List<u8>)
            #   special_station (StationURL string)
            #   server_time (DateTime u64)
            rv_body = (
                StreamOut()
                .string(rv_url)
                .u32(0)
                .string("prudp:/")
                .datetime(nex_datetime())
                .data()
            )
            out = (
                StreamOut()
                .u32(RESULT_OK)
                .pid(pid)
                .buffer(ticket)
                .structure(1, rv_body)
                .string("sp2-local-nex")
            )
            if req.method_id == 2:
                # ValidateAndRequestTicketWithCustomData (LoginEx) also returns pSourceKey (hex string)
                out.string(source_key.hex())
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id == 3:  # RequestTicket
            ticket, source_key = self._build_ticket(state["username"], state["pid"])
            out = StreamOut().u32(RESULT_OK).buffer(ticket).string(source_key.hex())
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id == 4:  # GetPID
            pid = state["pid"]
            if req.params:
                try:
                    username = StreamIn(req.params).string()
                    parsed_pid = _parse_numeric_pid(username)
                    if parsed_pid is not None:
                        pid = parsed_pid
                except ValueError:
                    pass
            out = StreamOut().pid(pid)
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id == 5:  # GetName
            out = StreamOut().string(state["username"])
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        return self._unhandled_rmc(req)

    def _handle_secure(self, req: RmcRequest, state: dict[str, Any]) -> bytes:
        if req.method_id in (1, 4):  # Register / RegisterEx
            conn_id = self._alloc_conn_id()
            public_url = f"prudps:/address=127.0.0.1;port={state['peer_port']};type=3"
            out = (
                StreamOut()
                .u32(RESULT_OK)
                .u32(conn_id)
                .string(public_url)
            )
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id in (2, 3):  # RequestConnectionData / RequestUrls
            out = StreamOut().bool(True).u32(0)
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id in (5, 6, 7, 8):  # TestConnectivity / UpdateURLs / ReplaceURL / SendReport
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, b"")

        return self._unhandled_rmc(req)

    def _unique_id_info(self, unique_id: int) -> bytes:
        # Switch NEX 4.x UniqueIdInfo structure (struct_header=1):
        #   version = 0, body = u64(unique_id) + u64(password)
        password = 0x123456789ABCDEF0
        body = StreamOut().u64(unique_id).u64(password).data()
        return StreamOut().structure(0, body).data()

    def _handle_utility(self, req: RmcRequest, state: dict[str, Any]) -> bytes:
        if req.method_id == 1:  # AcquireNexUniqueId
            out = StreamOut().u64(self._alloc_unique_id())
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id == 2:  # AcquireNexUniqueIdWithPassword
            uid = self._alloc_unique_id()
            return encode_rmc_success(
                req.proto_id, req.call_id, req.method_id, self._unique_id_info(uid)
            )

        if req.method_id in (3, 4):  # AssociateNexUniqueId(s)WithMyPrincipalId
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, b"")

        if req.method_id == 5:  # GetAssociatedNexUniqueIdWithMyPrincipalId
            uid = self._alloc_unique_id()
            return encode_rmc_success(
                req.proto_id, req.call_id, req.method_id, self._unique_id_info(uid)
            )

        if req.method_id == 6:  # GetAssociatedNexUniqueIdsWithMyPrincipalId (empty list)
            out = StreamOut().u32(0)
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id == 7:  # GetIntegerSettings (empty map)
            out = StreamOut().u32(0)
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id == 9:  # AcquireTagId (Splatoon 2 extension)
            out = StreamOut().u64(state["pid"] if state["pid"] else 1)
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id == 10:  # UpdateCurrentUser (Splatoon 2 extension -> empty success)
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, b"")

        return self._unhandled_rmc(req)

    def _handle_nat_traversal(self, req: RmcRequest, state: dict[str, Any]) -> bytes:
        if req.method_id in (1, 2, 3, 4, 7):
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, b"")

        if req.method_id == 5:  # ReportNATProperties(u32 natm, u32 natf, u32 rtt)
            s = StreamIn(req.params)
            natm = s.u32() if s.available() >= 4 else 0
            natf = s.u32() if s.available() >= 4 else 0
            rtt = s.u32() if s.available() >= 4 else 0
            _emit(
                f"[local-nex] {state['role']} nat_traversal ReportNATProperties "
                f"natm={natm} natf={natf} rtt={rtt}"
            )
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, b"")

        if req.method_id == 6:  # GetRelaySignatureKey() -> string
            out = StreamOut().string("0123456789abcdef")
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        return self._unhandled_rmc(req)

    def _handle_ranking(self, req: RmcRequest) -> bytes:
        if req.method_id in (18, 19, 25):  # GetFestivalResult / GetFestivalRanking / GetEventMatchResult
            out = StreamOut().u32(0)
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        return self._unhandled_rmc(req)

    def _handle_matchmaking(self, req: RmcRequest, state: dict[str, Any]) -> bytes:
        if req.method_id == 2:  # UnregisterGathering(u32 idGathering) -> bool
            gid = StreamIn(req.params).u32() if len(req.params) >= 4 else 0
            self.sessions.pop(gid, None)
            _emit(
                f"[local-nex] {state['role']} matchmaking UnregisterGathering "
                f"gid={gid} -> True"
            )
            return encode_rmc_success(
                req.proto_id, req.call_id, req.method_id, StreamOut().bool(True).data()
            )

        if req.method_id == 41:  # GetSessionURLs(u32 idGathering) -> list<StationURL>
            return encode_rmc_success(
                req.proto_id, req.call_id, req.method_id, StreamOut().u32(0).data()
            )

        return self._unhandled_rmc(req)

    def _handle_matchmake(self, req: RmcRequest, state: dict[str, Any]) -> bytes:
        if req.method_id == 1:  # CreateMatchmakeSession
            name = ""
            attr = 0
            if req.params:
                s = StreamIn(req.params)
                try:
                    name = s.string()
                    if s.available() >= 4:
                        attr = s.u32()
                except ValueError:
                    pass
            gid = self._alloc_gid()
            self.sessions[gid] = {
                "gid": gid,
                "host_pid": state["pid"],
                "name": name,
                "attr": attr,
                "members": [state["pid"]],
            }
            out = StreamOut().u32(gid)
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id == 2:  # JoinMatchmakeSession
            s = StreamIn(req.params)
            gid = s.u32()
            session = self.sessions.get(gid)
            if session is None:
                return encode_rmc_error(req.proto_id, req.call_id, ERROR_NOT_FOUND)
            if state["pid"] not in session["members"]:
                session["members"].append(state["pid"])
            out = StreamOut().u32(RESULT_OK).u32(gid)
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id == 4:  # BrowseMatchmakeSession
            out = StreamOut().u32(len(self.sessions))
            for sess in self.sessions.values():
                out.u32(sess["gid"])
                out.pid(sess["host_pid"])
                out.string(sess["name"])
                out.u32(sess["attr"])
                out.u32(len(sess["members"]))
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id == 5:  # EndParticipation
            if req.params and len(req.params) >= 4:
                gid = StreamIn(req.params).u32()
                session = self.sessions.get(gid)
                if session is not None and state["pid"] in session["members"]:
                    session["members"].remove(state["pid"])
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, b"")

        if req.method_id in (8, 9, 10, 11):  # ModifyCurrentGameAttribute / Update / Open / Close
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, b"")

        if req.method_id in (18, 20, 60):  # GetSimplePlayingSession / GetSessionURLs / Custom
            out = StreamOut().u32(0)
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())

        if req.method_id in (38, 39, 40, 41):  # Create/Join/AutoMatchmakeWithParam(_Postpone)
            gid = self._alloc_gid()
            session_key = secrets.token_bytes(16)
            meta, sess_bytes = _parse_and_rewrite_matchmake_session(
                req.params,
                gid=gid,
                pid=state["pid"],
                session_key=session_key,
            )
            self.sessions[gid] = meta
            state["pending_notification"] = {
                "event_type": NOTIFY_PARTICIPATION_JOIN,
                "gid": gid,
                "pid": state["pid"],
                "participant_count": len(meta["members"]),
            }
            _emit(
                f"[local-nex] {state['role']} matchmake method={req.method_id} "
                f"gid={gid} pid={state['pid']} min={meta['min_participants']} "
                f"max={meta['max_participants']} mode={meta['game_mode']}"
            )
            return encode_rmc_success(req.proto_id, req.call_id, req.method_id, sess_bytes)

        return self._unhandled_rmc(req)


def main() -> None:
    parser = argparse.ArgumentParser(description="Local loopback NEX server")
    parser.add_argument("--auth-port", type=int, default=60000)
    parser.add_argument("--secure-port", type=int, default=60001)
    parser.add_argument("--access-key", type=str, default="4eb18d39")
    parser.add_argument(
        "--game-server-id",
        type=lambda x: int(x, 0),
        default=0x2DF33D01,
    )
    parser.add_argument(
        "--nncs",
        action=argparse.BooleanOptionalAction,
        default=True,
        help="Enable loopback UDP NNCS NAT-check responder (default: enabled)",
    )
    parser.add_argument(
        "--nncs-ports",
        type=str,
        default=",".join(str(p) for p in DEFAULT_NNCS_PORTS),
        help="Comma-separated UDP ports for NNCS responder",
    )
    args = parser.parse_args()

    nncs_ports: tuple[int, ...] = ()
    if args.nncs:
        nncs_ports = tuple(
            int(part.strip()) for part in args.nncs_ports.split(",") if part.strip()
        )

    logging.basicConfig(level=logging.INFO, format="%(message)s")
    server = LocalNexServer(
        auth_port=args.auth_port,
        secure_port=args.secure_port,
        access_key=args.access_key.encode("ascii"),
        game_server_id=args.game_server_id,
        nncs_ports=nncs_ports,
    )
    try:
        asyncio.run(server.serve_forever())
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
