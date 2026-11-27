use std::collections::HashMap;
use std::ffi::c_void;
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;

use rodio::source::Source;
use vst3::Steinberg::Vst::{
    AudioBusBuffers, AudioBusBuffers__type0, BusDirections_, Event, Event_, Event__type0,
    IAudioProcessor, IAudioProcessorTrait, IComponent, IComponentTrait, IConnectionPoint,
    IConnectionPointTrait, IEditController, IEditControllerTrait, IHostApplication, IUnitInfo,
    IUnitInfoTrait, MediaTypes_, NoteOffEvent, NoteOnEvent, ParamID, ParameterInfo, ParameterInfo_,
    ProcessContext, ProcessContext_, ProcessData, ProcessModes_, ProcessSetup, ProgramListInfo,
    SpeakerArr, String128, SymbolicSampleSizes_, UnitID, UnitInfo,
};
use vst3::Steinberg::{
    FIDString, FUnknown, IBStream, IPlugView, IPluginBaseTrait, IPluginFactoryTrait, TUID,
    kResultOk,
};
use vst3::{ComPtr, ComWrapper, Interface};

use crate::audio::{InstrumentPlugin, ParamKind, ParamSpec};

use super::host_impl::{
    HostApplication, HostComponentHandler, HostEventList, HostParameterChanges, MemoryStream,
    PendingParamChange,
};
use super::module::{PluginDescriptor, Vst3Module};
use super::util::{bytes_to_tuid, utf16_to_string};

const SAMPLE_RATE: u32 = 44100;
const BLOCK_SIZE: usize = 256;
const MEDIA_AUDIO: i32 = MediaTypes_::kAudio as i32;
const MEDIA_EVENT: i32 = MediaTypes_::kEvent as i32;
const BUS_INPUT: i32 = BusDirections_::kInput as i32;
const BUS_OUTPUT: i32 = BusDirections_::kOutput as i32;
const PROCESS_REALTIME: i32 = ProcessModes_::kRealtime as i32;
const SAMPLE_32: i32 = SymbolicSampleSizes_::kSample32 as i32;
const EV_NOTE_ON: u16 = Event_::EventTypes_::kNoteOnEvent as u16;
const EV_NOTE_OFF: u16 = Event_::EventTypes_::kNoteOffEvent as u16;
const PARAM_HIDDEN: i32 = ParameterInfo_::ParameterFlags_::kIsHidden;
const PARAM_PROGRAM_CHANGE: i32 = ParameterInfo_::ParameterFlags_::kIsProgramChange;
const EDITOR_VIEW_NAME: &std::ffi::CStr = c"editor";

enum AudioCmd {
    NoteOn { pitch: u8, hold_secs: Option<f32> },
    AllNotesOff,
}

struct ScheduledNoteOff {
    sample_at: u64,
    pitch: i16,
    note_id: i32,
}

struct ParamMeta {
    id: ParamID,
    step_count: i32,
    is_choice: bool,
}

pub struct Vst3Plugin {
    // Declare COM pointers before `_module` so they release before the shared library unloads.
    component: ComPtr<IComponent>,
    processor: ComPtr<IAudioProcessor>,
    controller: ComPtr<IEditController>,
    conn_comp: Option<ComPtr<IConnectionPoint>>,
    conn_ctrl: Option<ComPtr<IConnectionPoint>>,
    _host_app: ComWrapper<HostApplication>,
    _comp_handler: ComWrapper<HostComponentHandler>,
    _module: Arc<Vst3Module>,
    single_component: bool,
    name: String,
    short_label: String,
    color: u32,
    param_specs: Vec<ParamSpec>,
    param_meta: Vec<ParamMeta>,
    cached_norms: Arc<Vec<AtomicU32>>,
    audio_param_queue: Arc<Mutex<Vec<PendingParamChange>>>,
    ui_dirty: Arc<AtomicBool>,
    resync_params: Arc<AtomicBool>,
    programs: Vec<String>,
    program_param_idx: Option<usize>,
    cmd_queue: Arc<Mutex<Vec<AudioCmd>>>,
    stop_flag: Arc<AtomicBool>,
    process_lock: Arc<Mutex<()>>,
    audio_source: Mutex<Option<Vst3AudioSource>>,
    mix_gain: Arc<AtomicU32>,
    mix_pan: Arc<AtomicU32>,
    len_param_idx: Option<usize>,
}

