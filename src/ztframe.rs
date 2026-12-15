//! ztframe.rs — Rust-portable skeleton of the ZT-WIRE binary frame (issue #19,
//! audit 7.12 R6). Mirrors include/ztframe.h 1:1. No crates, no registries:
//! vendor this single file into your project (delivery law, issue #16).
//!
//! Frame grammar: stream := frame*; frame := tag body; all integers big-endian;
//! every tag fixes its body size (self-delimiting). Canonical form is enforced
//! by `frame_put` AND `ZtReader::next`: one value — one byte image
//! (non-malleable).
//!
//! Build & test without any package manager:
//!   rustc --edition 2021 --test ztframe.rs -o /tmp/ztframe_test && /tmp/ztframe_test

#![forbid(unsafe_code)]

pub mod tag {
    pub const FLOAT64: u8 = 0x01;
    pub const POS_ZERO: u8 = 0x02;
    pub const NEG_ZERO: u8 = 0x03;
    pub const POS_INF: u8 = 0x04;
    pub const NEG_INF: u8 = 0x05;
    pub const QUIET_NAN: u8 = 0x06;
    pub const SIGNAL_NAN: u8 = 0x07;
    pub const BITS: u8 = 0x08;
    pub const BOTTOM: u8 = 0x09;
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ZtValue {
    pub tag: u8,
    /// full binary64 pattern where applicable, else 0
    pub bits: u64,
    /// NaN payload where applicable, else 0
    pub payload: u64,
}

/// Encode one canonical frame. Returns bytes written, or 0 when the buffer is
/// too small or the (tag, bits) pair is non-canonical — the encoder refuses
/// to produce a non-canonical frame, exactly like the C side.
pub fn frame_put(buf: &mut [u8], t: u8, bits: u64) -> usize {
    let n: usize = match t {
        tag::FLOAT64 => {
            if !matches!(classify(bits), Class::Normal | Class::Subnormal) {
                return 0;
            }
            8
        }
        tag::POS_ZERO | tag::NEG_ZERO | tag::POS_INF | tag::NEG_INF | tag::BOTTOM => 0,
        tag::QUIET_NAN => 7,
        tag::SIGNAL_NAN => {
            if nan_payload(bits) == 0 {
                return 0; // zero payload is +Inf bits: non-canonical
            }
            7
        }
        tag::BITS => {
            // escape lane: signed NaN only
            if !matches!(classify(bits), Class::QNaN | Class::SNaN) || (bits >> 63) == 0 {
                return 0;
            }
            8
        }
        _ => return 0,
    };
    if buf.len() < 1 + n {
        return 0;
    }
    buf[0] = t;
    match t {
        tag::QUIET_NAN | tag::SIGNAL_NAN => {
            // 7-byte body: payload, big-endian, low 56 bits of the payload field
            let p = nan_payload(bits);
            buf[1..8].copy_from_slice(&p.to_be_bytes()[1..8]);
        }
        tag::FLOAT64 | tag::BITS => {
            buf[1..9].copy_from_slice(&bits.to_be_bytes());
        }
        _ => {}
    }
    1 + n
}

/// Resumable cursor over a frame stream: copy the struct to freeze position.
#[derive(Debug, Clone, Copy)]
pub struct ZtReader<'a> {
    p: usize,
    buf: &'a [u8],
}

impl<'a> ZtReader<'a> {
    pub fn new(buf: &'a [u8]) -> Self {
        ZtReader { p: 0, buf }
    }

