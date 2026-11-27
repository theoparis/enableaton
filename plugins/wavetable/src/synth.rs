use std::f64::consts::PI;
use std::sync::atomic::{AtomicU32, Ordering};

pub const N_PARAMS: usize = 12;
const WAVETABLE_SIZE: usize = 2048;
const N_SHAPES: usize = 4;
const MAX_VOICES: usize = 32;

pub const P_SHAPE: usize = 0;
pub const P_ATTACK: usize = 1;
pub const P_DECAY: usize = 2;
pub const P_SUSTAIN: usize = 3;
pub const P_RELEASE: usize = 4;
pub const P_AMP: usize = 6;
pub const P_LFO_TARGET: usize = 7;
pub const P_LFO_RATE: usize = 8;
pub const P_LFO_DEPTH: usize = 9;
pub const P_DETUNE: usize = 10;
pub const P_CUTOFF: usize = 11;

pub const UNIT_ROOT: i32 = 0;
pub const UNIT_OSC: i32 = 1;
pub const UNIT_ENV: i32 = 2;
pub const UNIT_LFO: i32 = 3;
pub const UNIT_FILTER: i32 = 4;

pub struct UnitDef {
    pub id: i32,
    pub parent_id: i32,
    pub name: &'static str,
}

pub const UNITS: [UnitDef; 5] = [
    UnitDef {
        id: UNIT_ROOT,
        parent_id: -1,
        name: "Root",
    },
    UnitDef {
        id: UNIT_OSC,
        parent_id: UNIT_ROOT,
        name: "OSC",
    },
    UnitDef {
        id: UNIT_ENV,
        parent_id: UNIT_ROOT,
        name: "ENVELOPE",
    },
    UnitDef {
        id: UNIT_LFO,
        parent_id: UNIT_ROOT,
        name: "LFO",
    },
    UnitDef {
        id: UNIT_FILTER,
        parent_id: UNIT_ROOT,
        name: "FILTER",
    },
];

pub struct ParamDef {
    pub title: &'static str,
    pub short_title: &'static str,
    pub units: &'static str,
    pub min: f64,
    pub max: f64,
    pub default_plain: f64,
    pub step_count: i32,
    pub choices: &'static [&'static str],
    pub unit_id: i32,
}

const SHAPE_NAMES: &[&str] = &["SIN", "SAW", "SQR", "TRI"];
const LFO_TARGETS: &[&str] = &["OFF", "PITCH", "AMP"];