impl Drop for Vst3Plugin {
    fn drop(&mut self) {
        self.stop_flag.store(true, Ordering::Release);
        let _guard = self.process_lock.lock();
        // Drop any unattached audio source before terminating the component.
        if let Ok(mut guard) = self.audio_source.lock() {
            *guard = None;
        }
        unsafe {
            self.processor.setProcessing(0);
            if let (Some(cp_comp), Some(cp_ctrl)) = (&self.conn_comp, &self.conn_ctrl) {
                cp_comp.disconnect(cp_ctrl.as_ptr());
                cp_ctrl.disconnect(cp_comp.as_ptr());
            }
            self.controller.setComponentHandler(std::ptr::null_mut());
            if !self.single_component {
                self.controller.terminate();
            }
            self.component.setActive(0);
            self.component.terminate();
        }
    }
}

impl Vst3Plugin {
    pub fn load(
        desc: &PluginDescriptor,
        short_label: impl Into<String>,
        color: u32,
    ) -> Result<Self, String> {
        let module = Vst3Module::load(&desc.path)?;
        Self::from_module(module, desc, short_label, color)
    }

    pub fn from_module(
        module: Arc<Vst3Module>,
        desc: &PluginDescriptor,
        short_label: impl Into<String>,
        color: u32,
    ) -> Result<Self, String> {
        let host_app = ComWrapper::new(HostApplication);
        let host_unknown = host_app
            .as_com_ref::<IHostApplication>()
            .unwrap()
            .as_ptr()
            .cast::<FUnknown>();

        let cid_tuid: TUID = bytes_to_tuid(desc.class_id);
        let mut raw_comp: *mut c_void = std::ptr::null_mut();
        let res = unsafe {
            module.factory().createInstance(
                cid_tuid.as_ptr() as FIDString,
                IComponent::IID.as_ptr() as FIDString,
                &mut raw_comp,
            )
        };
        if res != kResultOk || raw_comp.is_null() {
            return Err(format!(
                "createInstance(IComponent) failed for {}",
                desc.name
            ));
        }
        let component = unsafe { ComPtr::<IComponent>::from_raw(raw_comp.cast()) }
            .ok_or_else(|| format!("null IComponent for {}", desc.name))?;

        let init_res = unsafe { component.initialize(host_unknown) };
        if init_res != kResultOk {
            return Err(format!("IComponent::initialize failed for {}", desc.name));
        }

        let processor = component
            .cast::<IAudioProcessor>()
            .ok_or_else(|| format!("{} does not implement IAudioProcessor", desc.name))?;

        // Single-component vs split-component IEditController.
        let (controller, single_component) = if let Some(ctrl) = component.cast::<IEditController>()
        {
            (ctrl, true)
        } else {
            let mut ctrl_cid: TUID = [0; 16];
            if unsafe { component.getControllerClassId(&mut ctrl_cid) } != kResultOk {
                unsafe {
                    component.terminate();
                }
                return Err(format!(
                    "{} has neither inline nor split IEditController",
                    desc.name
                ));
            }
            let mut raw_ctrl: *mut c_void = std::ptr::null_mut();
            let res = unsafe {
                module.factory().createInstance(
                    ctrl_cid.as_ptr() as FIDString,
                    IEditController::IID.as_ptr() as FIDString,
                    &mut raw_ctrl,
                )
            };
            if res != kResultOk || raw_ctrl.is_null() {
                unsafe {
                    component.terminate();
                }
                return Err(format!(
                    "createInstance(IEditController) failed for {}",
                    desc.name
                ));
            }
            let ctrl = unsafe { ComPtr::<IEditController>::from_raw(raw_ctrl.cast()) }
                .ok_or_else(|| format!("null IEditController for {}", desc.name))?;
            if unsafe { ctrl.initialize(host_unknown) } != kResultOk {
                unsafe {
                    component.terminate();
                }
                return Err(format!(
                    "IEditController::initialize failed for {}",
                    desc.name
                ));
            }

            // Transfer component state to the split edit controller.
            let mem_stream = ComWrapper::new(MemoryStream::new());
            if let Some(stream_ptr) = mem_stream.as_com_ref::<IBStream>()
                && unsafe { component.getState(stream_ptr.as_ptr()) } == kResultOk
            {
                mem_stream.rewind();
                unsafe {
                    ctrl.setComponentState(stream_ptr.as_ptr());
                }
            }
            (ctrl, false)
        };

        // Connect component and controller via IConnectionPoint for split-component plugins.
        let (conn_comp, conn_ctrl) = if !single_component {
            match (
                component.cast::<IConnectionPoint>(),
                controller.cast::<IConnectionPoint>(),
            ) {
                (Some(cp_comp), Some(cp_ctrl)) => {
                    unsafe {
                        cp_comp.connect(cp_ctrl.as_ptr());
                        cp_ctrl.connect(cp_comp.as_ptr());
                    }
                    (Some(cp_comp), Some(cp_ctrl))
                }
                _ => (None, None),
            }
        } else {
            (None, None)
        };

        // Activate audio output and event input buses.
        let n_out = unsafe { component.getBusCount(MEDIA_AUDIO, BUS_OUTPUT) };
        if n_out > 0 {
            unsafe {
                component.activateBus(MEDIA_AUDIO, BUS_OUTPUT, 0, 1);
            }
        }
        let n_in_audio = unsafe { component.getBusCount(MEDIA_AUDIO, BUS_INPUT) };
        for i in 0..n_in_audio {
            unsafe {
                component.activateBus(MEDIA_AUDIO, BUS_INPUT, i, 1);
            }
        }
        let n_ev_in = unsafe { component.getBusCount(MEDIA_EVENT, BUS_INPUT) };
        if n_ev_in > 0 {
            unsafe {
                component.activateBus(MEDIA_EVENT, BUS_INPUT, 0, 1);
            }
        }

        let mut out_arrs = vec![SpeakerArr::kStereo; n_out.max(0) as usize];
        let mut in_arrs = vec![SpeakerArr::kStereo; n_in_audio.max(0) as usize];
        unsafe {
            processor.setBusArrangements(
                if in_arrs.is_empty() {
                    std::ptr::null_mut()
                } else {
                    in_arrs.as_mut_ptr()
                },
                n_in_audio.max(0),
                if out_arrs.is_empty() {
                    std::ptr::null_mut()
                } else {
                    out_arrs.as_mut_ptr()
                },
                n_out.max(0),
            );
        }

        let mut setup = ProcessSetup {
            processMode: PROCESS_REALTIME,
            symbolicSampleSize: SAMPLE_32,
            maxSamplesPerBlock: BLOCK_SIZE as i32,
            sampleRate: SAMPLE_RATE as f64,
        };
        if unsafe { processor.setupProcessing(&mut setup) } != kResultOk {
            unsafe {
                if !single_component {
                    controller.terminate();
                }
                component.terminate();
            }
            return Err(format!("setupProcessing failed for {}", desc.name));
        }

        unsafe {
            component.setActive(1);
            processor.setProcessing(1);
        }

        // Discover unit groups and factory program list.
        let mut unit_names: HashMap<UnitID, String> = HashMap::new();
        let mut programs: Vec<String> = Vec::new();
        if let Some(unit_info) = controller.cast::<IUnitInfo>() {
            let n_units = unsafe { unit_info.getUnitCount() };
            for u_idx in 0..n_units {
                let mut uinfo = unsafe { std::mem::zeroed::<UnitInfo>() };
                if unsafe { unit_info.getUnitInfo(u_idx, &mut uinfo) } == kResultOk {
                    let uname = utf16_to_string(&uinfo.name);
                    if !uname.is_empty() && uinfo.id != 0 {
                        unit_names.insert(uinfo.id, uname);
                    }
                }
            }
            if unsafe { unit_info.getProgramListCount() } > 0 {
                let mut plist = unsafe { std::mem::zeroed::<ProgramListInfo>() };
                if unsafe { unit_info.getProgramListInfo(0, &mut plist) } == kResultOk {
                    for p_i in 0..plist.programCount.max(0) {
                        let mut pname: String128 = [0; 128];
                        if unsafe { unit_info.getProgramName(plist.id, p_i, &mut pname) }
                            == kResultOk
                        {
                            programs.push(utf16_to_string(&pname));
                        }
                    }
                }
            }
        }

        // Discover editable parameters.
        let n_params = unsafe { controller.getParameterCount() }.max(0);
        let mut param_specs = Vec::new();
        let mut param_meta = Vec::new();
        let mut param_ids = Vec::new();
        let mut initial_norms = Vec::new();
        let mut len_param_idx = None;
        let mut program_param_idx = None;

        for p_idx in 0..n_params {
            let mut pinfo = unsafe { std::mem::zeroed::<ParameterInfo>() };
            if unsafe { controller.getParameterInfo(p_idx, &mut pinfo) } != kResultOk {
                continue;
            }
            if (pinfo.flags & PARAM_HIDDEN) != 0 {
                continue;
            }
            if (pinfo.flags & PARAM_PROGRAM_CHANGE) != 0 && program_param_idx.is_none() {
                program_param_idx = Some(param_specs.len());
            }
            let title = utf16_to_string(&pinfo.shortTitle);
            let name = if title.is_empty() {
                utf16_to_string(&pinfo.title)
            } else {
                title
            };
            let units = utf16_to_string(&pinfo.units);
            let group = unit_names
                .get(&pinfo.unitId)
                .cloned()
                .unwrap_or_else(|| "PARAMS".to_string());

            let (kind, min, max, is_choice) = if pinfo.stepCount > 0 && pinfo.stepCount <= 16 {
                let mut labels = Vec::with_capacity(pinfo.stepCount as usize + 1);
                for s in 0..=pinfo.stepCount {
                    let norm = s as f64 / pinfo.stepCount as f64;
                    let mut sbuf = [0_u16; 128];
                    if unsafe { controller.getParamStringByValue(pinfo.id, norm, &mut sbuf) }
                        == kResultOk
                    {
                        labels.push(utf16_to_string(&sbuf));
                    }
                }
                if labels.len() == (pinfo.stepCount as usize + 1)
                    && labels.iter().all(|l| !l.is_empty())
                {
                    (
                        ParamKind::Choice(labels),
                        0.0_f32,
                        pinfo.stepCount as f32,
                        true,
                    )
                } else {
                    (
                        ParamKind::Float(units),
                        0.0_f32,
                        pinfo.stepCount as f32,
                        false,
                    )
                }
            } else {
                let p0 = unsafe { controller.normalizedParamToPlain(pinfo.id, 0.0) } as f32;
                let p1 = unsafe { controller.normalizedParamToPlain(pinfo.id, 1.0) } as f32;
                let (lo, hi) = if p0.is_finite() && p1.is_finite() && (p1 - p0).abs() > 1e-6 {
                    if p0 <= p1 { (p0, p1) } else { (p1, p0) }
                } else {
                    (0.0, 1.0)
                };
                (ParamKind::Float(units), lo, hi, false)
            };

            if name.eq_ignore_ascii_case("LEN") {
                len_param_idx = Some(param_specs.len());
            }

            let cur_norm =
                unsafe { controller.getParamNormalized(pinfo.id) }.clamp(0.0, 1.0) as f32;
            initial_norms.push(AtomicU32::new(cur_norm.to_bits()));
            param_ids.push(pinfo.id);
            param_meta.push(ParamMeta {
                id: pinfo.id,
                step_count: pinfo.stepCount,
                is_choice,
            });
            param_specs.push(ParamSpec {
                name,
                min,
                max,
                kind,
                group,
            });
        }

        let cached_norms = Arc::new(initial_norms);
        let audio_param_queue = Arc::new(Mutex::new(Vec::new()));
        let ui_dirty = Arc::new(AtomicBool::new(false));
        let resync_params = Arc::new(AtomicBool::new(false));
        let comp_handler = ComWrapper::new(HostComponentHandler::new(
            param_ids,
            Arc::clone(&cached_norms),
            Arc::clone(&audio_param_queue),
            Arc::clone(&ui_dirty),
            Arc::clone(&resync_params),
        ));
        if let Some(handler_ref) = comp_handler.as_com_ref() {
            unsafe {
                controller.setComponentHandler(handler_ref.as_ptr());
            }
        }

        let cmd_queue = Arc::new(Mutex::new(Vec::new()));
        let stop_flag = Arc::new(AtomicBool::new(false));
        let process_lock = Arc::new(Mutex::new(()));
        let mix_gain = Arc::new(AtomicU32::new(1.0_f32.to_bits()));
        let mix_pan = Arc::new(AtomicU32::new(0.0_f32.to_bits()));

        let audio_source = Vst3AudioSource {
            processor: processor.clone(),
            _module: Arc::clone(&module),
            event_list: ComWrapper::new(HostEventList::new()),
            param_changes: ComWrapper::new(HostParameterChanges::new()),
            cmd_queue: Arc::clone(&cmd_queue),
            audio_param_queue: Arc::clone(&audio_param_queue),
            stop_flag: Arc::clone(&stop_flag),
            process_lock: Arc::clone(&process_lock),
            master_vol: Arc::new(AtomicU32::new(1.0_f32.to_bits())),
            mix_gain: Arc::clone(&mix_gain),
            mix_pan: Arc::clone(&mix_pan),
            buf_l: vec![0.0; BLOCK_SIZE],
            buf_r: vec![0.0; BLOCK_SIZE],
            in_buf_l: vec![0.0; BLOCK_SIZE],
            in_buf_r: vec![0.0; BLOCK_SIZE],
            num_audio_in_buses: n_in_audio.max(0),
            num_audio_out_buses: n_out.max(0),
            block_pos: BLOCK_SIZE,
            right_next: false,
            scheduled_offs: Vec::new(),
            next_note_id: 1,
            sample_pos: 0,
        };

        Ok(Self {
            component,
            processor,
            controller,
            conn_comp,
            conn_ctrl,
            _host_app: host_app,
            _comp_handler: comp_handler,
            _module: module,
            single_component,
            name: desc.name.clone(),
            short_label: short_label.into(),
            color,
            param_specs,
            param_meta,
            cached_norms,
            audio_param_queue,
            ui_dirty,
            resync_params,
            programs,
            program_param_idx,
            cmd_queue,
            stop_flag,
            process_lock,
            audio_source: Mutex::new(Some(audio_source)),
            mix_gain,
            mix_pan,
            len_param_idx,
        })
    }

