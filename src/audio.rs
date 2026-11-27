use std::f64::consts::PI;
use std::sync::Arc;
use std::sync::atomic::{AtomicU32, Ordering};
use std::time::Duration;

use rodio::MixerDeviceSink;
use rodio::cpal::BufferSize;
use rodio::source::Source;
use rodio::{DeviceSinkBuilder, mixer::Mixer};

// ── Sample types (percussion only) ───────────────────────────────────────────

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum SampleType {
    Kick,
    Snare,
    HiHat,
    OpenHat,
    Clap,
}

impl SampleType {
    pub fn short_label(self) -> &'static str {
        match self {
            SampleType::Kick => "BD",
            SampleType::Snare => "SD",
            SampleType::HiHat => "HH",
            SampleType::OpenHat => "OH",
            SampleType::Clap => "CP",
        }
    }

    pub fn badge_color(self) -> u32 {
        0x1e3550
    }

    pub fn all() -> &'static [SampleType] {
        &[
            SampleType::Kick,
            SampleType::Snare,
            SampleType::HiHat,
            SampleType::OpenHat,
            SampleType::Clap,
        ]
    }

    /// Next sample in the built-in bank (wraps around). Used for pad sample selection.
    pub fn next(self) -> SampleType {
        let all = Self::all();
        let idx = all.iter().position(|s| *s == self).unwrap_or(0);
        all[(idx + 1) % all.len()]
    }
}

// ── Instrument plugin trait ───────────────────────────────────────────────────

/// How a parameter is displayed and edited in the device panel.
#[derive(Clone, Debug)]
pub enum ParamKind {
    /// Continuous value dragged vertically; shown with the given unit suffix.
    Float(String),
    /// One of a fixed set of labelled choices; the value is the choice index.
    Choice(Vec<String>),
}

#[derive(Clone, Debug)]
pub struct ParamSpec {
    pub name: String,
    pub min: f32,
    pub max: f32,
    pub kind: ParamKind,
    /// Section header the param is grouped under in the device panel.
    pub group: String,
}

pub trait InstrumentPlugin: Send + Sync {
    fn short_label(&self) -> &str;
    fn badge_color(&self) -> u32;
    fn plugin_name(&self) -> &str {
        self.short_label()
    }
    /// Trigger one note at `midi_pitch` (A4 = 69 = 440 Hz). `hold_secs` is
    /// how long the key is held before release begins; `None` falls back to
    /// the plugin's own default (previews).
    fn trigger_note(&self, _midi_pitch: u8, _hold_secs: Option<f32>, _gain: f32) {}
    /// Silence all active notes immediately (e.g. on transport stop).
    fn all_notes_off(&self) {}
    /// Update track mixer gain and stereo pan (`-1.0..=1.0`).
    fn set_mix(&self, _gain: f32, _pan: f32) {}
    /// Take the continuous audio stream for this plugin once to attach it to the mixer.
    fn take_audio_source(
        &self,
        _master_vol: Arc<AtomicU32>,
    ) -> Option<Box<dyn Source<Item = f32> + Send>> {
        None
    }
    /// Editable parameters, if any. Indices are stable and shared with
    /// `get_param` / `set_param`.
    fn params(&self) -> &[ParamSpec] {
        &[]
    }
    fn get_param(&self, _idx: usize) -> f32 {
        0.0
    }
    fn set_param(&self, _idx: usize, _val: f32) {}
    /// Format a parameter value for display in the device panel.
    fn format_param(&self, idx: usize, val: f32) -> String {
        if let Some(spec) = self.params().get(idx)
            && let ParamKind::Float(unit) = &spec.kind
        {
            return format!("{val:.2}{unit}");
        }
        format!("{val:.2}")
    }
    /// Access the underlying VST3 instance if this plugin is a hosted VST3.
    fn as_vst3(&self) -> Option<&crate::vst3::Vst3Plugin> {
        None
    }
}

/// Fallback placeholder plugin if a VST3 binary cannot be loaded.
pub struct NullPlugin {
    label: String,
    color: u32,
}

impl NullPlugin {
    pub fn new(label: impl Into<String>, color: u32) -> Self {
        Self {
            label: label.into(),
            color,
        }
    }
}

impl InstrumentPlugin for NullPlugin {
    fn short_label(&self) -> &str {
        &self.label
    }

    fn badge_color(&self) -> u32 {
        self.color
    }

    fn plugin_name(&self) -> &str {
        "Unavailable"
    }
}

// ── Engine ────────────────────────────────────────────────────────────────────

pub fn init_audio() -> Result<MixerDeviceSink, rodio::DeviceSinkError> {
    if let Ok(sink) = DeviceSinkBuilder::from_default_device().and_then(|b| {
        b.with_buffer_size(BufferSize::Default)
            .open_sink_or_fallback()
    }) {
        return Ok(sink);
    }

    DeviceSinkBuilder::open_default_sink()
}

pub struct AudioEngine {
    mixer: Mixer,
    master_vol: Arc<AtomicU32>,
}

impl AudioEngine {
    /// Spin up the audio thread and return an engine backed by it.
    /// Returns `None` if no audio device is available.
    pub fn start() -> Option<Self> {
        let (tx, rx) = std::sync::mpsc::channel::<Mixer>();

        std::thread::Builder::new()
            .name("audio".into())
            .spawn(move || match init_audio() {
                Ok(mut sink) => {
                    sink.log_on_drop(false);
                    let _ = tx.send(sink.mixer().clone());
                    loop {
                        std::thread::sleep(Duration::from_secs(3600));
                    }
                }
                Err(e) => eprintln!("audio: failed to open device — {e}"),
            })
            .ok();

        rx.recv_timeout(Duration::from_secs(2))
            .ok()
            .map(|mixer| Self {
                mixer,
                master_vol: Arc::new(AtomicU32::new(f32::to_bits(1.0))),
            })
    }

