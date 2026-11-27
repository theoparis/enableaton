use std::ffi::c_char;
use vst3::Steinberg::TUID;

pub fn utf16_to_string(buf: &[u16]) -> String {
    let len = buf.iter().position(|&c| c == 0).unwrap_or(buf.len());
    String::from_utf16_lossy(&buf[..len])
}

pub fn str_to_utf16_buf(s: &str, buf: &mut [u16]) {
    buf.fill(0);
    let max = buf.len().saturating_sub(1);
    for (dst, ch) in buf.iter_mut().take(max).zip(s.encode_utf16()) {
        *dst = ch;
    }
}

pub fn cstr_to_string(buf: &[c_char]) -> String {
    let bytes: Vec<u8> = buf
        .iter()
        .take_while(|&&b| b != 0)
        .map(|&b| b as u8)
        .collect();
    String::from_utf8_lossy(&bytes).into_owned()
}

pub fn tuid_to_bytes(tuid: TUID) -> [u8; 16] {
    tuid.map(|b| b as u8)
}

pub fn bytes_to_tuid(bytes: [u8; 16]) -> TUID {
    bytes.map(|b| b as c_char)
}