    pub fn set_param_by_name(&self, name: &str, val: f32) -> bool {
        if let Some(idx) = self
            .param_specs
            .iter()
            .position(|p| p.name.eq_ignore_ascii_case(name))
        {
            self.set_param(idx, val);
            true
        } else {
            false
        }
    }

    pub fn create_editor_view(&self) -> Option<ComPtr<IPlugView>> {
        let raw = unsafe { self.controller.createView(EDITOR_VIEW_NAME.as_ptr()) };
        unsafe { ComPtr::from_raw(raw) }
    }

    pub fn take_ui_dirty(&self) -> bool {
        if self.resync_params.swap(false, Ordering::Relaxed) {
            let mut q = self.audio_param_queue.lock().ok();
            for (i, meta) in self.param_meta.iter().enumerate() {
                let norm = unsafe { self.controller.getParamNormalized(meta.id) }.clamp(0.0, 1.0);
                self.cached_norms[i].store((norm as f32).to_bits(), Ordering::Relaxed);
                if let Some(ref mut queue) = q {
                    queue.push(PendingParamChange {
                        id: meta.id,
                        norm_value: norm,
                    });
                }
            }
        }
        self.ui_dirty.swap(false, Ordering::Relaxed)
    }

    pub fn programs(&self) -> &[String] {
        &self.programs
    }

