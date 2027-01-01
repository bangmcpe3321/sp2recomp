// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 sp2recomp contributors

//! Minimal RFC 6455 WebSocket helpers and NEX PRUDPLite v1 packet codec.

use std::collections::HashMap;
use std::io::{self, BufRead, Read, Write};

use crate::crypto::{base64_encode, hmac_md5, random_bytes, sha1};

pub const WS_GUID: &str = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

#[allow(dead_code)]
pub const WS_OP_CONTINUATION: u8 = 0x0;
#[allow(dead_code)]
pub const WS_OP_TEXT: u8 = 0x1;
pub const WS_OP_BINARY: u8 = 0x2;
pub const WS_OP_CLOSE: u8 = 0x8;
pub const WS_OP_PING: u8 = 0x9;
pub const WS_OP_PONG: u8 = 0xA;

pub const PRUDP_MAGIC: u8 = 0x80;

pub const PKT_SYN: u8 = 0;
pub const PKT_CONNECT: u8 = 1;
pub const PKT_DATA: u8 = 2;
pub const PKT_DISCONNECT: u8 = 3;
pub const PKT_PING: u8 = 4;

pub const FLAG_ACK: u16 = 0x0010;
pub const FLAG_RELIABLE: u16 = 0x0020;
pub const FLAG_NEED_ACK: u16 = 0x0040;
#[allow(dead_code)]
pub const FLAG_HAS_SIZE: u16 = 0x0080;
pub const FLAG_MULTI_ACK: u16 = 0x2000;

pub const OPT_SUPPORTED_FUNCTIONS: u8 = 0;
pub const OPT_CONNECTION_SIGNATURE: u8 = 1;
#[allow(dead_code)]
pub const OPT_FRAGMENT_ID: u8 = 2;
#[allow(dead_code)]
pub const OPT_MAX_SUBSTREAM_ID: u8 = 3;
#[allow(dead_code)]
pub const OPT_MINOR_VERSION: u8 = 4;
#[allow(dead_code)]
pub const OPT_LITE_SIGNATURE: u8 = 0x80;

pub const HEADER_SIZE: usize = 12;

pub fn swap_stream_types(stream_types: u8) -> u8 {
    ((stream_types & 0x0F) << 4) | ((stream_types >> 4) & 0x0F)
}

pub fn ws_accept_key(sec_key: &str) -> String {
    let mut input = Vec::with_capacity(sec_key.trim().len() + WS_GUID.len());
    input.extend_from_slice(sec_key.trim().as_bytes());
    input.extend_from_slice(WS_GUID.as_bytes());
    let digest = sha1(&input);
    base64_encode(&digest)
}

fn xor_mask(data: &mut [u8], mask: &[u8; 4]) {
    for (i, b) in data.iter_mut().enumerate() {
        *b ^= mask[i & 3];
    }
}

