// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 sp2recomp contributors

//! Standalone zero-dependency local NEX PRUDPLite v1 / RMC server over WebSocket,
//! plus UDP NNCS NAT-check responder. Port of `v552/tools/local_nex_server/`.

mod crypto;
mod prudp;
mod rmc;

use std::collections::HashMap;
use std::io::{self, BufReader, Write};
use std::net::{Ipv4Addr, SocketAddr, TcpListener, TcpStream, UdpSocket};
use std::sync::{Arc, Mutex};
use std::thread;

use crypto::{hex_encode, md5, random_bytes, sha256};
use prudp::{
    calc_connection_signature, swap_stream_types, ws_read_frame, ws_server_handshake,
    ws_write_frame, PrudpLitePacket, FLAG_ACK, FLAG_MULTI_ACK, FLAG_NEED_ACK, FLAG_RELIABLE,
    OPT_CONNECTION_SIGNATURE, OPT_SUPPORTED_FUNCTIONS, PKT_CONNECT, PKT_DATA, PKT_DISCONNECT,
    PKT_PING, PKT_SYN, WS_OP_BINARY, WS_OP_CLOSE, WS_OP_PING, WS_OP_PONG,
};
use rmc::{
    build_client_ticket, decode_rmc_request, derive_kerberos_key_new, encode_rmc_error,
    encode_rmc_request, encode_rmc_success, kerberos_decrypt, nex_datetime_now, RmcRequest,
    StreamIn, StreamOut,
};

const RESULT_OK: u32 = 0x0001_0001;
const ERROR_NOT_IMPLEMENTED: u32 = 0x8001_0002;
const ERROR_NOT_FOUND: u32 = 0x8001_0003;

const PROTO_NAT_TRAVERSAL: u16 = 0x03;
const PROTO_AUTH: u16 = 0x0A;
const PROTO_SECURE: u16 = 0x0B;
const PROTO_NOTIFICATION: u16 = 0x0E;
const PROTO_MATCHMAKING: u16 = 0x15;
const PROTO_MATCHMAKE_EXT: u16 = 0x6D;
const PROTO_UTILITY: u16 = 0x6E;
const PROTO_RANKING: u16 = 0x70;
const PROTO_DATASTORE: u16 = 0x73;

const NOTIFY_PARTICIPATION_JOIN: u32 = 3001;

const NNCS1_IP: &str = "127.0.0.1";
const NNCS2_IP: &str = "127.0.0.2";
const DEFAULT_NNCS_PORTS: &[u16] = &[10025, 10125, 33334];

fn is_nncs_sinkhole_port(port: u16) -> bool {
    port == 33334 || port == 33335
}

fn is_nncs_alt_same_ip_type(msg_type: u32) -> bool {
    msg_type == 3 || msg_type == 102
}

fn is_nncs_alt_other_ip_type(msg_type: u32) -> bool {
    msg_type == 2
}

fn is_nncs_valid_type(msg_type: u32) -> bool {
    matches!(msg_type, 1 | 2 | 3 | 4 | 5 | 101 | 102 | 103)
}

fn emit(msg: &str) {
    println!("{}", msg);
    let _ = io::stdout().flush();
}

fn pkt_name(pt: u8) -> String {
    match pt {
        PKT_SYN => "SYN".to_string(),
        PKT_CONNECT => "CONNECT".to_string(),
        PKT_DATA => "DATA".to_string(),
        PKT_DISCONNECT => "DISCONNECT".to_string(),
        PKT_PING => "PING".to_string(),
        other => format!("UNK({})", other),
    }
}

fn fmt_pkt(pkt: &PrudpLitePacket, raw: &[u8]) -> String {
    let opts: Vec<String> = pkt
        .options
        .iter()
        .map(|(k, v)| format!("{}:{}", k, hex_encode(v)))
        .collect();
    format!(
        "type={}({}) flags=0x{:04x} st=0x{:02x} src={} dst={} frag={} seq={} opts=[{}] plen={} len={} hex={}",
        pkt_name(pkt.packet_type),
        pkt.packet_type,
        pkt.flags,
        pkt.stream_types,
        pkt.src_port,
        pkt.dst_port,
        pkt.fragment_id,
        pkt.seq_id,
        opts.join(","),
        pkt.payload.len(),
        raw.len(),
        hex_encode(raw)
    )
}

fn parse_numeric_pid(username: &str) -> Option<u64> {
    if username.is_ascii() && !username.is_empty() && username.bytes().all(|b| b.is_ascii_digit()) {
        let val = username.parse::<u64>().ok()?;
        if val > 0 {
            return Some(val);
        }
    }
    None
}

fn ip_to_u32_be(ip: &str) -> Option<u32> {
    let addr: Ipv4Addr = ip.parse().ok()?;
    Some(u32::from_be_bytes(addr.octets()))
}

pub fn encode_nncs_packet(msg_type: u32, port: u32, client_ip: &str, server_ip: &str) -> Vec<u8> {
    let mut out = Vec::with_capacity(16);
    out.extend_from_slice(&msg_type.to_be_bytes());
    out.extend_from_slice(&port.to_be_bytes());
    out.extend_from_slice(&ip_to_u32_be(client_ip).unwrap_or(0).to_be_bytes());
    out.extend_from_slice(&ip_to_u32_be(server_ip).unwrap_or(0).to_be_bytes());
    out
}

#[derive(Clone)]
struct SessionMeta {
    gid: u32,
    host_pid: u64,
    name: String,
    attr: u32,
    game_mode: u32,
    min_participants: u16,
    max_participants: u16,
    members: Vec<u64>,
}

struct PendingNotification {
    event_type: u32,
    gid: u32,
    pid: u64,
    participant_count: u64,
}

struct ClientState {
    role: &'static str,
    session_id: u32,
    server_seq_id: u16,
    server_call_id: u32,
    pid: u64,
    username: String,
    peer_ip: String,
    peer_port: u16,
    pending_notification: Option<PendingNotification>,
}

struct SharedState {
    next_session_id: u32,
    next_pid: u64,
    next_conn_id: u32,
    next_unique_id: u64,
    next_gid: u32,
    sessions: HashMap<u32, SessionMeta>,
}

impl SharedState {
    fn new() -> Self {
        Self {
            next_session_id: 1,
            next_pid: 10001,
            next_conn_id: 1,
            next_unique_id: 1,
            next_gid: 1,
            sessions: HashMap::new(),
        }
    }

    fn alloc_session_id(&mut self) -> u32 {
        let sid = self.next_session_id;
        self.next_session_id = (self.next_session_id % 255) + 1;
        sid
    }