    pub fn current_program(&self) -> usize {
        let Some(idx) = self.program_param_idx else {
            return 0;
        };
        if self.programs.is_empty() {
            return 0;
        }
        let norm = f32::from_bits(self.cached_norms[idx].load(Ordering::Relaxed)) as f64;
        let max_i = self.programs.len() - 1;
        ((norm * max_i as f64).round() as usize).min(max_i)
    }

    pub fn select_program(&self, prog_idx: usize) {
        let Some(idx) = self.program_param_idx else {
            return;
        };
        if self.programs.is_empty() {
            return;
        }
        let max_i = self.programs.len() - 1;
        let clamped = prog_idx.min(max_i);
        let norm = if max_i == 0 {
            0.0
        } else {
            clamped as f64 / max_i as f64
        };
        let meta = &self.param_meta[idx];
        self.cached_norms[idx].store((norm as f32).to_bits(), Ordering::Relaxed);
        unsafe {
            self.controller.setParamNormalized(meta.id, norm);
        }
        if let Ok(mut q) = self.audio_param_queue.lock() {
            q.push(PendingParamChange {
                id: meta.id,
                norm_value: norm,
            });
        }
        self.resync_params.store(true, Ordering::Relaxed);
        self.take_ui_dirty();
    }

    pub fn plugin_name(&self) -> &str {
        &self.name
    }
}

