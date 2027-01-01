"""Loopback integration test for v552/tools/local_nex_server."""

from __future__ import annotations

import asyncio
import base64
import os
from pathlib import Path
import socket
import struct
import sys

TOOLS_DIR = Path(__file__).resolve().parents[2]
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from local_nex_server import (
    FLAG_ACK,
    FLAG_NEED_ACK,
    FLAG_RELIABLE,
    LocalNexServer,
    OPT_CONNECTION_SIGNATURE,
    OPT_SUPPORTED_FUNCTIONS,
    PKT_CONNECT,
    PKT_DATA,
    PKT_DISCONNECT,
    PKT_PING,
    PKT_SYN,
    PrudpLitePacket,
    StreamIn,
    StreamOut,
    calc_connection_signature,
    ws_accept_key,
    ws_read_frame,
    ws_write_frame,
)
from local_nex_server.prudp_lite import WS_OP_BINARY
from local_nex_server.rmc import (
    decode_rmc_request,
    encode_rmc_request,
    encode_rmc_success,
    kerberos_decrypt,
    kerberos_encrypt,
)
from local_nex_server.server import (
    DEFAULT_NNCS_PORTS,
    NNCS1_IP,
    NNCS2_IP,
    NOTIFY_PARTICIPATION_JOIN,
    PROTO_AUTH,
    PROTO_DATASTORE,
    PROTO_MATCHMAKE_EXT,
    PROTO_MATCHMAKING,
    PROTO_NAT_TRAVERSAL,
    PROTO_NOTIFICATION,
    PROTO_RANKING,
    PROTO_SECURE,
    PROTO_UTILITY,
    RESULT_OK,
)


def decode_rmc_response(data: bytes) -> tuple[int, bool, int, int, bytes]:
    outer = StreamIn(data)
    size = outer.u32()
    body = StreamIn(outer.raw(size))
    proto_id = body.u8()
    if proto_id == 0x7F:
        proto_id = body.u16()
    success = body.u8() == 1
    if success:
        call_id = body.u32()
        method_id = body.u32()
        return proto_id, True, call_id, method_id, body.remaining()
    error_code = body.u32()
    call_id = body.u32()
    return proto_id, False, call_id, error_code, b""