    fn alloc_pid(&mut self) -> u64 {
        let pid = self.next_pid;
        self.next_pid += 1;
        pid
    }

    fn alloc_conn_id(&mut self) -> u32 {
        let cid = self.next_conn_id;
        self.next_conn_id += 1;
        cid
    }

    fn alloc_unique_id(&mut self) -> u64 {
        let uid = self.next_unique_id;
        self.next_unique_id += 1;
        uid
    }

    fn alloc_gid(&mut self) -> u32 {
        let gid = self.next_gid;
        self.next_gid += 1;
        gid
    }
}

struct ServerConfig {
    advertise_ip: String,
    actual_secure_port: u16,
    access_key: Vec<u8>,
}

fn parse_and_rewrite_matchmake_session(
    params: &[u8],
    gid: u32,
    pid: u64,
    session_key: &[u8],
) -> Result<(SessionMeta, Vec<u8>), String> {
    let mut s = StreamIn::new(params);
    // AutoMatchmakeWithSearchCriteria_Postpone (0x6D.40) wraps the request body in an outer struct header.
    if params.len() >= 5 {
        let outer_len = u32::from_le_bytes([params[1], params[2], params[3], params[4]]) as usize;
        if params[0] == 0 && outer_len == params.len() - 5 {
            s.u8()?;
            let inner = s.buffer()?;
            s = StreamIn::new(inner);
        }
    }

    let g_ver = s.u8()?;
    let mut gb = StreamIn::new(s.buffer()?);
    let _id_gathering = gb.u32()?;
    let _pid_owner = gb.u64()?;
    let _pid_host = gb.u64()?;
    let min_participants = gb.u16()?;
    let max_participants = gb.u16()?;
    let participation_policy = gb.u32()?;
    let policy_argument = gb.u32()?;
    let flags = gb.u32()?;
    let g_state = gb.u32()?;
    let description = gb.string()?;
    if gb.available() != 0 {
        return Err(format!(
            "unexpected trailing bytes in Gathering: {}",
            gb.available()
        ));
    }

    let m_ver = s.u8()?;
    let mut mb = StreamIn::new(s.buffer()?);
    let game_mode = mb.u32()?;
    let attrib_count = mb.u32()? as usize;
    let mut attribs = Vec::with_capacity(attrib_count);
    for _ in 0..attrib_count {
        attribs.push(mb.u32()?);
    }
    let open_participation = mb.bool()?;
    let matchmake_system = mb.u32()?;
    let application_buffer = mb.buffer()?;
    let _participation_count = mb.u32()?;
    let progress_score = mb.u8()?;
    let _old_session_key = mb.buffer()?;
    let option0 = mb.u32()?;
    let param_ver = mb.u8()?;
    let param_body = mb.buffer()?;
    let started_time = mb.u64()?;
    let user_password = mb.string()?;
    let refer_gid = mb.u32()?;
    let user_password_enabled = mb.bool()?;
    let system_password_enabled = mb.bool()?;
    let code_word = mb.string()?;
    if mb.available() != 0 {
        return Err(format!(
            "unexpected trailing bytes in MatchmakeSession: {}",
            mb.available()
        ));
    }

    let mut g_out = StreamOut::new();
    g_out
        .u32(gid)
        .pid(pid)
        .pid(pid)
        .u16(min_participants)
        .u16(max_participants)
        .u32(participation_policy)
        .u32(policy_argument)
        .u32(flags)
        .u32(g_state)
        .string(&description);

    let mut m_out = StreamOut::new();
    m_out.u32(game_mode).u32(attribs.len() as u32);
    for &attr in &attribs {
        m_out.u32(attr);
    }
    m_out
        .bool(open_participation)
        .u32(matchmake_system)
        .buffer(application_buffer)
        .u32(1)
        .u8(progress_score)
        .buffer(session_key)
        .u32(option0)
        .structure(param_ver, param_body)
        .u64(started_time)
        .string(&user_password)
        .u32(refer_gid)
        .bool(user_password_enabled)
        .bool(system_password_enabled)
        .string(&code_word);

    let mut sess = StreamOut::new();
    sess.structure(g_ver, g_out.data())
        .structure(m_ver, m_out.data());

    let meta = SessionMeta {
        gid,
        host_pid: pid,
        name: description,
        attr: attribs.first().copied().unwrap_or(0),
        game_mode,
        min_participants,
        max_participants,
        members: vec![pid],
    };
    Ok((meta, sess.into_vec()))
}

fn source_key(username: &str) -> [u8; 32] {
    let input = format!("local-nex-src:{}", username);
    sha256(input.as_bytes())
}

fn build_ticket(username: &str, source_pid: u64) -> (Vec<u8>, [u8; 32]) {
    let sk = source_key(username);
    let server_key = derive_kerberos_key_new(b"securepasswordplz1", 2);
    let (ticket, _session_key) =
        build_client_ticket(&sk, &server_key, source_pid, 2, None, None, None);
    (ticket, sk)
}

fn encode_notification_event(
    source_pid: u64,
    event_type: u32,
    param1: u64,
    param2: u64,
    str_param: &str,
    param3: u64,
) -> Vec<u8> {
    let mut body = StreamOut::new();
    body.pid(source_pid)
        .u32(event_type)
        .u64(param1)
        .u64(param2)
        .string(str_param)
        .u64(param3);
    let mut out = StreamOut::new();
    out.structure(0, body.data());
    out.into_vec()
}

fn unique_id_info(unique_id: u64) -> Vec<u8> {
    let password: u64 = 0x1234_5678_9ABC_DEF0;
    let mut body = StreamOut::new();
    body.u64(unique_id).u64(password);
    let mut out = StreamOut::new();
    out.structure(0, body.data());
    out.into_vec()
}

fn unhandled_rmc(req: &RmcRequest) -> Vec<u8> {
    emit(&format!(
        "[local-nex] UNHANDLED rmc proto=0x{:02x} method={} call_id={} plen={} hex={}",
        req.proto_id,
        req.method_id,
        req.call_id,
        req.params.len(),
        hex_encode(&req.params)
    ));
    encode_rmc_error(req.proto_id, req.call_id, ERROR_NOT_IMPLEMENTED)
}