impl InstrumentPlugin for Vst3Plugin {
    fn short_label(&self) -> &str {
        &self.short_label
    }

    fn badge_color(&self) -> u32 {
        self.color
    }

    fn plugin_name(&self) -> &str {
        &self.name
    }

    fn trigger_note(&self, midi_pitch: u8, hold_secs: Option<f32>, gain: f32) {
        self.mix_gain.store(gain.to_bits(), Ordering::Relaxed);
        let effective_hold = hold_secs.or_else(|| {
            self.len_param_idx
                .map(|idx| self.get_param(idx).max(0.05))
                .or(Some(0.35))
        });
        if let Ok(mut q) = self.cmd_queue.lock() {
            q.push(AudioCmd::NoteOn {
                pitch: midi_pitch,
                hold_secs: effective_hold,
            });
        }
    }

    fn all_notes_off(&self) {
        if let Ok(mut q) = self.cmd_queue.lock() {
            q.push(AudioCmd::AllNotesOff);
        }
    }

    fn set_mix(&self, gain: f32, pan: f32) {
        self.mix_gain.store(gain.to_bits(), Ordering::Relaxed);
        self.mix_pan
            .store(pan.clamp(-1.0, 1.0).to_bits(), Ordering::Relaxed);
    }

    fn take_audio_source(
        &self,
        master_vol: Arc<AtomicU32>,
    ) -> Option<Box<dyn Source<Item = f32> + Send>> {
        let mut guard = self.audio_source.lock().ok()?;
        let mut src = guard.take()?;
        src.master_vol = master_vol;
        Some(Box::new(src))
    }