    /// Decode the next frame. `Ok(Some(v))` on success, `Ok(None)` on end of
    /// stream, `Err(())` on malformed input — never panics on garbage.
    pub fn next(&mut self) -> Result<Option<ZtValue>, ()> {
        if self.p >= self.buf.len() {
            return Ok(None);
        }
        let t = self.buf[self.p];
        let body: usize = match t {
            tag::FLOAT64 => 8,
            tag::POS_ZERO | tag::NEG_ZERO | tag::POS_INF | tag::NEG_INF | tag::BOTTOM => 0,
            tag::QUIET_NAN | tag::SIGNAL_NAN => 7,
            tag::BITS => 8,
            _ => return Err(()),
        };
        if self.p + 1 + body > self.buf.len() {
            return Err(());
        }
        let chunk = &self.buf[self.p + 1..self.p + 1 + body];
        let mut bits: u64 = 0;
        let mut payload: u64 = 0;
        match body {
            8 => {
                let mut b8 = [0u8; 8];
                b8.copy_from_slice(chunk);
                bits = u64::from_be_bytes(b8);
            }
            7 => {
                let mut b8 = [0u8; 8];
                b8[1..8].copy_from_slice(chunk);
                payload = u64::from_be_bytes(b8);
            }
            _ => {}
        }
        // canonical checks on decode (mirror of frame_put)
        match t {
            tag::FLOAT64 if !matches!(classify(bits), Class::Normal | Class::Subnormal) => {
                return Err(())
            }
            // payload is 51 bits: the 4 spare bits and the quiet bit must be 0
            tag::QUIET_NAN | tag::SIGNAL_NAN if payload >> 51 != 0 => return Err(()),
            tag::SIGNAL_NAN if payload == 0 => return Err(()),
            tag::BITS
                if !matches!(classify(bits), Class::QNaN | Class::SNaN) || (bits >> 63) == 0 =>
            {
                return Err(())
            }
            _ => {}
        }
        self.p += 1 + body;
        Ok(Some(ZtValue { tag: t, bits, payload }))
    }
}

/// Whole-buffer canonical check.
pub fn frame_canonical(buf: &[u8]) -> bool {
    let mut r = ZtReader::new(buf);
    loop {
        match r.next() {
            Ok(Some(_)) => continue,
            Ok(None) => return true,
            Err(()) => return false,
        }
    }
}

/// Tag for a raw binary64 pattern under canonical rules (BOTTOM on no match;
/// specials never map to BOTTOM in practice — see classify).
pub fn tag_for_bits(bits: u64) -> u8 {
    match classify(bits) {
        Class::PosZero => tag::POS_ZERO,
        Class::NegZero => tag::NEG_ZERO,
        Class::PosInf => tag::POS_INF,
        Class::NegInf => tag::NEG_INF,
        Class::QNaN => tag::QUIET_NAN,
        Class::SNaN => tag::SIGNAL_NAN,
        Class::Normal | Class::Subnormal => tag::FLOAT64,
    }
}

// ---------- classification (mirrors zt-core; payload = low 51 bits) ----------

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Class {
    PosZero,
    NegZero,
    PosInf,
    NegInf,
    QNaN,
    SNaN,
    Subnormal,
    Normal,
}

pub fn classify(b: u64) -> Class {
    let exp = (b >> 52) & 0x7FF;
    let mant = b & 0x000F_FFFF_FFFF_FFFF;
    match exp {
        0x7FF => match mant {
            0 => {
                if (b >> 63) == 1 {
                    Class::NegInf
                } else {
                    Class::PosInf
                }
            }
            m => {
                if (m >> 51) & 1 == 1 {
                    Class::QNaN
                } else {
                    Class::SNaN
                }
            }
        },
        0 => match mant {
            0 => {
                if (b >> 63) == 1 {
                    Class::NegZero
                } else {
                    Class::PosZero
                }
            }
            _ => Class::Subnormal,
        },
        _ => Class::Normal,
    }
}

