// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 sp2recomp contributors

//! Minimal NEX binary stream reader/writer, RMC framing, and Kerberos ticket helpers.

use std::time::{SystemTime, UNIX_EPOCH};

use crate::crypto::{constant_time_eq, hmac_md5, md5, random_bytes, rc4};

pub struct StreamOut {
    buf: Vec<u8>,
}

impl StreamOut {
    pub fn new() -> Self {
        Self { buf: Vec::new() }
    }

    pub fn raw(&mut self, data: &[u8]) -> &mut Self {
        self.buf.extend_from_slice(data);
        self
    }

    pub fn u8(&mut self, value: u8) -> &mut Self {
        self.buf.push(value);
        self
    }

    pub fn u16(&mut self, value: u16) -> &mut Self {
        self.buf.extend_from_slice(&value.to_le_bytes());
        self
    }

    pub fn u32(&mut self, value: u32) -> &mut Self {
        self.buf.extend_from_slice(&value.to_le_bytes());
        self
    }

    pub fn u64(&mut self, value: u64) -> &mut Self {
        self.buf.extend_from_slice(&value.to_le_bytes());
        self
    }

    pub fn pid(&mut self, value: u64) -> &mut Self {
        self.u64(value)
    }

    pub fn datetime(&mut self, value: u64) -> &mut Self {
        self.u64(value)
    }

    pub fn bool(&mut self, value: bool) -> &mut Self {
        self.u8(if value { 1 } else { 0 })
    }

    pub fn string(&mut self, value: &str) -> &mut Self {
        let bytes = value.as_bytes();
        let len = bytes.len() + 1;
        self.u16(len as u16);
        self.buf.extend_from_slice(bytes);
        self.buf.push(0);
        self
    }

    pub fn buffer(&mut self, value: &[u8]) -> &mut Self {
        self.u32(value.len() as u32);
        self.buf.extend_from_slice(value);
        self
    }

    #[allow(dead_code)]
    pub fn qbuffer(&mut self, value: &[u8]) -> &mut Self {
        self.u16(value.len() as u16);
        self.buf.extend_from_slice(value);
        self
    }

    pub fn structure(&mut self, version: u8, body: &[u8]) -> &mut Self {
        self.u8(version).buffer(body)
    }

    pub fn data(&self) -> &[u8] {
        &self.buf
    }

    pub fn into_vec(self) -> Vec<u8> {
        self.buf
    }
}

pub struct StreamIn<'a> {
    data: &'a [u8],
    pos: usize,
}

impl<'a> StreamIn<'a> {
    pub fn new(data: &'a [u8]) -> Self {
        Self { data, pos: 0 }
    }

    fn take(&mut self, n: usize) -> Result<&'a [u8], String> {
        let end = self.pos.checked_add(n).ok_or_else(|| "stream overflow".to_string())?;
        if end > self.data.len() {
            return Err(format!(
                "stream underflow: need {}, have {}",
                n,
                self.data.len() - self.pos
            ));
        }
        let chunk = &self.data[self.pos..end];
        self.pos = end;
        Ok(chunk)
    }

    pub fn raw(&mut self, n: usize) -> Result<&'a [u8], String> {
        self.take(n)
    }

    pub fn u8(&mut self) -> Result<u8, String> {
        Ok(self.take(1)?[0])
    }

    pub fn u16(&mut self) -> Result<u16, String> {
        let b = self.take(2)?;
        Ok(u16::from_le_bytes([b[0], b[1]]))
    }

    pub fn u32(&mut self) -> Result<u32, String> {
        let b = self.take(4)?;
        Ok(u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
    }

    pub fn u64(&mut self) -> Result<u64, String> {
        let b = self.take(8)?;
        Ok(u64::from_le_bytes([
            b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
        ]))
    }

    pub fn bool(&mut self) -> Result<bool, String> {
        Ok(self.u8()? != 0)
    }

    pub fn string(&mut self) -> Result<String, String> {
        let length = self.u16()? as usize;
        let mut raw = self.take(length)?;
        if raw.ends_with(&[0]) {
            raw = &raw[..raw.len() - 1];
        }
        Ok(String::from_utf8_lossy(raw).into_owned())
    }

    pub fn buffer(&mut self) -> Result<&'a [u8], String> {
        let len = self.u32()? as usize;
        self.take(len)
    }

    #[allow(dead_code)]
    pub fn qbuffer(&mut self) -> Result<&'a [u8], String> {
        let len = self.u16()? as usize;
        self.take(len)
    }

    pub fn remaining(&mut self) -> &'a [u8] {
        let rest = &self.data[self.pos..];
        self.pos = self.data.len();
        rest
    }

    pub fn available(&self) -> usize {
        self.data.len() - self.pos
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct RmcRequest {
    pub proto_id: u16,
    pub call_id: u32,
    pub method_id: u32,
    pub params: Vec<u8>,
}

fn write_proto_id(out: &mut StreamOut, proto_id: u16) {
    if proto_id < 0x7F {
        out.u8(proto_id as u8);
    } else {
        out.u8(0x7F).u16(proto_id);
    }
}

pub fn decode_rmc_request(data: &[u8]) -> Result<RmcRequest, String> {
    let mut outer = StreamIn::new(data);
    let size = outer.u32()? as usize;
    let body_bytes = outer.raw(size)?;
    let mut body = StreamIn::new(body_bytes);
    let proto_byte = body.u8()?;
    let mut proto_id = (proto_byte & 0x7F) as u16;
    if proto_id == 0x7F {
        proto_id = body.u16()?;
    }
    let call_id = body.u32()?;
    let method_id = body.u32()?;
    let params = body.remaining().to_vec();
    Ok(RmcRequest {
        proto_id,
        call_id,
        method_id,
        params,
    })
}

pub fn encode_rmc_request(proto_id: u16, call_id: u32, method_id: u32, params: &[u8]) -> Vec<u8> {
    let mut inner = StreamOut::new();
    if proto_id < 0x7F {
        inner.u8(0x80 | (proto_id as u8));
    } else {
        inner.u8(0xFF).u16(proto_id);
    }
    inner.u32(call_id).u32(method_id).raw(params);
    let mut outer = StreamOut::new();
    outer.u32(inner.data().len() as u32).raw(inner.data());
    outer.into_vec()
}

pub fn encode_rmc_success(proto_id: u16, call_id: u32, method_id: u32, body: &[u8]) -> Vec<u8> {
    let mut inner = StreamOut::new();
    write_proto_id(&mut inner, proto_id);
    inner.u8(1).u32(call_id).u32(method_id | 0x8000).raw(body);
    let mut outer = StreamOut::new();
    outer.u32(inner.data().len() as u32).raw(inner.data());
    outer.into_vec()
}

pub fn encode_rmc_error(proto_id: u16, call_id: u32, error_code: u32) -> Vec<u8> {
    let mut inner = StreamOut::new();
    write_proto_id(&mut inner, proto_id);
    inner.u8(0).u32(error_code).u32(call_id);
    let mut outer = StreamOut::new();
    outer.u32(inner.data().len() as u32).raw(inner.data());
    outer.into_vec()
}

pub fn nex_datetime_from_ymd_hms(
    year: u64,
    month: u64,
    day: u64,
    hour: u64,
    minute: u64,
    second: u64,
) -> u64 {
    (second & 0x3F)
        | ((minute & 0x3F) << 6)
        | ((hour & 0x1F) << 12)
        | ((day & 0x1F) << 17)
        | ((month & 0x0F) << 22)
        | (year << 26)
}

/// Convert UNIX epoch seconds to UTC (year, month, day, hour, minute, second)
/// using Howard Hinnant's civil_from_days algorithm.
pub fn nex_datetime_now() -> u64 {
    let secs = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0);
    let days = (secs / 86_400) as i64;
    let rem = secs % 86_400;
    let hour = rem / 3_600;
    let minute = (rem % 3_600) / 60;
    let second = rem % 60;

    let z = days + 719_468;
    let era = if z >= 0 { z } else { z - 146_096 } / 146_097;
    let doe = (z - era * 146_097) as u64;
    let yoe = (doe - doe / 1_460 + doe / 36_524 - doe / 146_096) / 365;
    let mut y = (yoe as i64) + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    if m <= 2 {
        y += 1;
    }

    nex_datetime_from_ymd_hms(y as u64, m, d, hour, minute, second)
}