pub fn ws_server_handshake<R: BufRead, W: Write>(
    reader: &mut R,
    writer: &mut W,
) -> io::Result<HashMap<String, String>> {
    let mut raw = Vec::with_capacity(512);
    loop {
        let n = reader.read_until(b'\n', &mut raw)?;
        if n == 0 {
            return Err(io::Error::new(
                io::ErrorKind::UnexpectedEof,
                "EOF during WebSocket handshake",
            ));
        }
        if raw.ends_with(b"\r\n\r\n") {
            break;
        }
        if raw.len() > 65536 {
            return Err(io::Error::new(
                io::ErrorKind::InvalidData,
                "WebSocket handshake headers too large",
            ));
        }
    }

    let text: String = raw.iter().map(|&b| b as char).collect();
    let mut headers = HashMap::new();
    for line in text.split("\r\n").skip(1) {
        if let Some((k, v)) = line.split_once(':') {
            headers.insert(k.trim().to_ascii_lowercase(), v.trim().to_string());
        }
    }

    let sec_key = headers.get("sec-websocket-key").ok_or_else(|| {
        io::Error::new(
            io::ErrorKind::InvalidData,
            "missing Sec-WebSocket-Key header",
        )
    })?;

    let mut resp_lines = vec![
        "HTTP/1.1 101 Switching Protocols".to_string(),
        "Upgrade: websocket".to_string(),
        "Connection: Upgrade".to_string(),
        format!("Sec-WebSocket-Accept: {}", ws_accept_key(sec_key)),
    ];

    if let Some(proto) = headers.get("sec-websocket-protocol") {
        let offered: Vec<&str> = proto
            .split(',')
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .collect();
        if offered.iter().any(|&p| p == "NEX") {
            resp_lines.push("Sec-WebSocket-Protocol: NEX".to_string());
        } else if let Some(first) = offered.first() {
            resp_lines.push(format!("Sec-WebSocket-Protocol: {}", first));
        }
    }

    let mut response = resp_lines.join("\r\n");
    response.push_str("\r\n\r\n");
    writer.write_all(response.as_bytes())?;
    writer.flush()?;
    Ok(headers)
}

pub fn ws_read_frame<R: Read>(reader: &mut R) -> io::Result<(u8, Vec<u8>)> {
    let mut hdr = [0u8; 2];
    reader.read_exact(&mut hdr)?;
    let opcode = hdr[0] & 0x0F;
    let masked = (hdr[1] & 0x80) != 0;
    let len_byte = hdr[1] & 0x7F;

    let length: usize = match len_byte {
        126 => {
            let mut b = [0u8; 2];
            reader.read_exact(&mut b)?;
            u16::from_be_bytes(b) as usize
        }
        127 => {
            let mut b = [0u8; 8];
            reader.read_exact(&mut b)?;
            u64::from_be_bytes(b) as usize
        }
        n => n as usize,
    };

    let mut mask = [0u8; 4];
    if masked {
        reader.read_exact(&mut mask)?;
    }

    let mut payload = vec![0u8; length];
    if length > 0 {
        reader.read_exact(&mut payload)?;
    }
    if masked {
        xor_mask(&mut payload, &mask);
    }
    Ok((opcode, payload))
}

pub fn ws_write_frame<W: Write>(
    writer: &mut W,
    opcode: u8,
    payload: &[u8],
    mask: bool,
) -> io::Result<()> {
    let b0 = 0x80 | (opcode & 0x0F);
    let length = payload.len();
    let mask_bit = if mask { 0x80u8 } else { 0x00u8 };

    let mut header = Vec::with_capacity(14);
    header.push(b0);
    if length < 126 {
        header.push(mask_bit | (length as u8));
    } else if length <= 0xFFFF {
        header.push(mask_bit | 126);
        header.extend_from_slice(&(length as u16).to_be_bytes());
    } else {
        header.push(mask_bit | 127);
        header.extend_from_slice(&(length as u64).to_be_bytes());
    }

    if mask {
        let mut mask_key = [0u8; 4];
        random_bytes(&mut mask_key);
        header.extend_from_slice(&mask_key);
        let mut masked = payload.to_vec();
        xor_mask(&mut masked, &mask_key);
        writer.write_all(&header)?;
        writer.write_all(&masked)?;
    } else {
        writer.write_all(&header)?;
        writer.write_all(payload)?;
    }
    writer.flush()
}

pub fn calc_connection_signature(access_key: &[u8], payload: &[u8]) -> [u8; 16] {
    hmac_md5(access_key, payload)
}

pub fn encode_options(options: &[(u8, Vec<u8>)]) -> Result<Vec<u8>, String> {
    let mut out = Vec::new();
    for (opt_id, value) in options {
        if value.len() > 255 {
            return Err(format!("option {} exceeds 255 bytes", opt_id));
        }
        out.push(*opt_id);
        out.push(value.len() as u8);
        out.extend_from_slice(value);
    }
    Ok(out)
}