pub fn nan_payload(b: u64) -> u64 {
    b & 0x0007_FFFF_FFFF_FFFF
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn roundtrip_all_tags() {
        let cases: Vec<(u8, u64)> = vec![
            (tag::FLOAT64, 0x3FF0_0000_0000_0000), // 1.0
            (tag::FLOAT64, 0x0000_0000_0000_0001), // submin
            (tag::POS_ZERO, 0),
            (tag::NEG_ZERO, 0x8000_0000_0000_0000),
            (tag::POS_INF, 0x7FF0_0000_0000_0000),
            (tag::NEG_INF, 0xFFF0_0000_0000_0000),
            (tag::QUIET_NAN, 0x7FF8_0000_0000_0000),
            (tag::QUIET_NAN, 0x7FF8_0000_0000_0042), // payload 0x42
            (tag::SIGNAL_NAN, 0x7FF0_0000_0000_0001),
            (tag::BITS, 0xFFF8_0000_0000_0000), // signed qNaN escape
            (tag::BOTTOM, 0),
        ];
        let mut buf = [0u8; 1024];
        let mut stream = Vec::new();
        for (t, b) in &cases {
            let n = frame_put(&mut buf, *t, *b);
            assert!(n > 0, "put refused canonical ({t:02x}, {b:016x})");
            stream.extend_from_slice(&buf[..n]);
        }
        assert!(frame_canonical(&stream));
        let mut r = ZtReader::new(&stream);
        for (t, b) in &cases {
            let v = r.next().unwrap().expect("stream ended early");
            assert_eq!(v.tag, *t);
            if *t == tag::QUIET_NAN || *t == tag::SIGNAL_NAN {
                assert_eq!(v.payload, nan_payload(*b));
            } else if *t == tag::FLOAT64 || *t == tag::BITS {
                assert_eq!(v.bits, *b);
            }
        }
        assert!(r.next().unwrap().is_none());
    }

    #[test]
    fn refuses_non_canonical() {
        let mut buf = [0u8; 16];
        assert_eq!(
            frame_put(&mut buf, tag::FLOAT64, 0x7FF0_0000_0000_0000),
            0
        ); // Inf in FLOAT64
        assert_eq!(
            frame_put(&mut buf, tag::SIGNAL_NAN, 0x7FF0_0000_0000_0000),
            0
        ); // zero payload
        assert_eq!(frame_put(&mut buf, tag::BITS, 0x3FF0_0000_0000_0000), 0); // normal in BITS
        assert_eq!(frame_put(&mut buf, tag::BITS, 0x7FF8_0000_0000_0000), 0); // unsigned NaN
        assert_eq!(frame_put(&mut buf, 0x0A, 0), 0); // unknown tag
    }

    #[test]
    fn malformed_never_panics() {
        let mut buf = [0u8; 64];
        let n = frame_put(&mut buf, tag::FLOAT64, 1);
        assert_eq!(n, 9);
        // truncated body
        let mut r = ZtReader::new(&buf[..5]);
        assert!(r.next().is_err());
        // junk tags
        for t in [0u8, 0x0A, 0xFF, 0x7F] {
            let junk = [t, 0, 0, 0, 0, 0, 0, 0, 0];
            let mut r = ZtReader::new(&junk);
            let _ = r.next();
        }
    }

    #[test]
    fn refuses_wide_nan_payload() {
        // payload is 51 bits: quiet bit or spare bits in the 7-byte body are not canonical
        assert!(!frame_canonical(&[tag::QUIET_NAN, 0x08, 0, 0, 0, 0, 0, 0]));
        assert!(!frame_canonical(&[tag::SIGNAL_NAN, 0x08, 0, 0, 0, 0, 0, 1]));
        assert!(!frame_canonical(&[tag::SIGNAL_NAN, 0xF0, 0, 0, 0, 0, 0, 0]));
        assert!(frame_canonical(&[tag::QUIET_NAN, 0x07, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF]));
    }

    #[test]
    fn tag_for_bits_matches_classes() {
        assert_eq!(tag_for_bits(0x8000_0000_0000_0000), tag::NEG_ZERO);
        assert_eq!(tag_for_bits(0x7FF0_0000_0000_0001), tag::SIGNAL_NAN);
        assert_eq!(tag_for_bits(0x0000_0000_0000_0001), tag::FLOAT64); // subnormal
    }
}