fn handle_secure_connect(payload: &[u8], state: &mut ClientState) -> Result<Vec<u8>, String> {
    let mut s = StreamIn::new(payload);
    let ticket_internal = s.buffer()?;
    let req_data_enc = s.buffer()?;
    if s.available() != 0 {
        return Err(format!(
            "unexpected trailing bytes in secure CONNECT: {}",
            s.available()
        ));
    }

    let mut ti = StreamIn::new(ticket_internal);
    let ticket_key = ti.buffer()?;
    let server_encrypted = ti.buffer()?;
    if ti.available() != 0 {
        return Err(format!(
            "unexpected trailing bytes in server ticket: {}",
            ti.available()
        ));
    }

    let server_key = derive_kerberos_key_new(b"securepasswordplz1", 2);
    let mut key_concat = Vec::with_capacity(server_key.len() + ticket_key.len());
    key_concat.extend_from_slice(&server_key);
    key_concat.extend_from_slice(ticket_key);
    let final_server_key = md5(&key_concat);

    let sp_bytes = kerberos_decrypt(&final_server_key, server_encrypted)?;
    let mut sp = StreamIn::new(&sp_bytes);
    let _timestamp = sp.u64()?;
    let source_pid = sp.u64()?;
    let session_key = sp.raw(32)?;
    if sp.available() != 0 {
        return Err(format!(
            "unexpected trailing bytes in ServerTicket plaintext: {}",
            sp.available()
        ));
    }

    let rd_bytes = kerberos_decrypt(session_key, req_data_enc)?;
    let mut rd = StreamIn::new(&rd_bytes);
    let pid = rd.u64()?;
    let cid = rd.u32()?;
    let check_value = rd.u32()?;
    if rd.available() != 0 {
        return Err(format!(
            "unexpected trailing bytes in CONNECT request_data: {}",
            rd.available()
        ));
    }

    state.pid = pid;
    let response_value = check_value.wrapping_add(1);
    emit(&format!(
        "[local-nex] secure connect_challenge sid={} src_pid={} pid={} cid={} check=0x{:08x} reply=0x{:08x}",
        state.session_id, source_pid, pid, cid, check_value, response_value
    ));
    let mut out = StreamOut::new();
    out.buffer(&response_value.to_le_bytes());
    Ok(out.into_vec())
}