pub const PARAMS: [ParamDef; N_PARAMS] = [
    ParamDef {
        title: "WAVE",
        short_title: "WAVE",
        units: "",
        min: 0.0,
        max: 3.0,
        default_plain: 1.0,
        step_count: 3,
        choices: SHAPE_NAMES,
        unit_id: UNIT_OSC,
    },
    ParamDef {
        title: "ATK",
        short_title: "ATK",
        units: "s",
        min: 0.001,
        max: 1.0,
        default_plain: 0.01,
        step_count: 0,
        choices: &[],
        unit_id: UNIT_ENV,
    },
    ParamDef {
        title: "DEC",
        short_title: "DEC",
        units: "s",
        min: 0.001,
        max: 1.0,
        default_plain: 0.1,
        step_count: 0,
        choices: &[],
        unit_id: UNIT_ENV,
    },
    ParamDef {
        title: "SUS",
        short_title: "SUS",
        units: "",
        min: 0.0,
        max: 1.0,
        default_plain: 0.7,
        step_count: 0,
        choices: &[],
        unit_id: UNIT_ENV,
    },
    ParamDef {
        title: "REL",
        short_title: "REL",
        units: "s",
        min: 0.01,
        max: 2.0,
        default_plain: 0.3,
        step_count: 0,
        choices: &[],
        unit_id: UNIT_ENV,
    },
    ParamDef {
        title: "LEN",
        short_title: "LEN",
        units: "s",
        min: 0.05,
        max: 2.0,
        default_plain: 0.5,
        step_count: 0,
        choices: &[],
        unit_id: UNIT_OSC,
    },
    ParamDef {
        title: "VOL",
        short_title: "VOL",
        units: "",
        min: 0.0,
        max: 1.0,
        default_plain: 0.5,
        step_count: 0,
        choices: &[],
        unit_id: UNIT_OSC,
    },
    ParamDef {
        title: "DEST",
        short_title: "DEST",
        units: "",
        min: 0.0,
        max: 2.0,
        default_plain: 0.0,
        step_count: 2,
        choices: LFO_TARGETS,
        unit_id: UNIT_LFO,
    },
    ParamDef {
        title: "RATE",
        short_title: "RATE",
        units: "Hz",
        min: 0.1,
        max: 20.0,
        default_plain: 5.0,
        step_count: 0,
        choices: &[],
        unit_id: UNIT_LFO,
    },
    ParamDef {
        title: "DEPTH",
        short_title: "DEPTH",
        units: "",
        min: 0.0,
        max: 1.0,
        default_plain: 0.3,
        step_count: 0,
        choices: &[],
        unit_id: UNIT_LFO,
    },
    ParamDef {
        title: "DETUNE",
        short_title: "DETUNE",
        units: "ct",
        min: 0.0,
        max: 50.0,
        default_plain: 0.0,
        step_count: 0,
        choices: &[],
        unit_id: UNIT_OSC,
    },
    ParamDef {
        title: "CUT",
        short_title: "CUT",
        units: "Hz",
        min: 100.0,
        max: 12000.0,
        default_plain: 12000.0,
        step_count: 0,
        choices: &[],
        unit_id: UNIT_FILTER,
    },
];

pub fn norm_to_plain(idx: usize, norm: f64) -> f64 {
    let p = &PARAMS[idx];
    let n = norm.clamp(0.0, 1.0);
    if p.step_count > 0 {
        (n * p.step_count as f64).round().clamp(p.min, p.max)
    } else {
        p.min + n * (p.max - p.min)
    }
}

pub fn plain_to_norm(idx: usize, plain: f64) -> f64 {
    let p = &PARAMS[idx];
    let span = p.max - p.min;
    if span <= 0.0 {
        0.0
    } else {
        ((plain - p.min) / span).clamp(0.0, 1.0)
    }
}

pub fn format_value(idx: usize, norm: f64) -> String {
    let p = &PARAMS[idx];
    let plain = norm_to_plain(idx, norm);
    if !p.choices.is_empty() {
        let c = (plain.round() as usize).min(p.choices.len() - 1);
        p.choices[c].to_string()
    } else {
        format!("{plain:.2}")
    }
}

pub fn parse_value(idx: usize, text: &str) -> Option<f64> {
    let p = &PARAMS[idx];
    let trimmed = text.trim();
    if !p.choices.is_empty() {
        for (i, &label) in p.choices.iter().enumerate() {
            if trimmed.eq_ignore_ascii_case(label) {
                return Some(plain_to_norm(idx, i as f64));
            }
        }
    }
    let num_str = trimmed.strip_suffix(p.units).unwrap_or(trimmed).trim();
    let val: f64 = num_str.parse().ok()?;
    Some(plain_to_norm(idx, val))
}

pub struct ParamStore {
    values: [AtomicU32; N_PARAMS],
}

impl ParamStore {
    pub fn new() -> Self {
        let values = std::array::from_fn(|i| {
            let norm = plain_to_norm(i, PARAMS[i].default_plain) as f32;
            AtomicU32::new(norm.to_bits())
        });
        Self { values }
    }

    pub fn get_norm(&self, idx: usize) -> f64 {
        f32::from_bits(self.values[idx].load(Ordering::Relaxed)) as f64
    }

    pub fn set_norm(&self, idx: usize, norm: f64) {
        let n = norm.clamp(0.0, 1.0) as f32;
        self.values[idx].store(n.to_bits(), Ordering::Relaxed);
    }