    fn params(&self) -> &[ParamSpec] {
        &self.param_specs
    }

    fn get_param(&self, idx: usize) -> f32 {
        let Some(spec) = self.param_specs.get(idx) else {
            return 0.0;
        };
        let meta = &self.param_meta[idx];
        let norm = f32::from_bits(self.cached_norms[idx].load(Ordering::Relaxed)) as f64;
        if meta.is_choice {
            (norm * meta.step_count.max(1) as f64)
                .round()
                .clamp(spec.min as f64, spec.max as f64) as f32
        } else {
            let plain = unsafe { self.controller.normalizedParamToPlain(meta.id, norm) } as f32;
            if plain.is_finite() {
                plain.clamp(spec.min, spec.max)
            } else {
                spec.min + norm as f32 * (spec.max - spec.min)
            }
        }
    }

    fn set_param(&self, idx: usize, val: f32) {
        let Some(spec) = self.param_specs.get(idx) else {
            return;
        };
        let meta = &self.param_meta[idx];
        let clamped = val.clamp(spec.min, spec.max);
        let norm = if meta.is_choice {
            (clamped.round() as f64 / meta.step_count.max(1) as f64).clamp(0.0, 1.0)
        } else {
            let n = unsafe {
                self.controller
                    .plainParamToNormalized(meta.id, clamped as f64)
            };
            if n.is_finite() {
                n.clamp(0.0, 1.0)
            } else {
                let span = (spec.max - spec.min).max(1e-6);
                ((clamped - spec.min) / span).clamp(0.0, 1.0) as f64
            }
        };
        self.cached_norms[idx].store((norm as f32).to_bits(), Ordering::Relaxed);
        unsafe {
            self.controller.setParamNormalized(meta.id, norm);
        }
        if let Ok(mut q) = self.audio_param_queue.lock() {
            q.push(PendingParamChange {
                id: meta.id,
                norm_value: norm,
            });
        }
    }

    fn format_param(&self, idx: usize, val: f32) -> String {
        let Some(spec) = self.param_specs.get(idx) else {
            return format!("{val:.2}");
        };
        let meta = &self.param_meta[idx];
        let norm = f32::from_bits(self.cached_norms[idx].load(Ordering::Relaxed)) as f64;
        let mut sbuf = [0_u16; 128];
        if unsafe {
            self.controller
                .getParamStringByValue(meta.id, norm, &mut sbuf)
        } == kResultOk
        {
            let text = utf16_to_string(&sbuf);
            if !text.is_empty() {
                return match &spec.kind {
                    ParamKind::Float(unit) if !unit.is_empty() && !text.ends_with(unit) => {
                        format!("{text}{unit}")
                    }
                    _ => text,
                };
            }
        }
        match &spec.kind {
            ParamKind::Float(unit) => format!("{val:.2}{unit}"),
            ParamKind::Choice(labels) => {
                let i = (val.round() as usize).min(labels.len().saturating_sub(1));
                labels.get(i).cloned().unwrap_or_default()
            }
        }
    }