fn handle_auth(
    req: &RmcRequest,
    state: &mut ClientState,
    shared: &Arc<Mutex<SharedState>>,
    cfg: &ServerConfig,
) -> Vec<u8> {
    match req.method_id {
        1 | 2 => {
            if !req.params.is_empty() {
                if let Ok(name) = StreamIn::new(&req.params).string() {
                    state.username = name;
                }
            }
            let pid = parse_numeric_pid(&state.username).unwrap_or_else(|| {
                shared.lock().unwrap().alloc_pid()
            });
            state.pid = pid;
            let (ticket, sk) = build_ticket(&state.username, pid);
            let rv_url = format!(
                "prudps:/address={};port={};CID=1;PID=2;sid=1;stream=10;type=2",
                cfg.advertise_ip, cfg.actual_secure_port
            );
            let mut rv_body = StreamOut::new();
            rv_body
                .string(&rv_url)
                .u32(0)
                .string("prudp:/")
                .datetime(nex_datetime_now());
            let mut out = StreamOut::new();
            out.u32(RESULT_OK)
                .pid(pid)
                .buffer(&ticket)
                .structure(1, rv_body.data())
                .string("sp2-local-nex");
            if req.method_id == 2 {
                out.string(&hex_encode(&sk));
            }
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        3 => {
            let (ticket, sk) = build_ticket(&state.username, state.pid);
            let mut out = StreamOut::new();
            out.u32(RESULT_OK)
                .buffer(&ticket)
                .string(&hex_encode(&sk));
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        4 => {
            let mut pid = state.pid;
            if !req.params.is_empty() {
                if let Ok(username) = StreamIn::new(&req.params).string() {
                    if let Some(parsed) = parse_numeric_pid(&username) {
                        pid = parsed;
                    }
                }
            }
            let mut out = StreamOut::new();
            out.pid(pid);
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        5 => {
            let mut out = StreamOut::new();
            out.string(&state.username);
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        _ => unhandled_rmc(req),
    }
}

fn handle_secure(
    req: &RmcRequest,
    state: &ClientState,
    shared: &Arc<Mutex<SharedState>>,
) -> Vec<u8> {
    match req.method_id {
        1 | 4 => {
            let conn_id = shared.lock().unwrap().alloc_conn_id();
            let public_url = format!(
                "prudps:/address={};port={};type=3",
                state.peer_ip, state.peer_port
            );
            let mut out = StreamOut::new();
            out.u32(RESULT_OK).u32(conn_id).string(&public_url);
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        2 | 3 => {
            let mut out = StreamOut::new();
            out.bool(true).u32(0);
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        5..=8 => encode_rmc_success(req.proto_id, req.call_id, req.method_id, &[]),
        _ => unhandled_rmc(req),
    }
}

fn handle_utility(
    req: &RmcRequest,
    state: &ClientState,
    shared: &Arc<Mutex<SharedState>>,
) -> Vec<u8> {
    match req.method_id {
        1 => {
            let uid = shared.lock().unwrap().alloc_unique_id();
            let mut out = StreamOut::new();
            out.u64(uid);
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        2 | 5 => {
            let uid = shared.lock().unwrap().alloc_unique_id();
            let info = unique_id_info(uid);
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, &info)
        }
        3 | 4 | 10 => encode_rmc_success(req.proto_id, req.call_id, req.method_id, &[]),
        6 | 7 => {
            let mut out = StreamOut::new();
            out.u32(0);
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        9 => {
            let mut out = StreamOut::new();
            out.u64(if state.pid != 0 { state.pid } else { 1 });
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        _ => unhandled_rmc(req),
    }
}

fn handle_nat_traversal(req: &RmcRequest, state: &ClientState) -> Vec<u8> {
    match req.method_id {
        1 | 2 | 3 | 4 | 7 => encode_rmc_success(req.proto_id, req.call_id, req.method_id, &[]),
        5 => {
            let mut s = StreamIn::new(&req.params);
            let natm = if s.available() >= 4 { s.u32().unwrap_or(0) } else { 0 };
            let natf = if s.available() >= 4 { s.u32().unwrap_or(0) } else { 0 };
            let rtt = if s.available() >= 4 { s.u32().unwrap_or(0) } else { 0 };
            emit(&format!(
                "[local-nex] {} nat_traversal ReportNATProperties natm={} natf={} rtt={}",
                state.role, natm, natf, rtt
            ));
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, &[])
        }
        6 => {
            let mut out = StreamOut::new();
            out.string("0123456789abcdef");
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        _ => unhandled_rmc(req),
    }
}

fn handle_ranking(req: &RmcRequest) -> Vec<u8> {
    match req.method_id {
        18 | 19 | 25 => {
            let mut out = StreamOut::new();
            out.u32(0);
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        _ => unhandled_rmc(req),
    }
}

fn handle_matchmaking(
    req: &RmcRequest,
    state: &ClientState,
    shared: &Arc<Mutex<SharedState>>,
) -> Vec<u8> {
    match req.method_id {
        2 => {
            let gid = if req.params.len() >= 4 {
                StreamIn::new(&req.params).u32().unwrap_or(0)
            } else {
                0
            };
            shared.lock().unwrap().sessions.remove(&gid);
            emit(&format!(
                "[local-nex] {} matchmaking UnregisterGathering gid={} -> True",
                state.role, gid
            ));
            let mut out = StreamOut::new();
            out.bool(true);
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        41 => {
            let mut out = StreamOut::new();
            out.u32(0);
            encode_rmc_success(req.proto_id, req.call_id, req.method_id, out.data())
        }
        _ => unhandled_rmc(req),
    }
}

fn handle_matchmake(
    req: &RmcRequest,
    state: &mut ClientState,
    shared: &Arc<Mutex<SharedState>>,
) -> Result<Vec<u8>, String> {
    match req.method_id {
        1 => {
            let mut name = String::new();
            let mut attr = 0u32;
            if !req.params.is_empty() {
                let mut s = StreamIn::new(&req.params);
                if let Ok(n) = s.string() {
                    name = n;
                    if s.available() >= 4 {
                        attr = s.u32().unwrap_or(0);
                    }
                }
            }
            let gid = {
                let mut st = shared.lock().unwrap();
                let gid = st.alloc_gid();
                st.sessions.insert(
                    gid,
                    SessionMeta {
                        gid,
                        host_pid: state.pid,
                        name,
                        attr,
                        game_mode: 0,
                        min_participants: 0,
                        max_participants: 0,
                        members: vec![state.pid],
                    },
                );
                gid
            };
            let mut out = StreamOut::new();
            out.u32(gid);
            Ok(encode_rmc_success(
                req.proto_id,
                req.call_id,
                req.method_id,
                out.data(),
            ))
        }
        2 => {
            let gid = StreamIn::new(&req.params).u32()?;
            let found = {
                let mut st = shared.lock().unwrap();
                if let Some(sess) = st.sessions.get_mut(&gid) {
                    if !sess.members.contains(&state.pid) {
                        sess.members.push(state.pid);
                    }
                    true
                } else {
                    false
                }
            };
            if !found {
                return Ok(encode_rmc_error(req.proto_id, req.call_id, ERROR_NOT_FOUND));
            }
            let mut out = StreamOut::new();
            out.u32(RESULT_OK).u32(gid);
            Ok(encode_rmc_success(
                req.proto_id,
                req.call_id,
                req.method_id,
                out.data(),
            ))
        }
        4 => {
            let st = shared.lock().unwrap();
            let mut out = StreamOut::new();
            out.u32(st.sessions.len() as u32);
            for sess in st.sessions.values() {
                out.u32(sess.gid)
                    .pid(sess.host_pid)
                    .string(&sess.name)
                    .u32(sess.attr)
                    .u32(sess.members.len() as u32);
            }
            Ok(encode_rmc_success(
                req.proto_id,
                req.call_id,
                req.method_id,
                out.data(),
            ))
        }
        5 => {
            if req.params.len() >= 4 {
                if let Ok(gid) = StreamIn::new(&req.params).u32() {
                    let mut st = shared.lock().unwrap();
                    if let Some(sess) = st.sessions.get_mut(&gid) {
                        sess.members.retain(|&m| m != state.pid);
                    }
                }
            }
            Ok(encode_rmc_success(
                req.proto_id,
                req.call_id,
                req.method_id,
                &[],
            ))
        }
        8..=11 => Ok(encode_rmc_success(
            req.proto_id,
            req.call_id,
            req.method_id,
            &[],
        )),
        18 | 20 | 60 => {
            let mut out = StreamOut::new();
            out.u32(0);
            Ok(encode_rmc_success(
                req.proto_id,
                req.call_id,
                req.method_id,
                out.data(),
            ))
        }
        38..=41 => {
            let gid = shared.lock().unwrap().alloc_gid();
            let mut session_key = [0u8; 16];
            random_bytes(&mut session_key);
            let (meta, sess_bytes) =
                parse_and_rewrite_matchmake_session(&req.params, gid, state.pid, &session_key)?;
            let count = meta.members.len() as u64;
            let min_p = meta.min_participants;
            let max_p = meta.max_participants;
            let mode = meta.game_mode;
            shared.lock().unwrap().sessions.insert(gid, meta);
            state.pending_notification = Some(PendingNotification {
                event_type: NOTIFY_PARTICIPATION_JOIN,
                gid,
                pid: state.pid,
                participant_count: count,
            });
            emit(&format!(
                "[local-nex] {} matchmake method={} gid={} pid={} min={} max={} mode={}",
                state.role, req.method_id, gid, state.pid, min_p, max_p, mode
            ));
            Ok(encode_rmc_success(
                req.proto_id,
                req.call_id,
                req.method_id,
                &sess_bytes,
            ))
        }
        _ => Ok(unhandled_rmc(req)),
    }
}

fn dispatch_rmc(
    req: &RmcRequest,
    state: &mut ClientState,
    shared: &Arc<Mutex<SharedState>>,
    cfg: &ServerConfig,
) -> Result<Vec<u8>, String> {
    match req.proto_id {
        PROTO_NAT_TRAVERSAL => Ok(handle_nat_traversal(req, state)),
        PROTO_AUTH => Ok(handle_auth(req, state, shared, cfg)),
        PROTO_SECURE => Ok(handle_secure(req, state, shared)),
        PROTO_UTILITY => Ok(handle_utility(req, state, shared)),
        PROTO_MATCHMAKING => Ok(handle_matchmaking(req, state, shared)),
        PROTO_MATCHMAKE_EXT => handle_matchmake(req, state, shared),
        PROTO_RANKING => Ok(handle_ranking(req)),
        PROTO_DATASTORE => {
            emit(&format!(
                "[local-nex] {} datastore method={} call_id={} plen={} -> empty success",
                state.role,
                req.method_id,
                req.call_id,
                req.params.len()
            ));
            Ok(encode_rmc_success(
                req.proto_id,
                req.call_id,
                req.method_id,
                &[],
            ))
        }
        _ => Ok(unhandled_rmc(req)),
    }
}

fn send_packet(writer: &mut TcpStream, pkt: &PrudpLitePacket, state: &ClientState) -> io::Result<()> {
    let raw = pkt
        .encode()
        .map_err(|e| io::Error::new(io::ErrorKind::InvalidData, e))?;
    emit(&format!(
        "[local-nex] {} tx sid={} {}",
        state.role,
        state.session_id,
        fmt_pkt(pkt, &raw)
    ));
    ws_write_frame(writer, WS_OP_BINARY, &raw, false)
}

fn handle_packet(
    writer: &mut TcpStream,
    pkt: &PrudpLitePacket,
    state: &mut ClientState,
    shared: &Arc<Mutex<SharedState>>,
    cfg: &ServerConfig,
) -> Result<bool, String> {
    let reply_st = swap_stream_types(pkt.stream_types);

    if pkt.packet_type == PKT_SYN {
        let sig = calc_connection_signature(&cfg.access_key, &pkt.payload);
        let supported_functions = if state.role == "secure" {
            0u32.to_le_bytes().to_vec()
        } else {
            pkt.get_option(OPT_SUPPORTED_FUNCTIONS)
                .map(|v| v.to_vec())
                .unwrap_or_else(|| 0u32.to_le_bytes().to_vec())
        };
        let reply = PrudpLitePacket {
            packet_type: PKT_SYN,
            flags: FLAG_ACK,
            stream_types: reply_st,
            src_port: pkt.dst_port,
            dst_port: pkt.src_port,
            fragment_id: 0,
            seq_id: pkt.seq_id,
            options: vec![
                (OPT_SUPPORTED_FUNCTIONS, supported_functions),
                (OPT_CONNECTION_SIGNATURE, sig.to_vec()),
            ],
            payload: Vec::new(),
        };
        send_packet(writer, &reply, state).map_err(|e| e.to_string())?;
        return Ok(false);
    }

    if matches!(pkt.packet_type, PKT_CONNECT | PKT_PING | PKT_DISCONNECT) {
        let reply_payload =
            if pkt.packet_type == PKT_CONNECT && state.role == "secure" && !pkt.payload.is_empty() {
                handle_secure_connect(&pkt.payload, state)?
            } else {
                Vec::new()
            };
        let reply = PrudpLitePacket {
            packet_type: pkt.packet_type,
            flags: FLAG_ACK,
            stream_types: reply_st,
            src_port: pkt.dst_port,
            dst_port: pkt.src_port,
            fragment_id: 0,
            seq_id: pkt.seq_id,
            options: Vec::new(),
            payload: reply_payload,
        };
        send_packet(writer, &reply, state).map_err(|e| e.to_string())?;
        return Ok(pkt.packet_type == PKT_DISCONNECT);
    }

    if pkt.packet_type == PKT_DATA {
        if (pkt.flags & (FLAG_ACK | FLAG_MULTI_ACK)) != 0 {
            return Ok(false);
        }

        let ack = PrudpLitePacket {
            packet_type: PKT_DATA,
            flags: FLAG_ACK,
            stream_types: reply_st,
            src_port: pkt.dst_port,
            dst_port: pkt.src_port,
            fragment_id: 0,
            seq_id: pkt.seq_id,
            options: Vec::new(),
            payload: Vec::new(),
        };
        send_packet(writer, &ack, state).map_err(|e| e.to_string())?;

        if !pkt.payload.is_empty() {
            if pkt.payload.len() >= 5 && (pkt.payload[4] & 0x80) == 0 {
                emit(&format!(
                    "[local-nex] {} rmc_resp sid={} proto=0x{:02x} plen={} hex={}",
                    state.role,
                    state.session_id,
                    pkt.payload[4] & 0x7F,
                    pkt.payload.len(),
                    hex_encode(&pkt.payload)
                ));
                return Ok(false);
            }

            let req = decode_rmc_request(&pkt.payload)?;
            emit(&format!(
                "[local-nex] {} rmc proto=0x{:02x} method={} call_id={} plen={}",
                state.role,
                req.proto_id,
                req.method_id,
                req.call_id,
                req.params.len()
            ));
            let resp_payload = dispatch_rmc(&req, state, shared, cfg)?;
            let seq_id = state.server_seq_id;
            state.server_seq_id = seq_id.wrapping_add(1);
            let data_reply = PrudpLitePacket {
                packet_type: PKT_DATA,
                flags: FLAG_RELIABLE | FLAG_NEED_ACK,
                stream_types: reply_st,
                src_port: pkt.dst_port,
                dst_port: pkt.src_port,
                fragment_id: 0,
                seq_id,
                options: Vec::new(),
                payload: resp_payload,
            };
            send_packet(writer, &data_reply, state).map_err(|e| e.to_string())?;

            if let Some(notify) = state.pending_notification.take() {
                let call_id = state.server_call_id;
                state.server_call_id = call_id.wrapping_add(1);
                let params = encode_notification_event(
                    notify.pid,
                    notify.event_type,
                    notify.gid as u64,
                    notify.pid,
                    "",
                    notify.participant_count,
                );
                let rmc_req = encode_rmc_request(PROTO_NOTIFICATION, call_id, 1, &params);
                let n_seq_id = state.server_seq_id;
                state.server_seq_id = n_seq_id.wrapping_add(1);
                let notify_pkt = PrudpLitePacket {
                    packet_type: PKT_DATA,
                    flags: FLAG_RELIABLE | FLAG_NEED_ACK,
                    stream_types: reply_st,
                    src_port: pkt.dst_port,
                    dst_port: pkt.src_port,
                    fragment_id: 0,
                    seq_id: n_seq_id,
                    options: Vec::new(),
                    payload: rmc_req,
                };
                emit(&format!(
                    "[local-nex] {} notify proto=0x{:02x} method=1 call_id={} type={} gid={} pid={} count={}",
                    state.role,
                    PROTO_NOTIFICATION,
                    call_id,
                    notify.event_type,
                    notify.gid,
                    notify.pid,
                    notify.participant_count
                ));
                send_packet(writer, &notify_pkt, state).map_err(|e| e.to_string())?;
            }
        }
        return Ok(false);
    }

    Ok(false)
}

fn handle_client(
    stream: TcpStream,
    role: &'static str,
    shared: Arc<Mutex<SharedState>>,
    cfg: Arc<ServerConfig>,
) {
    let _ = stream.set_nodelay(true);
    let peer = stream.peer_addr().ok();
    let (peer_ip, peer_port) = match peer {
        Some(SocketAddr::V4(a)) => (a.ip().to_string(), a.port()),
        Some(SocketAddr::V6(a)) => (a.ip().to_string(), a.port()),
        None => ("127.0.0.1".to_string(), 0),
    };
    let session_id = shared.lock().unwrap().alloc_session_id();
    let mut state = ClientState {
        role,
        session_id,
        server_seq_id: 1,
        server_call_id: 1,
        pid: 10001,
        username: "player".to_string(),
        peer_ip,
        peer_port,
        pending_notification: None,
    };

    let mut reader = match stream.try_clone() {
        Ok(s) => BufReader::new(s),
        Err(e) => {
            emit(&format!("[local-nex] {} clone error: {}", role, e));
            return;
        }
    };
    let mut writer = stream;

    let headers = match ws_server_handshake(&mut reader, &mut writer) {
        Ok(h) => h,
        Err(e) => {
            emit(&format!("[local-nex] {} client error: {}", role, e));
            return;
        }
    };
    let proto_hdr = headers
        .get("sec-websocket-protocol")
        .map(String::as_str)
        .unwrap_or("");
    emit(&format!(
        "[local-nex] {} ws_upgrade peer={:?} proto={:?} sid={}",
        role, peer, proto_hdr, state.session_id
    ));

    loop {
        let (opcode, payload) = match ws_read_frame(&mut reader) {
            Ok(frame) => frame,
            Err(e) if e.kind() == io::ErrorKind::UnexpectedEof => {
                emit(&format!(
                    "[local-nex] {} ws_eof peer={:?} sid={}",
                    role, peer, state.session_id
                ));
                break;
            }
            Err(e) => {
                emit(&format!("[local-nex] {} client error: {}", role, e));
                break;
            }
        };

        match opcode {
            WS_OP_PING => {
                if let Err(e) = ws_write_frame(&mut writer, WS_OP_PONG, &payload, false) {
                    emit(&format!("[local-nex] {} pong error: {}", role, e));
                    break;
                }
            }
            WS_OP_CLOSE => {
                emit(&format!(
                    "[local-nex] {} ws_close peer={:?} sid={}",
                    role, peer, state.session_id
                ));
                let _ = ws_write_frame(&mut writer, WS_OP_CLOSE, &payload, false);
                break;
            }
            WS_OP_BINARY => {
                let pkt = match PrudpLitePacket::decode(&payload) {
                    Ok(p) => p,
                    Err(e) => {
                        emit(&format!("[local-nex] {} client error: {}", role, e));
                        break;
                    }
                };
                emit(&format!(
                    "[local-nex] {} rx sid={} {}",
                    role,
                    state.session_id,
                    fmt_pkt(&pkt, &payload)
                ));
                match handle_packet(&mut writer, &pkt, &mut state, &shared, &cfg) {
                    Ok(true) => break,
                    Ok(false) => {}
                    Err(e) => {
                        emit(&format!("[local-nex] {} client error: {}", role, e));
                        break;
                    }
                }
            }
            _ => {}
        }
    }
}

struct NncsTable {
    sockets: HashMap<(String, u16), UdpSocket>,
    alt_sockets: HashMap<String, UdpSocket>,
}

fn spawn_nncs_threads(
    bind_ip: &str,
    nncs_ports: &[u16],
) -> (Vec<(String, u16)>, HashMap<String, u16>) {
    let mut endpoints = Vec::new();
    let mut alt_ports = HashMap::new();
    let mut sockets_map: HashMap<(String, u16), UdpSocket> = HashMap::new();
    let mut alt_map: HashMap<String, UdpSocket> = HashMap::new();

    if nncs_ports.is_empty() {
        return (endpoints, alt_ports);
    }

    let nncs_ips: Vec<&str> = if bind_ip == NNCS1_IP {
        vec![NNCS1_IP, NNCS2_IP]
    } else {
        vec![bind_ip]
    };

    let mut rx_tasks: Vec<(String, u16, UdpSocket, bool)> = Vec::new();

    for &ip in &nncs_ips {
        match UdpSocket::bind(format!("{}:0", ip)) {
            Ok(sock) => {
                if let Ok(SocketAddr::V4(addr)) = sock.local_addr() {
                    let p = addr.port();
                    alt_ports.insert(ip.to_string(), p);
                    if let Ok(cloned) = sock.try_clone() {
                        alt_map.insert(ip.to_string(), cloned);
                    }
                    rx_tasks.push((ip.to_string(), p, sock, true));
                }
            }
            Err(e) => emit(&format!("[local-nex] nncs alt bind skipped ip={}: {}", ip, e)),
        }
        for &port in nncs_ports {
            match UdpSocket::bind(format!("{}:{}", ip, port)) {
                Ok(sock) => {
                    let actual_port = sock
                        .local_addr()
                        .ok()
                        .map(|a| a.port())
                        .unwrap_or(port);
                    endpoints.push((ip.to_string(), actual_port));
                    if let Ok(cloned) = sock.try_clone() {
                        sockets_map.insert((ip.to_string(), actual_port), cloned);
                    }
                    rx_tasks.push((ip.to_string(), actual_port, sock, false));
                }
                Err(e) => emit(&format!(
                    "[local-nex] nncs bind skipped ip={} port={}: {}",
                    ip, port, e
                )),
            }
        }
    }

    let table = Arc::new(NncsTable {
        sockets: sockets_map,
        alt_sockets: alt_map,
    });

    for (server_ip, port, sock, is_alt) in rx_tasks {
        let tbl = Arc::clone(&table);
        thread::spawn(move || {
            let mut buf = [0u8; 2048];
            loop {
                let (len, peer) = match sock.recv_from(&mut buf) {
                    Ok(v) => v,
                    Err(_) => break,
                };
                let data = &buf[..len];
                if is_alt || is_nncs_sinkhole_port(port) {
                    emit(&format!(
                        "[local-nex] nncs ip={} port={} rx peer={} len={} hex={} (ignored)",
                        server_ip,
                        port,
                        peer,
                        len,
                        hex_encode(data)
                    ));
                    continue;
                }
                emit(&format!(
                    "[local-nex] nncs ip={} port={} rx peer={} len={} hex={}",
                    server_ip,
                    port,
                    peer,
                    len,
                    hex_encode(data)
                ));
                if len < 4 {
                    continue;
                }
                let msg_type = u32::from_be_bytes([data[0], data[1], data[2], data[3]]);
                if !is_nncs_valid_type(msg_type) {
                    continue;
                }
                let client_ip = peer.ip().to_string();
                let client_port = peer.port() as u32;
                let resp = encode_nncs_packet(msg_type, client_port, &client_ip, &server_ip);

                let mut tx_sock: &UdpSocket = &sock;
                let mut tx_ip = server_ip.as_str();
                let mut tx_port = port;

                if is_nncs_alt_other_ip_type(msg_type) {
                    let other_ip = if server_ip == NNCS1_IP {
                        NNCS2_IP
                    } else {
                        NNCS1_IP
                    };
                    if let Some(alt) = tbl.alt_sockets.get(other_ip) {
                        tx_sock = alt;
                        tx_ip = other_ip;
                        tx_port = alt.local_addr().map(|a| a.port()).unwrap_or(0);
                    } else if let Some(((ip, p), tr)) = tbl
                        .sockets
                        .iter()
                        .find(|((ip, p), _)| ip == other_ip && !is_nncs_sinkhole_port(*p))
                    {
                        tx_sock = tr;
                        tx_ip = ip.as_str();
                        tx_port = *p;
                    }
                } else if is_nncs_alt_same_ip_type(msg_type) {
                    if let Some(alt) = tbl.alt_sockets.get(&server_ip) {
                        tx_sock = alt;
                        tx_ip = server_ip.as_str();
                        tx_port = alt.local_addr().map(|a| a.port()).unwrap_or(0);
                    } else if let Some(((ip, p), tr)) = tbl.sockets.iter().find(|((ip, p), _)| {
                        ip == &server_ip && *p != port && !is_nncs_sinkhole_port(*p)
                    }) {
                        tx_sock = tr;
                        tx_ip = ip.as_str();
                        tx_port = *p;
                    }
                }

                let _ = tx_sock.send_to(&resp, peer);
                emit(&format!(
                    "[local-nex] nncs tx_ip={} tx_port={} rx_ip={} rx_port={} peer={} type={} len={} hex={}",
                    tx_ip,
                    tx_port,
                    server_ip,
                    port,
                    peer,
                    msg_type,
                    resp.len(),
                    hex_encode(&resp)
                ));
            }
        });
    }

    (endpoints, alt_ports)
}

fn parse_u32_radix(s: &str) -> Result<u32, String> {
    let trimmed = s.trim();
    if let Some(hex) = trimmed.strip_prefix("0x").or_else(|| trimmed.strip_prefix("0X")) {
        u32::from_str_radix(hex, 16).map_err(|e| e.to_string())
    } else {
        trimmed.parse::<u32>().map_err(|e| e.to_string())
    }
}

struct CliArgs {
    bind: String,
    advertise_ip: Option<String>,
    auth_port: u16,
    secure_port: u16,
    access_key: String,
    game_server_id: u32,
    nncs_enabled: bool,
    nncs_ports: Vec<u16>,
}

fn parse_args() -> CliArgs {
    let mut args = CliArgs {
        bind: "127.0.0.1".to_string(),
        advertise_ip: None,
        auth_port: 60000,
        secure_port: 60001,
        access_key: "4eb18d39".to_string(),
        game_server_id: 0x2DF3_3D01,
        nncs_enabled: true,
        nncs_ports: DEFAULT_NNCS_PORTS.to_vec(),
    };

    let raw: Vec<String> = std::env::args().skip(1).collect();
    let mut i = 0;
    while i < raw.len() {
        let arg = &raw[i];
        let next_val = |idx: &mut usize, name: &str| -> String {
            *idx += 1;
            if *idx >= raw.len() {
                eprintln!("missing value for {}", name);
                std::process::exit(2);
            }
            raw[*idx].clone()
        };
        match arg.as_str() {
            "--bind" => args.bind = next_val(&mut i, "--bind"),
            "--advertise-ip" => args.advertise_ip = Some(next_val(&mut i, "--advertise-ip")),
            "--auth-port" => {
                args.auth_port = next_val(&mut i, "--auth-port")
                    .parse()
                    .unwrap_or_else(|e| {
                        eprintln!("invalid --auth-port: {}", e);
                        std::process::exit(2);
                    });
            }
            "--secure-port" => {
                args.secure_port = next_val(&mut i, "--secure-port")
                    .parse()
                    .unwrap_or_else(|e| {
                        eprintln!("invalid --secure-port: {}", e);
                        std::process::exit(2);
                    });
            }
            "--access-key" => args.access_key = next_val(&mut i, "--access-key"),
            "--game-server-id" => {
                args.game_server_id = parse_u32_radix(&next_val(&mut i, "--game-server-id"))
                    .unwrap_or_else(|e| {
                        eprintln!("invalid --game-server-id: {}", e);
                        std::process::exit(2);
                    });
            }
            "--nncs" => args.nncs_enabled = true,
            "--no-nncs" => args.nncs_enabled = false,
            "--nncs-ports" => {
                let val = next_val(&mut i, "--nncs-ports");
                args.nncs_ports = val
                    .split(',')
                    .map(str::trim)
                    .filter(|s| !s.is_empty())
                    .map(|p| {
                        p.parse::<u16>().unwrap_or_else(|e| {
                            eprintln!("invalid --nncs-ports entry '{}': {}", p, e);
                            std::process::exit(2);
                        })
                    })
                    .collect();
            }
            "-h" | "--help" => {
                println!(
                    "Usage: sp2-local-nex [OPTIONS]\n\
                     Options:\n\
                     \x20 --bind <ip>             Bind address (default: 127.0.0.1; supports 0.0.0.0 or Radmin VPN IP)\n\
                     \x20 --advertise-ip <ip>     IP advertised in Auth Secure URL (defaults to --bind or 127.0.0.1 for 0.0.0.0)\n\
                     \x20 --auth-port <port>      Auth server port (default: 60000)\n\
                     \x20 --secure-port <port>    Secure server port (default: 60001)\n\
                     \x20 --access-key <key>      PRUDPLite access key (default: 4eb18d39)\n\
                     \x20 --game-server-id <id>   NEX game server ID (default: 0x2df33d01)\n\
                     \x20 --nncs / --no-nncs      Enable/disable UDP NNCS NAT-check responder (default: enabled)\n\
                     \x20 --nncs-ports <csv>      Comma-separated NNCS UDP ports (default: 10025,10125,33334)"
                );
                std::process::exit(0);
            }
            other => {
                eprintln!("unknown argument: {}", other);
                std::process::exit(2);
            }
        }
        i += 1;
    }
    args
}

fn accept_loop(
    listener: TcpListener,
    role: &'static str,
    shared: Arc<Mutex<SharedState>>,
    cfg: Arc<ServerConfig>,
) {
    for incoming in listener.incoming() {
        match incoming {
            Ok(stream) => {
                let sh = Arc::clone(&shared);
                let cf = Arc::clone(&cfg);
                thread::spawn(move || handle_client(stream, role, sh, cf));
            }
            Err(e) => {
                emit(&format!("[local-nex] {} accept error: {}", role, e));
            }
        }
    }
}

fn main() {
    let args = parse_args();
    let advertise_ip = args.advertise_ip.unwrap_or_else(|| {
        if args.bind == "0.0.0.0" {
            "127.0.0.1".to_string()
        } else {
            args.bind.clone()
        }
    });

    let auth_listener = TcpListener::bind(format!("{}:{}", args.bind, args.auth_port))
        .unwrap_or_else(|e| {
            eprintln!(
                "failed to bind auth server on {}:{}: {}",
                args.bind, args.auth_port, e
            );
            std::process::exit(1);
        });
    let secure_listener = TcpListener::bind(format!("{}:{}", args.bind, args.secure_port))
        .unwrap_or_else(|e| {
            eprintln!(
                "failed to bind secure server on {}:{}: {}",
                args.bind, args.secure_port, e
            );
            std::process::exit(1);
        });

    let actual_auth_port = auth_listener.local_addr().unwrap().port();
    let actual_secure_port = secure_listener.local_addr().unwrap().port();

    let (nncs_endpoints, nncs_alt_ports) = if args.nncs_enabled {
        spawn_nncs_threads(&args.bind, &args.nncs_ports)
    } else {
        (Vec::new(), HashMap::new())
    };

    emit(&format!(
        "[local-nex] listening auth={}:{} secure={}:{} nncs={:?} nncs_alt={:?} game_server_id=0x{:08x}",
        args.bind,
        actual_auth_port,
        args.bind,
        actual_secure_port,
        nncs_endpoints,
        nncs_alt_ports,
        args.game_server_id
    ));

    let cfg = Arc::new(ServerConfig {
        advertise_ip,
        actual_secure_port,
        access_key: args.access_key.into_bytes(),
    });
    let shared = Arc::new(Mutex::new(SharedState::new()));

    let auth_shared = Arc::clone(&shared);
    let auth_cfg = Arc::clone(&cfg);
    let auth_thread = thread::spawn(move || accept_loop(auth_listener, "auth", auth_shared, auth_cfg));

    accept_loop(secure_listener, "secure", shared, cfg);
    let _ = auth_thread.join();
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::crypto::{hmac_md5, md5, rc4, sha1, sha256};
    use crate::prudp::{calc_connection_signature, ws_accept_key, OPT_SUPPORTED_FUNCTIONS};
    use crate::rmc::{
        build_client_ticket, derive_kerberos_key_new, encode_rmc_success, kerberos_decrypt,
        kerberos_encrypt, nex_datetime_from_ymd_hms,
    };

    #[test]
    fn test_ws_accept_key_rfc6455() {
        assert_eq!(
            ws_accept_key("dGhlIHNhbXBsZSBub25jZQ=="),
            "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="
        );
    }

    #[test]
    fn test_md5_hmac_sha1_sha256_vectors() {
        assert_eq!(
            hex_encode(&md5(b"abc")),
            "900150983cd24fb0d6963f7d28e17f72"
        );
        assert_eq!(
            hex_encode(&hmac_md5(b"key", b"The quick brown fox jumps over the lazy dog")),
            "80070713463e7749b90c2dc24911e275"
        );
        assert_eq!(
            hex_encode(&sha1(b"abc")),
            "a9993e364706816aba3e25717850c26c9cd0d89d"
        );
        assert_eq!(
            hex_encode(&sha256(b"abc")),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
    }

    #[test]
    fn test_rc4_known_vector() {
        assert_eq!(hex_encode(&rc4(b"Key", b"Plaintext")), "bbf316e8d940af0ad3");
    }

    #[test]
    fn test_derive_kerberos_key_new_and_ticket_roundtrip() {
        let server_key = derive_kerberos_key_new(b"securepasswordplz1", 2);
        let source_key = sha256(b"local-nex-src:10001");
        let fixed_sk = [0x42u8; 32];
        let fixed_tk = [0x11u8; 16];
        let ts = nex_datetime_from_ymd_hms(2026, 12, 30, 8, 0, 0);

        let (ticket, sk_out) = build_client_ticket(
            &source_key,
            &server_key,
            10001,
            2,
            Some(fixed_sk),
            Some(fixed_tk),
            Some(ts),
        );
        assert_eq!(sk_out, fixed_sk);

        let client_plain = kerberos_decrypt(&source_key, &ticket).unwrap();
        let mut cp = StreamIn::new(&client_plain);
        assert_eq!(cp.raw(32).unwrap(), &fixed_sk);
        assert_eq!(cp.u64().unwrap(), 2);
        let internal = cp.buffer().unwrap();
        assert_eq!(cp.available(), 0);

        let mut ti = StreamIn::new(internal);
        let tk = ti.buffer().unwrap();
        let srv_enc = ti.buffer().unwrap();
        assert_eq!(tk, &fixed_tk);
        let mut kc = Vec::new();
        kc.extend_from_slice(&server_key);
        kc.extend_from_slice(tk);
        let srv_plain = kerberos_decrypt(&md5(&kc), srv_enc).unwrap();
        let mut sp = StreamIn::new(&srv_plain);
        assert_eq!(sp.u64().unwrap(), ts);
        assert_eq!(sp.u64().unwrap(), 10001);
        assert_eq!(sp.raw(32).unwrap(), &fixed_sk);
        assert_eq!(sp.available(), 0);

        let _ = kerberos_encrypt(&source_key, b"ping");
    }

    #[test]
    fn test_calc_connection_signature_and_prudp_roundtrip() {
        let sig = calc_connection_signature(b"4eb18d39", b"");
        let pkt = PrudpLitePacket {
            packet_type: PKT_SYN,
            flags: FLAG_ACK,
            stream_types: 0xA1,
            src_port: 1,
            dst_port: 15,
            fragment_id: 0,
            seq_id: 7,
            options: vec![
                (OPT_SUPPORTED_FUNCTIONS, 0u32.to_le_bytes().to_vec()),
                (OPT_CONNECTION_SIGNATURE, sig.to_vec()),
            ],
            payload: b"hello".to_vec(),
        };
        let encoded = pkt.encode().unwrap();
        assert_eq!(encoded[0], 0x80);
        let decoded = PrudpLitePacket::decode(&encoded).unwrap();
        assert_eq!(decoded, pkt);
    }

    #[test]
    fn test_rmc_success_and_nncs_encode() {
        let resp = encode_rmc_success(0x0A, 1, 2, &[0x01, 0x00, 0x01, 0x00]);
        assert_eq!(
            hex_encode(&resp),
            "0e0000000a01010000000280000001000100"
        );
        let nncs = encode_nncs_packet(1, 54321, "127.0.0.1", "127.0.0.2");
        assert_eq!(
            hex_encode(&nncs),
            "000000010000d4317f0000017f000002"
        );
    }
}
