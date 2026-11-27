use std::ffi::c_void;
use std::sync::Arc;
use std::sync::atomic::AtomicU32;

use rodio::Source;
use vst3::ComWrapper;
use vst3::Steinberg::IBStreamTrait;

use crate::audio::{InstrumentPlugin, ParamKind};

use super::host_impl::MemoryStream;
use super::util::{bytes_to_tuid, str_to_utf16_buf, tuid_to_bytes, utf16_to_string};
use super::{Vst3Module, Vst3Plugin, find_wavetable_plugin, scan_plugins};

#[test]
fn utf16_and_tuid_roundtrip() {
    let mut buf = [0_u16; 16];
    str_to_utf16_buf("Enableaton", &mut buf);
    assert_eq!(utf16_to_string(&buf), "Enableaton");

    let bytes = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16];
    let tuid = bytes_to_tuid(bytes);
    assert_eq!(tuid_to_bytes(tuid), bytes);
}

#[test]
fn memory_stream_read_write_seek() {
    let stream = ComWrapper::new(MemoryStream::new());
    let mut data = [0x11_u8, 0x22, 0x33, 0x44];
    let mut written = 0_i32;
    unsafe {
        let s = stream.as_com_ref::<vst3::Steinberg::IBStream>().unwrap();
        assert_eq!(
            s.write(data.as_mut_ptr().cast::<c_void>(), 4, &mut written),
            vst3::Steinberg::kResultOk
        );
        assert_eq!(written, 4);

        let mut pos = 0_i64;
        assert_eq!(s.seek(0, 0, &mut pos), vst3::Steinberg::kResultOk);
        assert_eq!(pos, 0);

        let mut out = [0_u8; 4];
        let mut read = 0_i32;
        assert_eq!(
            s.read(out.as_mut_ptr().cast::<c_void>(), 4, &mut read),
            vst3::Steinberg::kResultOk
        );
        assert_eq!(read, 4);
        assert_eq!(out, [0x11, 0x22, 0x33, 0x44]);
    }
}

#[test]
fn wavetable_vst3_loads_and_renders_audio() {
    let desc = find_wavetable_plugin().expect("enableton_wavetable dylib should be built");
    assert_eq!(desc.name, "Enableton Wavetable");
    assert!(desc.is_instrument);

    let all = scan_plugins();
    assert!(all.iter().any(|p| p.class_id == desc.class_id));

    let module = Vst3Module::load(&desc.path).expect("module load should succeed");
    let classes = module.enumerate_classes(&desc.path);
    assert_eq!(classes.len(), 1);

    let plugin = Vst3Plugin::from_module(module, &desc, "WT", 0x112233)
        .expect("Vst3Plugin instantiation should succeed");

    let params = plugin.params();
    assert_eq!(params.len(), 12);
    let names: Vec<&str> = params.iter().map(|p| p.name.as_str()).collect();
    assert_eq!(
        names,
        [
            "WAVE", "ATK", "DEC", "SUS", "REL", "LEN", "VOL", "DEST", "RATE", "DEPTH", "DETUNE",
            "CUT"
        ]
    );
    assert_eq!(params[0].group, "OSC");
    assert_eq!(params[1].group, "ENVELOPE");
    assert_eq!(params[7].group, "LFO");
    assert_eq!(params[11].group, "FILTER");

    match &params[0].kind {
        ParamKind::Choice(labels) => assert_eq!(labels, &["SIN", "SAW", "SQR", "TRI"]),
        other => panic!("expected Choice for WAVE, got {other:?}"),
    }
    match &params[7].kind {
        ParamKind::Choice(labels) => assert_eq!(labels, &["OFF", "PITCH", "AMP"]),
        other => panic!("expected Choice for DEST, got {other:?}"),
    }

    assert!(plugin.set_param_by_name("WAVE", 2.0));
    assert!((plugin.get_param(0) - 2.0).abs() < 0.01);
    assert_eq!(plugin.format_param(0, 2.0), "SQR");

    assert!(plugin.set_param_by_name("ATK", 0.001));
    assert!(plugin.set_param_by_name("REL", 0.02));
    assert!(plugin.set_param_by_name("VOL", 0.8));

    // Wavetable plugin provides no custom native GUI so Enableaton renders it in GPUI.
    assert!(plugin.create_editor_view().is_none());

    let master = Arc::new(AtomicU32::new(1.0_f32.to_bits()));
    let mut source = plugin
        .take_audio_source(master)
        .expect("first take_audio_source should return Some");
    assert_eq!(source.channels().get(), 2);
    assert_eq!(source.sample_rate().get(), 44100);

    // Trigger A4 for 0.05s and verify non-zero stereo output.
    plugin.trigger_note(69, Some(0.05), 1.0);
    let samples: Vec<f32> = source.by_ref().take(4096).collect();
    let peak = samples.iter().copied().fold(0.0_f32, |a, b| a.max(b.abs()));
    assert!(peak > 0.01, "expected non-silent audio, got peak {peak}");
    assert!(
        peak <= 1.0,
        "expected clipped/bounded audio, got peak {peak}"
    );

    // Silence after all_notes_off + release tail drains.
    plugin.all_notes_off();
    let _drain: Vec<f32> = source.by_ref().take(4096).collect();
    let tail: Vec<f32> = source.take(512).collect();
    let tail_peak = tail.iter().copied().fold(0.0_f32, |a, b| a.max(b.abs()));
    assert!(
        tail_peak < 1e-4,
        "expected silence after release, got {tail_peak}"
    );
}