class TestNexClient:
    """Minimal masked RFC 6455 + PRUDPLite v1 client for loopback testing."""

    def __init__(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        self.reader = reader
        self.writer = writer
        self.seq_id = 1
        self.call_id = 1

    @classmethod
    async def connect(cls, port: int) -> TestNexClient:
        reader, writer = await asyncio.open_connection("127.0.0.1", port)
        sec_key = base64.b64encode(os.urandom(16)).decode("ascii")
        req = (
            f"GET / HTTP/1.1\r\n"
            f"Host: 127.0.0.1:{port}\r\n"
            f"Upgrade: websocket\r\n"
            f"Connection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {sec_key}\r\n"
            f"Sec-WebSocket-Version: 13\r\n"
            f"Sec-WebSocket-Protocol: NEX\r\n"
            f"\r\n"
        ).encode("iso-8859-1")
        writer.write(req)
        await writer.drain()

        raw = await reader.readuntil(b"\r\n\r\n")
        lines = raw.decode("iso-8859-1").split("\r\n")
        assert lines[0].startswith("HTTP/1.1 101"), f"bad handshake status: {lines[0]!r}"
        headers: dict[str, str] = {}
        for line in lines[1:]:
            if ":" in line:
                k, v = line.split(":", 1)
                headers[k.strip().lower()] = v.strip()
        assert headers.get("sec-websocket-accept") == ws_accept_key(sec_key)
        assert headers.get("sec-websocket-protocol") == "NEX"
        return cls(reader, writer)

    async def send_pkt(self, pkt: PrudpLitePacket) -> None:
        await ws_write_frame(self.writer, WS_OP_BINARY, pkt.encode(), mask=True)

    async def recv_pkt(self) -> PrudpLitePacket:
        opcode, payload = await ws_read_frame(self.reader)
        assert opcode == WS_OP_BINARY, f"expected binary frame, got opcode={opcode}"
        return PrudpLitePacket.decode(payload)

    async def syn(self, access_key: bytes) -> None:
        syn_payload = b"hello-nex"
        await self.send_pkt(
            PrudpLitePacket(
                packet_type=PKT_SYN,
                flags=FLAG_NEED_ACK,
                stream_types=0xAF,
                src_port=15,
                dst_port=1,
                fragment_id=0,
                seq_id=0,
                options={OPT_SUPPORTED_FUNCTIONS: struct.pack("<I", 0)},
                payload=syn_payload,
            )
        )
        ack = await self.recv_pkt()
        assert ack.packet_type == PKT_SYN
        assert ack.flags & FLAG_ACK
        assert ack.stream_types == 0xFA
        assert ack.src_port == 1
        assert ack.dst_port == 15
        assert ack.fragment_id == 0
        expected_sig = calc_connection_signature(access_key, syn_payload)
        assert ack.options.get(OPT_CONNECTION_SIGNATURE) == expected_sig

    async def connect_prudp(self, payload: bytes = b"") -> bytes:
        await self.send_pkt(
            PrudpLitePacket(
                packet_type=PKT_CONNECT,
                flags=FLAG_NEED_ACK,
                stream_types=0xAF,
                src_port=15,
                dst_port=1,
                fragment_id=0,
                seq_id=0,
                payload=payload,
            )
        )
        ack = await self.recv_pkt()
        assert ack.packet_type == PKT_CONNECT
        assert ack.flags & FLAG_ACK
        assert ack.stream_types == 0xFA
        assert ack.src_port == 1
        assert ack.dst_port == 15
        return ack.payload

    async def ping(self) -> None:
        seq = self.seq_id
        self.seq_id += 1
        await self.send_pkt(
            PrudpLitePacket(
                packet_type=PKT_PING,
                flags=FLAG_NEED_ACK,
                stream_types=0xAF,
                src_port=15,
                dst_port=1,
                fragment_id=0,
                seq_id=seq,
            )
        )
        ack = await self.recv_pkt()
        assert ack.packet_type == PKT_PING
        assert ack.flags & FLAG_ACK
        assert ack.seq_id == seq

    async def rmc_call(self, proto_id: int, method_id: int, params: bytes = b"") -> bytes:
        seq = self.seq_id
        self.seq_id += 1
        call_id = self.call_id
        self.call_id += 1
        payload = encode_rmc_request(proto_id, call_id, method_id, params)
        await self.send_pkt(
            PrudpLitePacket(
                packet_type=PKT_DATA,
                flags=FLAG_RELIABLE | FLAG_NEED_ACK,
                stream_types=0xAF,
                src_port=15,
                dst_port=1,
                fragment_id=0,
                seq_id=seq,
                payload=payload,
            )
        )
        ack = await self.recv_pkt()
        assert ack.packet_type == PKT_DATA and (ack.flags & FLAG_ACK) and ack.seq_id == seq

        resp_pkt = await self.recv_pkt()
        assert resp_pkt.packet_type == PKT_DATA
        assert resp_pkt.flags & FLAG_RELIABLE
        assert resp_pkt.flags & FLAG_NEED_ACK

        # ACK server DATA packet
        await self.send_pkt(
            PrudpLitePacket(
                packet_type=PKT_DATA,
                flags=FLAG_ACK,
                stream_types=0xAF,
                src_port=15,
                dst_port=1,
                fragment_id=0,
                seq_id=resp_pkt.seq_id,
            )
        )

        r_proto, ok, r_call_id, r_method_or_err, body = decode_rmc_response(resp_pkt.payload)
        assert r_proto == proto_id, f"proto mismatch: {r_proto} != {proto_id}"
        assert ok, f"RMC error: 0x{r_method_or_err:08x}"
        assert r_call_id == call_id
        assert r_method_or_err == (method_id | 0x8000)
        return body

    async def disconnect(self) -> None:
        seq = self.seq_id
        self.seq_id += 1
        await self.send_pkt(
            PrudpLitePacket(
                packet_type=PKT_DISCONNECT,
                flags=FLAG_NEED_ACK,
                stream_types=0xAF,
                src_port=15,
                dst_port=1,
                fragment_id=0,
                seq_id=seq,
            )
        )
        ack = await self.recv_pkt()
        assert ack.packet_type == PKT_DISCONNECT
        assert ack.flags & FLAG_ACK

    async def close(self) -> None:
        self.writer.close()
        await self.writer.wait_closed()


async def run_test() -> None:
    access_key = b"4eb18d39"
    assert DEFAULT_NNCS_PORTS == (10025, 10125, 33334)
    server = LocalNexServer(
        auth_port=0,
        secure_port=0,
        access_key=access_key,
        nncs_ports=(0, 0, 33334),
    )
    await server.start()
    try:
        # 0. Dual-IP UDP NNCS NAT-check responder round-trip (127.0.0.1 + 127.0.0.2)
        nncs1_ports = [p for ip, p in server.actual_nncs_endpoints if ip == NNCS1_IP and p != 33334]
        nncs2_ports = [p for ip, p in server.actual_nncs_endpoints if ip == NNCS2_IP and p != 33334]
        assert len(nncs1_ports) >= 2 and len(nncs2_ports) >= 2
        nncs1_p1 = nncs1_ports[0]
        nncs2_p1 = nncs2_ports[0]
        alt1_port = server.actual_nncs_alt_ports[NNCS1_IP]
        alt2_port = server.actual_nncs_alt_ports[NNCS2_IP]
        assert alt1_port != 0 and alt1_port != 33334 and alt1_port not in nncs1_ports
        assert alt2_port != 0 and alt2_port != 33334 and alt2_port not in nncs2_ports
        has_sinkhole_33334 = (NNCS1_IP, 33334) in server.actual_nncs_endpoints

        def _probe_nncs() -> None:
            udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            udp_sock.settimeout(2.0)
            try:
                udp_sock.bind(("127.0.0.1", 0))
                client_port = udp_sock.getsockname()[1]
                nncs1_be = 0x7F000001
                nncs2_be = 0x7F000002

                # Type 1 on nncs1: reply from nncs1 & same port
                probe1 = struct.pack("!IIII", 1, 0, 0, 0)
                udp_sock.sendto(probe1, (NNCS1_IP, nncs1_p1))
                resp1, from1 = udp_sock.recvfrom(64)
                assert from1 == (NNCS1_IP, nncs1_p1), f"unexpected NNCS type 1 sender: {from1}"
                assert struct.unpack("!IIII", resp1) == (1, client_port, nncs1_be, nncs1_be)

                # Type 2 on nncs1: reply from nncs2 & alternate ephemeral port
                probe2 = struct.pack("!IIII", 2, 0, nncs1_be, 0)
                udp_sock.sendto(probe2, (NNCS1_IP, nncs1_p1))
                resp2, from2 = udp_sock.recvfrom(64)
                assert from2 == (NNCS2_IP, alt2_port), f"unexpected NNCS type 2 sender (from nncs1): {from2}"
                assert struct.unpack("!IIII", resp2) == (2, client_port, nncs1_be, nncs1_be)

                # Type 2 on nncs2: reply from nncs1 & alternate ephemeral port
                udp_sock.sendto(probe2, (NNCS2_IP, nncs2_p1))
                resp2b, from2b = udp_sock.recvfrom(64)
                assert from2b == (NNCS1_IP, alt1_port), f"unexpected NNCS type 2 sender (from nncs2): {from2b}"
                assert struct.unpack("!IIII", resp2b) == (2, client_port, nncs1_be, nncs2_be)

                # Type 3 on nncs1: reply from nncs1 & alternate ephemeral port
                probe3 = struct.pack("!IIII", 3, 0, nncs1_be, 0)
                udp_sock.sendto(probe3, (NNCS1_IP, nncs1_p1))
                resp3, from3 = udp_sock.recvfrom(64)
                assert from3 == (NNCS1_IP, alt1_port), f"unexpected NNCS type 3 sender: {from3}"
                assert struct.unpack("!IIII", resp3) == (3, client_port, nncs1_be, nncs1_be)

                # Type 101 (0x65) on nncs1: reply from nncs1 & same port
                probe101 = struct.pack("!IIII", 101, 0, 0, 0)
                udp_sock.sendto(probe101, (NNCS1_IP, nncs1_p1))
                resp101, from101 = udp_sock.recvfrom(64)
                assert from101 == (NNCS1_IP, nncs1_p1), f"unexpected NNCS type 101 sender: {from101}"
                assert struct.unpack("!IIII", resp101) == (101, client_port, nncs1_be, nncs1_be)

                # Type 102 (0x66) on nncs1: reply from nncs1 & alternate ephemeral port
                probe102 = struct.pack("!IIII", 102, 0, nncs1_be, 0)
                udp_sock.sendto(probe102, (NNCS1_IP, nncs1_p1))
                resp102, from102 = udp_sock.recvfrom(64)
                assert from102 == (NNCS1_IP, alt1_port), f"unexpected NNCS type 102 sender (from nncs1): {from102}"
                assert struct.unpack("!IIII", resp102) == (102, client_port, nncs1_be, nncs1_be)

                # Type 102 (0x66) on nncs2: reply from nncs2 & alternate ephemeral port
                udp_sock.sendto(probe102, (NNCS2_IP, nncs2_p1))
                resp102b, from102b = udp_sock.recvfrom(64)
                assert from102b == (NNCS2_IP, alt2_port), f"unexpected NNCS type 102 sender (from nncs2): {from102b}"
                assert struct.unpack("!IIII", resp102b) == (102, client_port, nncs1_be, nncs2_be)

                # Type 103 (0x67) on nncs2: reply from nncs2 & same port
                probe103 = struct.pack("!IIII", 103, 0, nncs1_be, 0)
                udp_sock.sendto(probe103, (NNCS2_IP, nncs2_p1))
                resp103, from103 = udp_sock.recvfrom(64)
                assert from103 == (NNCS2_IP, nncs2_p1), f"unexpected NNCS type 103 sender: {from103}"
                assert struct.unpack("!IIII", resp103) == (103, client_port, nncs1_be, nncs2_be)

                # Port 33334: sinkholed (ignored, no reply)
                if has_sinkhole_33334:
                    udp_sock.settimeout(0.25)
                    udp_sock.sendto(b"\x00" * 16, (NNCS1_IP, 33334))
                    try:
                        unexpected, ufrom = udp_sock.recvfrom(64)
                        raise AssertionError(
                            f"expected no reply from port 33334, got {len(unexpected)}B from {ufrom}"
                        )
                    except socket.timeout:
                        pass
                    udp_sock.settimeout(2.0)
            finally:
                udp_sock.close()

        await asyncio.to_thread(_probe_nncs)

        # 1. Auth server round-trip
        auth = await TestNexClient.connect(server.actual_auth_port)
        try:
            await auth.syn(access_key)
            await auth.connect_prudp()
            await auth.ping()

            switch_username = "1311862289879068560"
            expected_pid = int(switch_username)
            assert expected_pid == 0x1234ABCD5678EF90

            fallback_body = await auth.rmc_call(PROTO_AUTH, 2, StreamOut().string("squid").data())
            fallback_s = StreamIn(fallback_body)
            assert fallback_s.u32() == RESULT_OK
            assert fallback_s.u64() == 10001

            get_pid_body = await auth.rmc_call(
                PROTO_AUTH, 4, StreamOut().string(switch_username).data()
            )
            assert StreamIn(get_pid_body).u64() == expected_pid

            body = await auth.rmc_call(PROTO_AUTH, 2, StreamOut().string(switch_username).data())
            s = StreamIn(body)
            result = s.u32()
            pid = s.u64()
            ticket = s.buffer()
            rv_version = s.u8()
            rv_data = StreamIn(s.buffer())
            rv_url = rv_data.string()
            special_count = rv_data.u32()
            special_station = rv_data.string()
            server_time = rv_data.u64()
            assert rv_data.available() == 0
            server_name = s.string()
            source_key_hex = s.string()
            assert s.available() == 0

            assert result == RESULT_OK
            assert pid == expected_pid
            assert rv_version == 1
            assert rv_url == (
                f"prudps:/address=127.0.0.1;port={server.actual_secure_port}"
                f";CID=1;PID=2;sid=1;stream=10;type=2"
            )
            assert special_count == 0
            assert special_station == "prudp:/"
            assert server_time > 0
            assert server_name == "sp2-local-nex"
            source_key = bytes.fromhex(source_key_hex)
            assert len(source_key) == 32
            decrypted = StreamIn(kerberos_decrypt(source_key, ticket))
            session_key = decrypted.raw(32)
            target_pid = decrypted.u64()
            internal = decrypted.buffer()
            assert len(session_key) == 32
            assert target_pid == 2
            assert len(internal) > 0
            assert decrypted.available() == 0

            await auth.disconnect()
        finally:
            await auth.close()

        # 2. Secure server round-trip (real Kerberos CONNECT challenge-response)
        secure = await TestNexClient.connect(server.actual_secure_port)
        try:
            await secure.syn(access_key)
            check_value = 0x0274499D
            req_plain = StreamOut().u64(pid).u32(0).u32(check_value).data()
            req_enc = kerberos_encrypt(session_key, req_plain)
            connect_payload = StreamOut().buffer(internal).buffer(req_enc).data()
            connect_ack_payload = await secure.connect_prudp(payload=connect_payload)
            ack_stream = StreamIn(connect_ack_payload)
            ack_check_buf = ack_stream.buffer()
            assert ack_stream.available() == 0
            assert len(ack_check_buf) == 4
            assert struct.unpack("<I", ack_check_buf)[0] == (check_value + 1) & 0xFFFFFFFF

            body = await secure.rmc_call(PROTO_SECURE, 4)
            s = StreamIn(body)
            assert s.u32() == RESULT_OK
            conn_id = s.u32()
            public_url = s.string()
            assert s.available() == 0
            assert conn_id > 0
            assert public_url.startswith("prudps:/address=127.0.0.1;port=")
            assert public_url.endswith(";type=3")
            assert "Pa=" not in public_url

            id1 = StreamIn(await secure.rmc_call(PROTO_UTILITY, 1)).u64()
            id2 = StreamIn(await secure.rmc_call(PROTO_UTILITY, 1)).u64()
            assert id2 > id1 > 0

            u2 = StreamIn(await secure.rmc_call(PROTO_UTILITY, 2))
            u2_version = u2.u8()
            u2_body = StreamIn(u2.buffer())
            id3 = u2_body.u64()
            pw = u2_body.u64()
            assert u2_version == 0
            assert u2_body.available() == 0
            assert u2.available() == 0
            assert id3 > id2
            assert pw != 0

            # SecureConnection additional methods (RequestConnectionData/RequestUrls/TestConnectivity/etc.)
            for sc_m in (2, 3):
                sc_s = StreamIn(await secure.rmc_call(PROTO_SECURE, sc_m))
                assert sc_s.bool() is True
                assert sc_s.u32() == 0
                assert sc_s.available() == 0
            for sc_m in (5, 6, 7, 8):
                assert await secure.rmc_call(PROTO_SECURE, sc_m) == b""

            # Utility Associate / GetAssociated / GetIntegerSettings
            assert await secure.rmc_call(PROTO_UTILITY, 3) == b""
            assert await secure.rmc_call(PROTO_UTILITY, 4) == b""
            u5 = StreamIn(await secure.rmc_call(PROTO_UTILITY, 5))
            assert u5.u8() == 0
            u5_body = StreamIn(u5.buffer())
            assert u5_body.u64() > id3
            assert u5_body.u64() != 0
            assert u5_body.available() == 0
            assert u5.available() == 0
            assert StreamIn(await secure.rmc_call(PROTO_UTILITY, 6)).u32() == 0
            assert StreamIn(await secure.rmc_call(PROTO_UTILITY, 7)).u32() == 0

            tag_id = StreamIn(await secure.rmc_call(PROTO_UTILITY, 9)).u64()
            assert tag_id > 0

            upd_body = await secure.rmc_call(PROTO_UTILITY, 10)
            assert upd_body == b""

            for r_method in (18, 19, 25):
                assert StreamIn(await secure.rmc_call(PROTO_RANKING, r_method)).u32() == 0

            assert StreamIn(await secure.rmc_call(PROTO_MATCHMAKE_EXT, 60)).u32() == 0
            assert await secure.rmc_call(PROTO_DATASTORE, 1, b"\x01\x02") == b""

            create_params = StreamOut().string("turf-war").u32(42).data()
            gid = StreamIn(await secure.rmc_call(PROTO_MATCHMAKE_EXT, 1, create_params)).u32()
            assert gid > 0

            browse = StreamIn(await secure.rmc_call(PROTO_MATCHMAKE_EXT, 4))
            count = browse.u32()
            assert count == 1
            b_gid = browse.u32()
            _host_pid = browse.u64()
            b_name = browse.string()
            b_attr = browse.u32()
            b_members = browse.u32()
            assert b_gid == gid
            assert b_name == "turf-war"
            assert b_attr == 42
            assert b_members == 1

            join = StreamIn(
                await secure.rmc_call(PROTO_MATCHMAKE_EXT, 2, StreamOut().u32(gid).data())
            )
            assert join.u32() == RESULT_OK
            assert join.u32() == gid

            # Live 332-byte Splatoon 2 v5.5.2 MatchmakeExtension (0x6D.40) AutoMatchmakeWithSearchCriteria_Postpone request
            live_mm40 = bytes.fromhex(
                "0047010000002b00000000000000000000000000000000000000000000000100"
                "08005f00000000000000100a0000000000000100000073000000000000000600"
                "0000000000000000000000000000000000000000000000000000010100000000"
                "0000000000000064000000000000000000240000000300000001000004010000"
                "0400405256000640060000000000000600405573474900030100000000000000"
                "0001000000000000000001000000000000000000000000000001000001000100"
                "0000007800000006000000010000010000010000020030000200300001000002"
                "003000020031000200380002003100010101050000000100002c000000030000"
                "0004004052560006400600000000000004004053490006000000000000000006"
                "0040557347490003010101000000000100000008000000000000001000000000"
                "000000000400000000000000"
            )
            assert len(live_mm40) == 332
            mm40_raw = await secure.rmc_call(PROTO_MATCHMAKE_EXT, 40, live_mm40)
            assert len(mm40_raw) == 184
            assert mm40_raw[:5] == bytes.fromhex("002b000000")

            hs = StreamIn(mm40_raw)
            g_ver = hs.u8()
            gb = StreamIn(hs.buffer())
            assert g_ver == 0
            mm_gid = gb.u32()
            owner_pid = gb.u64()
            host_pid = gb.u64()
            assert mm_gid > 0
            assert owner_pid == expected_pid
            assert host_pid == expected_pid
            assert gb.u16() == 1
            assert gb.u16() == 8
            assert gb.u32() == 0x5F
            assert gb.u32() == 0
            assert gb.u32() == 0x0A10
            assert gb.u32() == 0
            assert gb.string() == ""
            assert gb.available() == 0

            m_ver = hs.u8()
            mb = StreamIn(hs.buffer())
            assert m_ver == 0
            assert hs.available() == 0
            assert mb.u32() == 0  # game_mode
            assert [mb.u32() for _ in range(mb.u32())] == [0, 0, 0, 0, 0, 0]
            assert mb.bool() is True
            assert mb.u32() == 1
            assert mb.buffer() == b""
            assert mb.u32() == 1  # participation_count
            assert mb.u8() == 100
            mm_key = mb.buffer()
            assert len(mm_key) == 16 and mm_key != b"\x00" * 16
            assert mb.u32() == 0  # option0
            assert mb.u8() == 0  # param version
            assert len(mb.buffer()) == 36
            assert mb.u64() == 0  # started_time
            assert mb.string() == ""
            assert mb.u32() == 0
            assert mb.bool() is False
            assert mb.bool() is False
            assert mb.string() == ""
            assert mb.available() == 0

            # Companion MatchmakeExtension session lifecycle methods
            # First receive and validate the server-pushed 0x0E.1 ProcessNotificationEvent right after 0x6D.40.
            notify_pkt = await secure.recv_pkt()
            assert notify_pkt.packet_type == PKT_DATA
            assert notify_pkt.flags & FLAG_RELIABLE
            assert notify_pkt.flags & FLAG_NEED_ACK
            assert notify_pkt.payload[4] == (0x80 | PROTO_NOTIFICATION)
            await secure.send_pkt(
                PrudpLitePacket(
                    packet_type=PKT_DATA,
                    flags=FLAG_ACK,
                    stream_types=0xAF,
                    src_port=15,
                    dst_port=1,
                    fragment_id=0,
                    seq_id=notify_pkt.seq_id,
                )
            )
            n_req = decode_rmc_request(notify_pkt.payload)
            assert n_req.proto_id == PROTO_NOTIFICATION
            assert n_req.method_id == 1
            ns = StreamIn(n_req.params)
            n_ver = ns.u8()
            nb = StreamIn(ns.buffer())
            assert n_ver == 0
            assert ns.available() == 0
            assert nb.u64() == expected_pid  # m_pidSource
            assert nb.u32() == NOTIFY_PARTICIPATION_JOIN  # m_uiType = 3001
            assert nb.u64() == mm_gid  # m_uiParam1 = gid
            assert nb.u64() == expected_pid  # m_uiParam2 = pid
            assert nb.string() == ""  # m_strParam
            assert nb.u64() == 1  # m_uiParam3 = participant count
            assert nb.available() == 0

            # Client replies with an RMC response (bit 7 clear) to the server-pushed notification.
            resp_seq = secure.seq_id
            secure.seq_id += 1
            await secure.send_pkt(
                PrudpLitePacket(
                    packet_type=PKT_DATA,
                    flags=FLAG_RELIABLE | FLAG_NEED_ACK,
                    stream_types=0xAF,
                    src_port=15,
                    dst_port=1,
                    fragment_id=0,
                    seq_id=resp_seq,
                    payload=encode_rmc_success(PROTO_NOTIFICATION, n_req.call_id, 1, b""),
                )
            )
            resp_ack = await secure.recv_pkt()
            assert resp_ack.packet_type == PKT_DATA
            assert resp_ack.flags & FLAG_ACK
            assert resp_ack.seq_id == resp_seq

            for mm_m in (8, 9, 10, 11):
                assert await secure.rmc_call(PROTO_MATCHMAKE_EXT, mm_m) == b""
            assert StreamIn(await secure.rmc_call(PROTO_MATCHMAKE_EXT, 20)).u32() == 0
            assert await secure.rmc_call(PROTO_MATCHMAKE_EXT, 5, StreamOut().u32(mm_gid).data()) == b""

            # MatchMaking (0x15): GetSessionURLs (41) and UnregisterGathering (2)
            assert StreamIn(
                await secure.rmc_call(PROTO_MATCHMAKING, 41, StreamOut().u32(mm_gid).data())
            ).u32() == 0
            assert mm_gid in server.sessions
            unreg = StreamIn(
                await secure.rmc_call(PROTO_MATCHMAKING, 2, StreamOut().u32(mm_gid).data())
            )
            assert unreg.bool() is True
            assert unreg.available() == 0
            assert mm_gid not in server.sessions

            # NATTraversal (0x03): ReportNATProperties (5) and GetRelaySignatureKey (6)
            assert (
                await secure.rmc_call(
                    PROTO_NAT_TRAVERSAL, 5, bytes.fromhex("010000000100000001000000")
                )
                == b""
            )
            relay_key_in = StreamIn(await secure.rmc_call(PROTO_NAT_TRAVERSAL, 6))
            relay_key = relay_key_in.string()
            assert relay_key != ""
            assert relay_key_in.available() == 0

            await secure.disconnect()
        finally:
            await secure.close()

        assert not server.errors, f"server recorded errors: {server.errors}"
    finally:
        await server.stop()


def main() -> None:
    asyncio.run(run_test())
    print("PASS: test-local-nex-server")


if __name__ == "__main__":
    main()