    pub fn get_plain(&self, idx: usize) -> f32 {
        norm_to_plain(idx, self.get_norm(idx)) as f32
    }

    pub fn snapshot_norm(&self) -> [f64; N_PARAMS] {
        std::array::from_fn(|i| self.get_norm(i))
    }

    pub fn restore_norm(&self, norms: &[f64; N_PARAMS]) {
        for (i, &n) in norms.iter().enumerate() {
            self.set_norm(i, n);
        }
    }
}

#[derive(Clone, Copy)]
enum WaveShape {
    Sine,
    Saw,
    Square,
    Triangle,
}

#[derive(Clone, Copy)]
struct Voice {
    active: bool,
    pitch: i16,
    note_id: i32,
    velocity: f32,
    phase_a: f64,
    phase_b: f64,
    lp_state: f32,
    sample_age: u64,
    release_sample: Option<u64>,
    release_level: f32,
    freq: f64,
}

impl Default for Voice {
    fn default() -> Self {
        Self {
            active: false,
            pitch: 0,
            note_id: -1,
            velocity: 1.0,
            phase_a: 0.0,
            phase_b: 0.37,
            lp_state: 0.0,
            sample_age: 0,
            release_sample: None,
            release_level: 0.0,
            freq: 440.0,
        }
    }
}

pub struct WavetableEngine {
    tables: [Vec<f32>; N_SHAPES],
    voices: [Voice; MAX_VOICES],
    sample_rate: f64,
}

impl WavetableEngine {
    pub fn new() -> Self {
        let tables = [
            Self::build_table(WaveShape::Sine),
            Self::build_table(WaveShape::Saw),
            Self::build_table(WaveShape::Square),
            Self::build_table(WaveShape::Triangle),
        ];
        Self {
            tables,
            voices: [Voice::default(); MAX_VOICES],
            sample_rate: 44100.0,
        }
    }

    pub fn set_sample_rate(&mut self, sr: f64) {
        if sr > 0.0 {
            self.sample_rate = sr;
        }
    }

    pub fn reset(&mut self) {
        for v in &mut self.voices {
            v.active = false;
        }
    }

    pub fn note_on(&mut self, pitch: i16, velocity: f32, note_id: i32) {
        let slot = self
            .voices
            .iter()
            .position(|v| !v.active)
            .unwrap_or_else(|| {
                // Steal the oldest voice if all slots are busy.
                self.voices
                    .iter()
                    .enumerate()
                    .max_by_key(|(_, v)| v.sample_age)
                    .map(|(i, _)| i)
                    .unwrap_or(0)
            });

        let freq = 440.0 * 2.0_f64.powf((pitch as f64 - 69.0) / 12.0);
        self.voices[slot] = Voice {
            active: true,
            pitch,
            note_id,
            velocity: velocity.clamp(0.0, 1.0),
            phase_a: 0.0,
            phase_b: 0.37,
            lp_state: 0.0,
            sample_age: 0,
            release_sample: None,
            release_level: 0.0,
            freq,
        };
    }

    pub fn note_off(&mut self, pitch: i16, note_id: i32, params: &ParamStore) {
        let attack = params.get_plain(P_ATTACK).max(0.0001);
        let decay = params.get_plain(P_DECAY).max(0.0001);
        let sustain = params.get_plain(P_SUSTAIN);
        let sr = self.sample_rate as f32;

        for v in &mut self.voices {
            if !v.active || v.release_sample.is_some() {
                continue;
            }
            let matched = if note_id >= 0 && v.note_id >= 0 {
                v.note_id == note_id
            } else {
                v.pitch == pitch
            };
            if matched {
                let t = v.sample_age as f32 / sr;
                v.release_level = gate_level(t, attack, decay, sustain);
                v.release_sample = Some(v.sample_age);
                if note_id >= 0 {
                    break;
                }
            }
        }
    }

    pub fn has_active_voices(&self) -> bool {
        self.voices.iter().any(|v| v.active)
    }