    pub fn set_master_vol(&self, vol: f32) {
        self.master_vol
            .store(f32::to_bits(vol.clamp(0.0, 1.0)), Ordering::Relaxed);
    }

    pub fn trigger(&self, sample: SampleType, gain: f32) {
        let vol = f32::from_bits(self.master_vol.load(Ordering::Relaxed)) * gain;
        let src: Box<dyn Source<Item = f32> + Send> = match sample {
            SampleType::Kick => Box::new(kick().amplify(vol)),
            SampleType::Snare => Box::new(snare().amplify(vol)),
            SampleType::HiHat => Box::new(hihat_closed().amplify(vol)),
            SampleType::OpenHat => Box::new(hihat_open().amplify(vol)),
            SampleType::Clap => Box::new(clap().amplify(vol)),
        };
        self.mixer.add(src);
    }

    pub fn attach_plugin(&self, plugin: &dyn InstrumentPlugin) {
        if let Some(src) = plugin.take_audio_source(Arc::clone(&self.master_vol)) {
            self.mixer.add(src);
        }
    }

    pub fn trigger_plugin(
        &self,
        plugin: &dyn InstrumentPlugin,
        midi_pitch: Option<u8>,
        hold_secs: Option<f32>,
        gain: f32,
    ) {
        self.attach_plugin(plugin);
        let pitch = midi_pitch.unwrap_or(60);
        plugin.trigger_note(pitch, hold_secs, gain);
    }
}

// ── Synthesis primitives ──────────────────────────────────────────────────────

struct FnSource {
    sample_rate: u32,
    current: u64,
    total: u64,
    func: Box<dyn FnMut(f64) -> f32 + Send>,
}

impl FnSource {
    fn new(duration: f64, func: impl FnMut(f64) -> f32 + Send + 'static) -> Self {
        let sr = 44100u32;
        Self {
            sample_rate: sr,
            current: 0,
            total: (duration * sr as f64) as u64,
            func: Box::new(func),
        }
    }
}

impl Iterator for FnSource {
    type Item = f32;
    fn next(&mut self) -> Option<f32> {
        if self.current >= self.total {
            return None;
        }
        let t = self.current as f64 / self.sample_rate as f64;
        let s = (self.func)(t).clamp(-1.0, 1.0);
        self.current += 1;
        Some(s)
    }
}

impl Source for FnSource {
    fn current_span_len(&self) -> Option<usize> {
        None
    }
    fn channels(&self) -> std::num::NonZero<u16> {
        std::num::NonZero::new(1).unwrap()
    }
    fn sample_rate(&self) -> std::num::NonZero<u32> {
        std::num::NonZero::new(self.sample_rate).unwrap()
    }
    fn total_duration(&self) -> Option<Duration> {
        None
    }
}

// ── Percussion voices ─────────────────────────────────────────────────────────

fn kick() -> impl Source<Item = f32> + Send {
    FnSource::new(0.38, |t| {
        let pitch = 110.0 * (-t * 22.0).exp() + 42.0;
        let env = (-t * 11.0).exp();
        ((2.0 * PI * pitch * t).sin() * env * 0.9) as f32
    })
}

fn snare() -> impl Source<Item = f32> + Send {
    let mut rng = 0xdeadbeef_u64;
    FnSource::new(0.22, move |t| {
        rng = rng
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        let noise = (rng >> 33) as f64 / (1u64 << 31) as f64 - 1.0;
        let tone = (2.0 * PI * 185.0 * t).sin();
        let env_noise = (-t * 28.0).exp();
        let env_tone = (-t * 18.0).exp();
        ((noise * env_noise * 0.65 + tone * env_tone * 0.35) * 0.85) as f32
    })
}

fn hihat_closed() -> impl Source<Item = f32> + Send {
    let mut rng = 0xc0ffee_u64;
    FnSource::new(0.055, move |t| {
        rng = rng.wrapping_mul(6364136223846793005).wrapping_add(1);
        let noise = (rng >> 33) as f64 / (1u64 << 31) as f64 - 1.0;
        let env = (-t * 90.0).exp();
        (noise * env * 0.45) as f32
    })
}

fn hihat_open() -> impl Source<Item = f32> + Send {
    let mut rng = 0xface_u64;
    FnSource::new(0.35, move |t| {
        rng = rng.wrapping_mul(6364136223846793005).wrapping_add(1);
        let noise = (rng >> 33) as f64 / (1u64 << 31) as f64 - 1.0;
        let env = (-t * 12.0).exp();
        (noise * env * 0.4) as f32
    })
}

fn clap() -> impl Source<Item = f32> + Send {
    let mut rng = 0xabad1dea_u64;
    FnSource::new(0.18, move |t| {
        rng = rng
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        let noise = (rng >> 33) as f64 / (1u64 << 31) as f64 - 1.0;
        let b0 = (-((t - 0.000) * 60.0).powi(2)).exp();
        let b1 = (-((t - 0.012) * 55.0).powi(2)).exp();
        let b2 = (-((t - 0.026) * 40.0).powi(2)).exp();
        let env = (b0 + b1 * 0.7 + b2 * 0.5) * (-t * 18.0).exp();
        (noise * env * 0.75) as f32
    })
}