    fn as_vst3(&self) -> Option<&Vst3Plugin> {
        Some(self)
    }
}

pub struct Vst3AudioSource {
    // Declare COM pointers before `_module`.
    processor: ComPtr<IAudioProcessor>,
    _module: Arc<Vst3Module>,
    event_list: ComWrapper<HostEventList>,
    param_changes: ComWrapper<HostParameterChanges>,
    cmd_queue: Arc<Mutex<Vec<AudioCmd>>>,
    audio_param_queue: Arc<Mutex<Vec<PendingParamChange>>>,
    stop_flag: Arc<AtomicBool>,
    process_lock: Arc<Mutex<()>>,
    master_vol: Arc<AtomicU32>,
    mix_gain: Arc<AtomicU32>,
    mix_pan: Arc<AtomicU32>,
    buf_l: Vec<f32>,
    buf_r: Vec<f32>,
    in_buf_l: Vec<f32>,
    in_buf_r: Vec<f32>,
    num_audio_in_buses: i32,
    num_audio_out_buses: i32,
    block_pos: usize,
    right_next: bool,
    scheduled_offs: Vec<ScheduledNoteOff>,
    next_note_id: i32,
    sample_pos: u64,
}

impl Vst3AudioSource {
    fn render_block(&mut self) {
        self.buf_l.fill(0.0);
        self.buf_r.fill(0.0);
        let Ok(_guard) = self.process_lock.lock() else {
            return;
        };
        if self.stop_flag.load(Ordering::Acquire) {
            return;
        }
        self.event_list.clear();
        self.param_changes.clear();

        if let Ok(mut pq) = self.audio_param_queue.lock() {
            for ch in pq.drain(..) {
                self.param_changes.push_change(ch.id, 0, ch.norm_value);
            }
        }

        if let Ok(mut cq) = self.cmd_queue.lock() {
            for cmd in cq.drain(..) {
                match cmd {
                    AudioCmd::NoteOn { pitch, hold_secs } => {
                        let note_id = self.next_note_id;
                        self.next_note_id = self.next_note_id.wrapping_add(1).max(1);
                        let mut ev = unsafe { std::mem::zeroed::<Event>() };
                        ev.busIndex = 0;
                        ev.sampleOffset = 0;
                        ev.r#type = EV_NOTE_ON;
                        ev.__field0 = Event__type0 {
                            noteOn: NoteOnEvent {
                                channel: 0,
                                pitch: pitch as i16,
                                tuning: 0.0,
                                velocity: 1.0,
                                length: hold_secs
                                    .map(|s| (s * SAMPLE_RATE as f32).round() as i32)
                                    .unwrap_or(0),
                                noteId: note_id,
                            },
                        };
                        self.event_list.push(ev);

                        if let Some(secs) = hold_secs {
                            let hold_samples = (secs.max(0.01) * SAMPLE_RATE as f32).round() as u64;
                            self.scheduled_offs.push(ScheduledNoteOff {
                                sample_at: self.sample_pos + hold_samples,
                                pitch: pitch as i16,
                                note_id,
                            });
                        }
                    }
                    AudioCmd::AllNotesOff => {
                        let pending = std::mem::take(&mut self.scheduled_offs);
                        for off in pending {
                            self.push_note_off(0, off.pitch, off.note_id);
                        }
                    }
                }
            }
        }

        let block_end = self.sample_pos + BLOCK_SIZE as u64;
        let mut i = 0;
        while i < self.scheduled_offs.len() {
            if self.scheduled_offs[i].sample_at < block_end {
                let off = self.scheduled_offs.swap_remove(i);
                let offset = off.sample_at.saturating_sub(self.sample_pos) as i32;
                self.push_note_off(
                    offset.clamp(0, BLOCK_SIZE as i32 - 1),
                    off.pitch,
                    off.note_id,
                );
            } else {
                i += 1;
            }
        }

        if self.num_audio_out_buses > 0 {
            let mut in_ptrs = [self.in_buf_l.as_mut_ptr(), self.in_buf_r.as_mut_ptr()];
            let mut in_bus = AudioBusBuffers {
                numChannels: 2,
                silenceFlags: 3,
                __field0: AudioBusBuffers__type0 {
                    channelBuffers32: in_ptrs.as_mut_ptr(),
                },
            };
            let mut out_ptrs = [self.buf_l.as_mut_ptr(), self.buf_r.as_mut_ptr()];
            let mut out_bus = AudioBusBuffers {
                numChannels: 2,
                silenceFlags: 0,
                __field0: AudioBusBuffers__type0 {
                    channelBuffers32: out_ptrs.as_mut_ptr(),
                },
            };

            let ev_ptr = self
                .event_list
                .as_com_ref::<vst3::Steinberg::Vst::IEventList>()
                .unwrap()
                .as_ptr();
            let pc_ptr = self
                .param_changes
                .as_com_ref::<vst3::Steinberg::Vst::IParameterChanges>()
                .unwrap()
                .as_ptr();

            let mut pctx = unsafe { std::mem::zeroed::<ProcessContext>() };
            pctx.state = ProcessContext_::StatesAndFlags_::kPlaying
                | ProcessContext_::StatesAndFlags_::kTempoValid
                | ProcessContext_::StatesAndFlags_::kTimeSigValid;
            pctx.sampleRate = SAMPLE_RATE as f64;
            pctx.projectTimeSamples = self.sample_pos as i64;
            pctx.continousTimeSamples = self.sample_pos as i64;
            pctx.tempo = 120.0;
            pctx.timeSigNumerator = 4;
            pctx.timeSigDenominator = 4;

            let mut pdata = ProcessData {
                processMode: PROCESS_REALTIME,
                symbolicSampleSize: SAMPLE_32,
                numSamples: BLOCK_SIZE as i32,
                numInputs: if self.num_audio_in_buses > 0 { 1 } else { 0 },
                numOutputs: 1,
                inputs: if self.num_audio_in_buses > 0 {
                    &mut in_bus
                } else {
                    std::ptr::null_mut()
                },
                outputs: &mut out_bus,
                inputParameterChanges: pc_ptr,
                outputParameterChanges: std::ptr::null_mut(),
                inputEvents: ev_ptr,
                outputEvents: std::ptr::null_mut(),
                processContext: &mut pctx,
            };

            unsafe {
                self.processor.process(&mut pdata);
            }
        }

        self.sample_pos += BLOCK_SIZE as u64;
        self.block_pos = 0;
        self.right_next = false;
    }