    pub fn render_sample(&mut self, params: &ParamStore) -> f32 {
        let shape_idx = (params.get_plain(P_SHAPE).round() as usize).min(N_SHAPES - 1);
        let attack = params.get_plain(P_ATTACK).max(0.0001);
        let decay = params.get_plain(P_DECAY).max(0.0001);
        let sustain = params.get_plain(P_SUSTAIN);
        let release = params.get_plain(P_RELEASE).max(0.001);
        let amplitude = params.get_plain(P_AMP);
        let lfo_target = params.get_plain(P_LFO_TARGET).round() as u8;
        let lfo_rate = params.get_plain(P_LFO_RATE);
        let lfo_depth = params.get_plain(P_LFO_DEPTH);
        let detune = params.get_plain(P_DETUNE) as f64;
        let cutoff = params.get_plain(P_CUTOFF) as f64;

        let sr = self.sample_rate;
        let sr_f32 = sr as f32;
        let half_spread = 2.0_f64.powf(detune / 2.0 / 1200.0);
        let lp_alpha = (1.0 - (-2.0 * PI * cutoff / sr).exp()) as f32;
        let table = &self.tables[shape_idx];

        let mut sum = 0.0_f32;
        for v in &mut self.voices {
            if !v.active {
                continue;
            }

            let t = v.sample_age as f32 / sr_f32;
            let env = match v.release_sample {
                None => gate_level(t, attack, decay, sustain),
                Some(rel_start) => {
                    let rel_t = v.sample_age.saturating_sub(rel_start) as f32 / sr_f32;
                    if rel_t >= release {
                        v.active = false;
                        continue;
                    }
                    v.release_level * (1.0 - (rel_t / release).min(1.0))
                }
            };

            let raw = 0.5 * (read_table(table, v.phase_a) + read_table(table, v.phase_b));
            v.lp_state += lp_alpha * (raw - v.lp_state);

            let lfo = (2.0 * PI * lfo_rate as f64 * t as f64).sin();
            let amp_mod = if lfo_target == 2 {
                1.0 - lfo_depth * 0.5 * (1.0 + lfo as f32)
            } else {
                1.0
            };

            sum += v.lp_state * env * amplitude * v.velocity * amp_mod;

            let pitch_mod = if lfo_target == 1 {
                2.0_f64.powf(lfo * lfo_depth as f64 / 12.0)
            } else {
                1.0
            };
            let phase_inc = v.freq / sr;
            v.phase_a += phase_inc * half_spread * pitch_mod;
            v.phase_b += phase_inc / half_spread * pitch_mod;
            v.sample_age += 1;
        }

        sum.clamp(-1.0, 1.0)
    }

    fn build_table(shape: WaveShape) -> Vec<f32> {
        (0..WAVETABLE_SIZE)
            .map(|i| {
                let p = i as f64 / WAVETABLE_SIZE as f64;
                match shape {
                    WaveShape::Sine => (2.0 * PI * p).sin() as f32,
                    WaveShape::Saw => (2.0 * p - 1.0) as f32,
                    WaveShape::Square => {
                        if p < 0.5 {
                            1.0
                        } else {
                            -1.0
                        }
                    }
                    WaveShape::Triangle => {
                        let t = p * 2.0;
                        if t < 1.0 {
                            (2.0 * t - 1.0) as f32
                        } else {
                            (3.0 - 2.0 * t) as f32
                        }
                    }
                }
            })
            .collect()
    }
}

fn gate_level(t: f32, attack: f32, decay: f32, sustain: f32) -> f32 {
    if t < attack {
        t / attack
    } else if t < attack + decay {
        let dt = (t - attack) / decay;
        1.0 - dt * (1.0 - sustain)
    } else {
        sustain
    }
}

fn read_table(table: &[f32], phase: f64) -> f32 {
    let n = table.len();
    let idx = phase.fract() * n as f64;
    let i0 = idx.floor() as usize % n;
    let i1 = (i0 + 1) % n;
    let frac = (idx - idx.floor()) as f32;
    table[i0] * (1.0 - frac) + table[i1] * frac
}