pub fn decode_options(data: &[u8]) -> Result<Vec<(u8, Vec<u8>)>, String> {
    let mut options = Vec::new();
    let mut pos = 0;
    let end = data.len();
    while pos < end {
        if pos + 2 > end {
            return Err("truncated PRUDPLite option header".to_string());
        }
        let opt_id = data[pos];
        let opt_len = data[pos + 1] as usize;
        pos += 2;
        if pos + opt_len > end {
            return Err("truncated PRUDPLite option value".to_string());
        }
        options.push((opt_id, data[pos..pos + opt_len].to_vec()));
        pos += opt_len;
    }
    Ok(options)
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct PrudpLitePacket {
    pub packet_type: u8,
    pub flags: u16,
    pub stream_types: u8,
    pub src_port: u8,
    pub dst_port: u8,
    pub fragment_id: u8,
    pub seq_id: u16,
    pub options: Vec<(u8, Vec<u8>)>,
    pub payload: Vec<u8>,
}

impl PrudpLitePacket {
    pub fn get_option(&self, opt_id: u8) -> Option<&[u8]> {
        self.options
            .iter()
            .rev()
            .find(|(id, _)| *id == opt_id)
            .map(|(_, v)| v.as_slice())
    }

    pub fn encode(&self) -> Result<Vec<u8>, String> {
        let opt_bytes = encode_options(&self.options)?;
        if opt_bytes.len() > 255 {
            return Err("PRUDPLite options exceed 255 bytes".to_string());
        }
        if self.payload.len() > 0xFFFF {
            return Err("PRUDPLite payload exceeds 65535 bytes".to_string());
        }
        let type_flags = (self.flags & 0xFFF0) | (self.packet_type as u16 & 0x000F);
        let mut out = Vec::with_capacity(HEADER_SIZE + opt_bytes.len() + self.payload.len());
        out.push(PRUDP_MAGIC);
        out.push(opt_bytes.len() as u8);
        out.extend_from_slice(&(self.payload.len() as u16).to_le_bytes());
        out.push(self.stream_types);
        out.push(self.src_port);
        out.push(self.dst_port);
        out.push(self.fragment_id);
        out.extend_from_slice(&type_flags.to_le_bytes());
        out.extend_from_slice(&self.seq_id.to_le_bytes());
        out.extend_from_slice(&opt_bytes);
        out.extend_from_slice(&self.payload);
        Ok(out)
    }

    pub fn decode(data: &[u8]) -> Result<Self, String> {
        if data.len() < HEADER_SIZE {
            return Err(format!("PRUDPLite packet too short: {}", data.len()));
        }
        let magic = data[0];
        if magic != PRUDP_MAGIC {
            return Err(format!("invalid PRUDPLite magic: 0x{:02x}", magic));
        }
        let opt_size = data[1] as usize;
        let payload_size = u16::from_le_bytes([data[2], data[3]]) as usize;
        let stream_types = data[4];
        let src_port = data[5];
        let dst_port = data[6];
        let fragment_id = data[7];
        let type_flags = u16::from_le_bytes([data[8], data[9]]);
        let seq_id = u16::from_le_bytes([data[10], data[11]]);

        let opt_end = HEADER_SIZE + opt_size;
        let payload_end = opt_end + payload_size;
        if payload_end > data.len() {
            return Err(format!(
                "truncated PRUDPLite packet: need {}, got {}",
                payload_end,
                data.len()
            ));
        }
        let options = decode_options(&data[HEADER_SIZE..opt_end])?;
        let payload = data[opt_end..payload_end].to_vec();
        Ok(Self {
            packet_type: (type_flags & 0x000F) as u8,
            flags: type_flags & 0xFFF0,
            stream_types,
            src_port,
            dst_port,
            fragment_id,
            seq_id,
            options,
            payload,
        })
    }
}