    fn push_note_off(&self, sample_offset: i32, pitch: i16, note_id: i32) {
        let mut ev = unsafe { std::mem::zeroed::<Event>() };
        ev.busIndex = 0;
        ev.sampleOffset = sample_offset;
        ev.r#type = EV_NOTE_OFF;
        ev.__field0 = Event__type0 {
            noteOff: NoteOffEvent {
                channel: 0,
                pitch,
                velocity: 0.0,
                noteId: note_id,
                tuning: 0.0,
            },
        };
        self.event_list.push(ev);
    }
}

impl Iterator for Vst3AudioSource {
    type Item = f32;

    fn next(&mut self) -> Option<f32> {
        if self.stop_flag.load(Ordering::Acquire) {
            return None;
        }
        if self.block_pos >= BLOCK_SIZE {
            self.render_block();
        }
        let master = f32::from_bits(self.master_vol.load(Ordering::Relaxed));
        let gain = f32::from_bits(self.mix_gain.load(Ordering::Relaxed));
        let pan = f32::from_bits(self.mix_pan.load(Ordering::Relaxed)).clamp(-1.0, 1.0);
        let sample = if !self.right_next {
            self.right_next = true;
            let pan_l = (1.0 - pan).min(1.0);
            self.buf_l[self.block_pos] * master * gain * pan_l
        } else {
            self.right_next = false;
            let pan_r = (1.0 + pan).min(1.0);
            let s = self.buf_r[self.block_pos] * master * gain * pan_r;
            self.block_pos += 1;
            s
        };
        Some(sample.clamp(-1.0, 1.0))
    }
}

impl Source for Vst3AudioSource {
    fn current_span_len(&self) -> Option<usize> {
        None
    }

    fn channels(&self) -> std::num::NonZero<u16> {
        std::num::NonZero::new(2).unwrap()
    }

    fn sample_rate(&self) -> std::num::NonZero<u32> {
        std::num::NonZero::new(SAMPLE_RATE).unwrap()
    }

    fn total_duration(&self) -> Option<Duration> {
        None
    }
}