pub fn kerberos_encrypt(key: &[u8], data: &[u8]) -> Vec<u8> {
    let mut encrypted = rc4(key, data);
    let mac = hmac_md5(key, &encrypted);
    encrypted.extend_from_slice(&mac);
    encrypted
}

pub fn kerberos_decrypt(key: &[u8], data: &[u8]) -> Result<Vec<u8>, String> {
    if data.len() < 0x10 {
        return Err("Kerberos buffer too short".to_string());
    }
    let split = data.len() - 0x10;
    let encrypted = &data[..split];
    let mac = &data[split..];
    let expected = hmac_md5(key, encrypted);
    if !constant_time_eq(mac, &expected) {
        return Err("Invalid Kerberos HMAC-MD5 checksum".to_string());
    }
    Ok(rc4(key, encrypted))
}

pub fn derive_kerberos_key_new(password: &[u8], pid: u64) -> [u8; 16] {
    let key = md5(password);
    let mut buf = [0u8; 24];
    buf[..16].copy_from_slice(&key);
    buf[16..24].copy_from_slice(&pid.to_le_bytes());
    md5(&buf)
}

pub fn build_client_ticket(
    source_key: &[u8],
    server_key: &[u8],
    source_pid: u64,
    target_pid: u64,
    session_key_opt: Option<[u8; 32]>,
    ticket_key_opt: Option<[u8; 16]>,
    timestamp_opt: Option<u64>,
) -> (Vec<u8>, [u8; 32]) {
    let session_key = session_key_opt.unwrap_or_else(|| {
        let mut sk = [0u8; 32];
        random_bytes(&mut sk);
        sk
    });
    let ticket_key = ticket_key_opt.unwrap_or_else(|| {
        let mut tk = [0u8; 16];
        random_bytes(&mut tk);
        tk
    });
    let timestamp = timestamp_opt.unwrap_or_else(nex_datetime_now);

    let mut server_plain = StreamOut::new();
    server_plain.datetime(timestamp).pid(source_pid).raw(&session_key);

    let mut key_concat = Vec::with_capacity(server_key.len() + ticket_key.len());
    key_concat.extend_from_slice(server_key);
    key_concat.extend_from_slice(&ticket_key);
    let final_server_key = md5(&key_concat);
    let server_encrypted = kerberos_encrypt(&final_server_key, server_plain.data());

    let mut internal = StreamOut::new();
    internal.buffer(&ticket_key).buffer(&server_encrypted);

    let mut client_plain = StreamOut::new();
    client_plain
        .raw(&session_key)
        .pid(target_pid)
        .buffer(internal.data());

    (kerberos_encrypt(source_key, client_plain.data()), session_key)
}
