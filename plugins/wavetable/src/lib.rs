mod synth;

use std::ffi::{CStr, c_char, c_void};
use std::sync::Mutex;
use std::sync::atomic::{AtomicBool, Ordering};

use synth::{N_PARAMS, PARAMS, ParamStore, UNITS, WavetableEngine};
use vst3::Steinberg::Vst::{
    AudioBusBuffers, BusDirection, BusDirections_, BusInfo, BusInfo_, BusTypes_, Event, Event_,
    IAudioProcessor, IAudioProcessorTrait, IComponent, IComponentHandler, IComponentTrait,
    IEditController, IEditControllerTrait, IEventListTrait, IParamValueQueueTrait,
    IParameterChangesTrait, IUnitInfo, IUnitInfoTrait, IoMode, MediaType, MediaTypes_, ParamID,
    ParamValue, ParameterInfo, ParameterInfo_, ProcessData, ProcessSetup, ProgramListID,
    ProgramListInfo, RoutingInfo, SpeakerArr, SpeakerArrangement, String128, SymbolicSampleSizes_,
    TChar, UnitID, UnitInfo, kNoParentUnitId, kNoProgramListId, kRootUnitId,
};
use vst3::Steinberg::{
    FIDString, FUnknown, IBStream, IBStreamTrait, IPlugView, IPluginBase, IPluginBaseTrait,
    IPluginFactory, IPluginFactory2, IPluginFactory2Trait, IPluginFactoryTrait, PClassInfo,
    PClassInfo_, PClassInfo2, PFactoryInfo, TBool, TUID, int16, int32, kInvalidArgument,
    kNoInterface, kNotImplemented, kResultFalse, kResultOk, tresult, uint32,
};
use vst3::com_scrape_types::{Guid, Unknown};
use vst3::{Class, ComRef, ComWrapper};

pub const WAVETABLE_CID: TUID = vst3::uid(0x454E_4142, 0x4C45_5754, 0x5653_5433, 0x0000_0001);

const MEDIA_AUDIO: i32 = MediaTypes_::kAudio as i32;
const MEDIA_EVENT: i32 = MediaTypes_::kEvent as i32;
const BUS_INPUT: i32 = BusDirections_::kInput as i32;
const BUS_OUTPUT: i32 = BusDirections_::kOutput as i32;
const BUS_MAIN: i32 = BusTypes_::kMain as i32;
const SAMPLE_32: i32 = SymbolicSampleSizes_::kSample32 as i32;
const MANY_INSTANCES: i32 = PClassInfo_::ClassCardinality_::kManyInstances as i32;
const EV_NOTE_ON: u16 = Event_::EventTypes_::kNoteOnEvent as u16;
const EV_NOTE_OFF: u16 = Event_::EventTypes_::kNoteOffEvent as u16;

const CATEGORY_AUDIO_EFFECT: &CStr = c"Audio Module Class";
const SUBCATEGORIES_SYNTH: &CStr = c"Instrument|Synth";
const PLUGIN_NAME: &str = "Enableton Wavetable";
const PLUGIN_VENDOR: &str = "Enableaton";
const PLUGIN_URL: &str = "https://github.com/enableaton";
const PLUGIN_EMAIL: &str = "dev@enableaton.local";
const PLUGIN_VERSION: &str = "0.1.0";
const SDK_VERSION: &str = "VST 3.7";

fn write_ascii(dst: &mut [c_char], src: &str) {
    dst.fill(0);
    let max = dst.len().saturating_sub(1);
    for (d, b) in dst.iter_mut().take(max).zip(src.as_bytes().iter()) {
        *d = *b as c_char;
    }
}

fn write_utf16(dst: &mut [TChar], src: &str) {
    dst.fill(0);
    let max = dst.len().saturating_sub(1);
    for (d, ch) in dst.iter_mut().take(max).zip(src.encode_utf16()) {
        *d = ch;
    }
}

unsafe fn read_utf16(src: *const TChar) -> String {
    if src.is_null() {
        return String::new();
    }
    let mut len = 0usize;
    while len < 256 && unsafe { *src.add(len) } != 0 {
        len += 1;
    }
    let slice = unsafe { std::slice::from_raw_parts(src, len) };
    String::from_utf16_lossy(slice)
}

#[derive(Clone, Copy)]
struct PendingEvent {
    sample_offset: i32,
    is_note_on: bool,
    pitch: i16,
    velocity: f32,
    note_id: i32,
}

struct WavetablePlugin {
    params: ParamStore,
    engine: Mutex<WavetableEngine>,
    active: AtomicBool,
    audio_out_active: AtomicBool,
    event_in_active: AtomicBool,
    handler: Mutex<Option<vst3::ComPtr<IComponentHandler>>>,
}

impl WavetablePlugin {
    fn new() -> Self {
        Self {
            params: ParamStore::new(),
            engine: Mutex::new(WavetableEngine::new()),
            active: AtomicBool::new(false),
            audio_out_active: AtomicBool::new(true),
            event_in_active: AtomicBool::new(true),
            handler: Mutex::new(None),
        }
    }
}

impl Class for WavetablePlugin {
    type Interfaces = (IComponent, IAudioProcessor, IEditController, IUnitInfo);
}

impl IPluginBaseTrait for WavetablePlugin {
    unsafe fn initialize(&self, _context: *mut FUnknown) -> tresult {
        kResultOk
    }

    unsafe fn terminate(&self) -> tresult {
        if let Ok(mut guard) = self.handler.lock() {
            *guard = None;
        }
        if let Ok(mut engine) = self.engine.lock() {
            engine.reset();
        }
        kResultOk
    }
}

impl IComponentTrait for WavetablePlugin {
    unsafe fn getControllerClassId(&self, _class_id: *mut TUID) -> tresult {
        // Single-component plugin: IEditController is exposed directly via queryInterface.
        kNotImplemented
    }

    unsafe fn setIoMode(&self, _mode: IoMode) -> tresult {
        kResultOk
    }

    unsafe fn getBusCount(&self, media_type: MediaType, dir: BusDirection) -> int32 {
        match (media_type, dir) {
            (MEDIA_AUDIO, BUS_OUTPUT) | (MEDIA_EVENT, BUS_INPUT) => 1,
            _ => 0,
        }
    }

    unsafe fn getBusInfo(
        &self,
        media_type: MediaType,
        dir: BusDirection,
        index: int32,
        bus: *mut BusInfo,
    ) -> tresult {
        if bus.is_null() || index != 0 {
            return kInvalidArgument;
        }
        let bus = unsafe { &mut *bus };
        match (media_type, dir) {
            (MEDIA_AUDIO, BUS_OUTPUT) => {
                bus.mediaType = MEDIA_AUDIO;
                bus.direction = BUS_OUTPUT;
                bus.channelCount = 2;
                write_utf16(&mut bus.name, "Stereo Out");
                bus.busType = BUS_MAIN;
                bus.flags = BusInfo_::BusFlags_::kDefaultActive as uint32;
                kResultOk
            }
            (MEDIA_EVENT, BUS_INPUT) => {
                bus.mediaType = MEDIA_EVENT;
                bus.direction = BUS_INPUT;
                bus.channelCount = 16;
                write_utf16(&mut bus.name, "MIDI In");
                bus.busType = BUS_MAIN;
                bus.flags = BusInfo_::BusFlags_::kDefaultActive as uint32;
                kResultOk
            }
            _ => kInvalidArgument,
        }
    }

    unsafe fn getRoutingInfo(
        &self,
        _in_info: *mut RoutingInfo,
        _out_info: *mut RoutingInfo,
    ) -> tresult {
        kNotImplemented
    }

    unsafe fn activateBus(
        &self,
        media_type: MediaType,
        dir: BusDirection,
        index: int32,
        state: TBool,
    ) -> tresult {
        if index != 0 {
            return kInvalidArgument;
        }
        let on = state != 0;
        match (media_type, dir) {
            (MEDIA_AUDIO, BUS_OUTPUT) => {
                self.audio_out_active.store(on, Ordering::Relaxed);
                kResultOk
            }
            (MEDIA_EVENT, BUS_INPUT) => {
                self.event_in_active.store(on, Ordering::Relaxed);
                kResultOk
            }
            _ => kInvalidArgument,
        }
    }

    unsafe fn setActive(&self, state: TBool) -> tresult {
        let on = state != 0;
        self.active.store(on, Ordering::Relaxed);
        if !on && let Ok(mut engine) = self.engine.lock() {
            engine.reset();
        }
        kResultOk
    }

    unsafe fn setState(&self, state: *mut IBStream) -> tresult {
        let Some(stream) = (unsafe { ComRef::<IBStream>::from_raw(state) }) else {
            return kInvalidArgument;
        };
        let mut version = 0_u32;
        let mut read = 0_i32;
        let res = unsafe {
            stream.read(
                (&mut version as *mut u32).cast::<c_void>(),
                std::mem::size_of::<u32>() as i32,
                &mut read,
            )
        };
        if res != kResultOk || read != 4 || version != 1 {
            return kResultFalse;
        }
        let mut norms = [0.0_f64; N_PARAMS];
        let byte_len = std::mem::size_of_val(&norms) as i32;
        let res = unsafe { stream.read(norms.as_mut_ptr().cast::<c_void>(), byte_len, &mut read) };
        if res != kResultOk || read != byte_len {
            return kResultFalse;
        }
        self.params.restore_norm(&norms);
        kResultOk
    }

    unsafe fn getState(&self, state: *mut IBStream) -> tresult {
        let Some(stream) = (unsafe { ComRef::<IBStream>::from_raw(state) }) else {
            return kInvalidArgument;
        };
        let mut version = 1_u32;
        let mut written = 0_i32;
        let res = unsafe {
            stream.write(
                (&mut version as *mut u32).cast::<c_void>(),
                std::mem::size_of::<u32>() as i32,
                &mut written,
            )
        };
        if res != kResultOk {
            return res;
        }
        let mut norms = self.params.snapshot_norm();
        let byte_len = std::mem::size_of_val(&norms) as i32;
        unsafe { stream.write(norms.as_mut_ptr().cast::<c_void>(), byte_len, &mut written) }
    }
}

impl IAudioProcessorTrait for WavetablePlugin {
    unsafe fn setBusArrangements(
        &self,
        _inputs: *mut SpeakerArrangement,
        num_ins: int32,
        outputs: *mut SpeakerArrangement,
        num_outs: int32,
    ) -> tresult {
        if num_ins != 0 || num_outs != 1 || outputs.is_null() {
            return kResultFalse;
        }
        let out_arr = unsafe { *outputs };
        if out_arr == SpeakerArr::kStereo {
            kResultOk
        } else {
            kResultFalse
        }
    }

    unsafe fn getBusArrangement(
        &self,
        dir: BusDirection,
        index: int32,
        arr: *mut SpeakerArrangement,
    ) -> tresult {
        if arr.is_null() || index != 0 || dir != BUS_OUTPUT {
            return kInvalidArgument;
        }
        unsafe {
            *arr = SpeakerArr::kStereo;
        }
        kResultOk
    }

    unsafe fn canProcessSampleSize(&self, symbolic_sample_size: int32) -> tresult {
        if symbolic_sample_size == SAMPLE_32 {
            kResultOk
        } else {
            kResultFalse
        }
    }

    unsafe fn getLatencySamples(&self) -> uint32 {
        0
    }

    unsafe fn setupProcessing(&self, setup: *mut ProcessSetup) -> tresult {
        if setup.is_null() {
            return kInvalidArgument;
        }
        let setup = unsafe { &*setup };
        if setup.symbolicSampleSize != SAMPLE_32 {
            return kResultFalse;
        }
        if let Ok(mut engine) = self.engine.lock() {
            engine.set_sample_rate(setup.sampleRate);
        }
        kResultOk
    }

    unsafe fn setProcessing(&self, state: TBool) -> tresult {
        if state == 0
            && let Ok(mut engine) = self.engine.lock()
        {
            engine.reset();
        }
        kResultOk
    }

    unsafe fn process(&self, data: *mut ProcessData) -> tresult {
        if data.is_null() {
            return kInvalidArgument;
        }
        let data = unsafe { &*data };

        // Apply parameter changes.
        if let Some(param_changes) = unsafe { ComRef::from_raw(data.inputParameterChanges) } {
            let n_queues = unsafe { param_changes.getParameterCount() };
            for q_idx in 0..n_queues {
                let q_ptr = unsafe { param_changes.getParameterData(q_idx) };
                let Some(queue) = (unsafe { ComRef::from_raw(q_ptr) }) else {
                    continue;
                };
                let id = unsafe { queue.getParameterId() } as usize;
                if id >= N_PARAMS {
                    continue;
                }
                let n_points = unsafe { queue.getPointCount() };
                if n_points > 0 {
                    let mut offset = 0_i32;
                    let mut val = 0.0_f64;
                    if unsafe { queue.getPoint(n_points - 1, &mut offset, &mut val) } == kResultOk {
                        self.params.set_norm(id, val);
                    }
                }
            }
        }

        // Collect MIDI events from inputEvents.
        let mut events: Vec<PendingEvent> = Vec::new();
        if self.event_in_active.load(Ordering::Relaxed)
            && let Some(event_list) = unsafe { ComRef::from_raw(data.inputEvents) }
        {
            let count = unsafe { event_list.getEventCount() };
            for i in 0..count {
                let mut ev = unsafe { std::mem::zeroed::<Event>() };
                if unsafe { event_list.getEvent(i, &mut ev) } != kResultOk {
                    continue;
                }
                match ev.r#type {
                    EV_NOTE_ON => {
                        let on = unsafe { ev.__field0.noteOn };
                        if on.velocity <= 0.0 {
                            events.push(PendingEvent {
                                sample_offset: ev.sampleOffset.max(0),
                                is_note_on: false,
                                pitch: on.pitch,
                                velocity: 0.0,
                                note_id: on.noteId,
                            });
                        } else {
                            events.push(PendingEvent {
                                sample_offset: ev.sampleOffset.max(0),
                                is_note_on: true,
                                pitch: on.pitch,
                                velocity: on.velocity,
                                note_id: on.noteId,
                            });
                        }
                    }
                    EV_NOTE_OFF => {
                        let off = unsafe { ev.__field0.noteOff };
                        events.push(PendingEvent {
                            sample_offset: ev.sampleOffset.max(0),
                            is_note_on: false,
                            pitch: off.pitch,
                            velocity: off.velocity,
                            note_id: off.noteId,
                        });
                    }
                    _ => {}
                }
            }
        }

        let num_samples = data.numSamples.max(0) as usize;
        if data.numOutputs <= 0 || data.outputs.is_null() {
            return kResultOk;
        }
        let out_bus: &mut AudioBusBuffers = unsafe { &mut *data.outputs };
        let ch_ptrs_raw = unsafe { out_bus.__field0.channelBuffers32 };
        if ch_ptrs_raw.is_null() || out_bus.numChannels <= 0 || num_samples == 0 {
            return kResultOk;
        }

        let n_ch = out_bus.numChannels as usize;
        let ch_ptrs = unsafe { std::slice::from_raw_parts(ch_ptrs_raw, n_ch) };
        if ch_ptrs.iter().any(|p| p.is_null()) {
            return kResultOk;
        }

        let mut engine = match self.engine.lock() {
            Ok(g) => g,
            Err(_) => return kResultOk,
        };

        let mut ev_cursor = 0usize;
        let mut any_sound = engine.has_active_voices();

        for sample_idx in 0..num_samples {
            while ev_cursor < events.len() && events[ev_cursor].sample_offset <= sample_idx as i32 {
                let ev = events[ev_cursor];
                if ev.is_note_on {
                    engine.note_on(ev.pitch, ev.velocity, ev.note_id);
                    any_sound = true;
                } else {
                    engine.note_off(ev.pitch, ev.note_id, &self.params);
                }
                ev_cursor += 1;
            }

            let s = if any_sound && self.audio_out_active.load(Ordering::Relaxed) {
                engine.render_sample(&self.params)
            } else {
                0.0
            };

            for &ch_ptr in ch_ptrs {
                unsafe {
                    *ch_ptr.add(sample_idx) = s;
                }
            }
        }

        // Flush any remaining events whose offset was >= num_samples.
        while ev_cursor < events.len() {
            let ev = events[ev_cursor];
            if ev.is_note_on {
                engine.note_on(ev.pitch, ev.velocity, ev.note_id);
            } else {
                engine.note_off(ev.pitch, ev.note_id, &self.params);
            }
            ev_cursor += 1;
        }

        out_bus.silenceFlags = if any_sound { 0 } else { (1_u64 << n_ch) - 1 };
        kResultOk
    }

    unsafe fn getTailSamples(&self) -> uint32 {
        let active = self
            .engine
            .lock()
            .map(|e| e.has_active_voices())
            .unwrap_or(false);
        if active { 44100 } else { 0 }
    }
}

impl IEditControllerTrait for WavetablePlugin {
    unsafe fn setComponentState(&self, state: *mut IBStream) -> tresult {
        unsafe { IComponentTrait::setState(self, state) }
    }

    unsafe fn setState(&self, _state: *mut IBStream) -> tresult {
        kResultOk
    }

    unsafe fn getState(&self, _state: *mut IBStream) -> tresult {
        kResultOk
    }

    unsafe fn getParameterCount(&self) -> int32 {
        N_PARAMS as int32
    }

    unsafe fn getParameterInfo(&self, param_index: int32, info: *mut ParameterInfo) -> tresult {
        if info.is_null() || param_index < 0 || (param_index as usize) >= N_PARAMS {
            return kInvalidArgument;
        }
        let idx = param_index as usize;
        let def = &PARAMS[idx];
        let info = unsafe { &mut *info };
        info.id = idx as ParamID;
        write_utf16(&mut info.title, def.title);
        write_utf16(&mut info.shortTitle, def.short_title);
        write_utf16(&mut info.units, def.units);
        info.stepCount = def.step_count;
        info.defaultNormalizedValue = synth::plain_to_norm(idx, def.default_plain);
        info.unitId = def.unit_id;
        info.flags = ParameterInfo_::ParameterFlags_::kCanAutomate
            | if def.step_count > 0 {
                ParameterInfo_::ParameterFlags_::kIsList
            } else {
                0
            };
        kResultOk
    }

    unsafe fn getParamStringByValue(
        &self,
        id: ParamID,
        value_normalized: ParamValue,
        string: *mut String128,
    ) -> tresult {
        let idx = id as usize;
        if string.is_null() || idx >= N_PARAMS {
            return kInvalidArgument;
        }
        let text = synth::format_value(idx, value_normalized);
        let buf = unsafe { &mut *string };
        write_utf16(buf, &text);
        kResultOk
    }

    unsafe fn getParamValueByString(
        &self,
        id: ParamID,
        string: *mut TChar,
        value_normalized: *mut ParamValue,
    ) -> tresult {
        let idx = id as usize;
        if string.is_null() || value_normalized.is_null() || idx >= N_PARAMS {
            return kInvalidArgument;
        }
        let text = unsafe { read_utf16(string) };
        match synth::parse_value(idx, &text) {
            Some(v) => {
                unsafe {
                    *value_normalized = v;
                }
                kResultOk
            }
            None => kResultFalse,
        }
    }

    unsafe fn normalizedParamToPlain(
        &self,
        id: ParamID,
        value_normalized: ParamValue,
    ) -> ParamValue {
        let idx = id as usize;
        if idx >= N_PARAMS {
            return value_normalized;
        }
        synth::norm_to_plain(idx, value_normalized)
    }

    unsafe fn plainParamToNormalized(&self, id: ParamID, plain_value: ParamValue) -> ParamValue {
        let idx = id as usize;
        if idx >= N_PARAMS {
            return plain_value;
        }
        synth::plain_to_norm(idx, plain_value)
    }

    unsafe fn getParamNormalized(&self, id: ParamID) -> ParamValue {
        let idx = id as usize;
        if idx >= N_PARAMS {
            return 0.0;
        }
        self.params.get_norm(idx)
    }

    unsafe fn setParamNormalized(&self, id: ParamID, value: ParamValue) -> tresult {
        let idx = id as usize;
        if idx >= N_PARAMS {
            return kInvalidArgument;
        }
        self.params.set_norm(idx, value);
        kResultOk
    }

    unsafe fn setComponentHandler(&self, handler: *mut IComponentHandler) -> tresult {
        let ptr = unsafe { ComRef::<IComponentHandler>::from_raw(handler) }.map(|r| r.to_com_ptr());
        if let Ok(mut guard) = self.handler.lock() {
            *guard = ptr;
        }
        kResultOk
    }

    unsafe fn createView(&self, _name: FIDString) -> *mut IPlugView {
        // Rendered by Enableaton's GPUI Device panel.
        std::ptr::null_mut()
    }
}

impl IUnitInfoTrait for WavetablePlugin {
    unsafe fn getUnitCount(&self) -> int32 {
        UNITS.len() as int32
    }

    unsafe fn getUnitInfo(&self, unit_index: int32, info: *mut UnitInfo) -> tresult {
        if info.is_null() || unit_index < 0 || (unit_index as usize) >= UNITS.len() {
            return kInvalidArgument;
        }
        let u = &UNITS[unit_index as usize];
        let info = unsafe { &mut *info };
        info.id = u.id;
        info.parentUnitId = if u.parent_id < 0 {
            kNoParentUnitId
        } else {
            u.parent_id
        };
        write_utf16(&mut info.name, u.name);
        info.programListId = kNoProgramListId;
        kResultOk
    }

    unsafe fn getProgramListCount(&self) -> int32 {
        0
    }

    unsafe fn getProgramListInfo(
        &self,
        _list_index: int32,
        _info: *mut ProgramListInfo,
    ) -> tresult {
        kInvalidArgument
    }

    unsafe fn getProgramName(
        &self,
        _list_id: ProgramListID,
        _program_index: int32,
        _name: *mut String128,
    ) -> tresult {
        kInvalidArgument
    }

    unsafe fn getProgramInfo(
        &self,
        _list_id: ProgramListID,
        _program_index: int32,
        _attribute_id: vst3::Steinberg::Vst::CString,
        _attribute_value: *mut String128,
    ) -> tresult {
        kNotImplemented
    }

    unsafe fn hasProgramPitchNames(
        &self,
        _list_id: ProgramListID,
        _program_index: int32,
    ) -> tresult {
        kResultFalse
    }

    unsafe fn getProgramPitchName(
        &self,
        _list_id: ProgramListID,
        _program_index: int32,
        _midi_pitch: int16,
        _name: *mut String128,
    ) -> tresult {
        kNotImplemented
    }

    unsafe fn getSelectedUnit(&self) -> UnitID {
        kRootUnitId
    }

    unsafe fn selectUnit(&self, _unit_id: UnitID) -> tresult {
        kResultOk
    }

    unsafe fn getUnitByBus(
        &self,
        _media_type: MediaType,
        _dir: BusDirection,
        _bus_index: int32,
        _channel: int32,
        unit_id: *mut UnitID,
    ) -> tresult {
        if unit_id.is_null() {
            return kInvalidArgument;
        }
        unsafe {
            *unit_id = kRootUnitId;
        }
        kResultOk
    }

    unsafe fn setUnitProgramData(
        &self,
        _list_or_unit_id: int32,
        _program_index: int32,
        _data: *mut IBStream,
    ) -> tresult {
        kNotImplemented
    }
}

struct WavetableFactory;

impl Class for WavetableFactory {
    type Interfaces = (IPluginFactory2,);
}

impl IPluginFactoryTrait for WavetableFactory {
    unsafe fn getFactoryInfo(&self, info: *mut PFactoryInfo) -> tresult {
        if info.is_null() {
            return kInvalidArgument;
        }
        let info = unsafe { &mut *info };
        write_ascii(&mut info.vendor, PLUGIN_VENDOR);
        write_ascii(&mut info.url, PLUGIN_URL);
        write_ascii(&mut info.email, PLUGIN_EMAIL);
        info.flags = 16; // kUnicode
        kResultOk
    }

    unsafe fn countClasses(&self) -> int32 {
        1
    }

    unsafe fn getClassInfo(&self, index: int32, info: *mut PClassInfo) -> tresult {
        if info.is_null() || index != 0 {
            return kInvalidArgument;
        }
        let info = unsafe { &mut *info };
        info.cid = WAVETABLE_CID;
        info.cardinality = MANY_INSTANCES;
        write_ascii(&mut info.category, CATEGORY_AUDIO_EFFECT.to_str().unwrap());
        write_ascii(&mut info.name, PLUGIN_NAME);
        kResultOk
    }

    unsafe fn createInstance(
        &self,
        cid: FIDString,
        iid: FIDString,
        obj: *mut *mut c_void,
    ) -> tresult {
        if cid.is_null() || iid.is_null() || obj.is_null() {
            return kInvalidArgument;
        }
        unsafe {
            *obj = std::ptr::null_mut();
        }
        let req_cid = unsafe { std::slice::from_raw_parts(cid.cast::<u8>(), 16) };
        let expected_cid: [u8; 16] = WAVETABLE_CID.map(|b| b as u8);
        if req_cid != expected_cid {
            return kInvalidArgument;
        }

        let req_iid = unsafe { *(iid as *const Guid) };
        let instance = ComWrapper::new(WavetablePlugin::new());
        let unknown = instance.as_com_ref::<IPluginBase>().unwrap();
        if let Some(iface) = unsafe { IPluginBase::query_interface(unknown.as_ptr(), &req_iid) } {
            unsafe {
                *obj = iface;
            }
            kResultOk
        } else {
            kNoInterface
        }
    }
}

impl IPluginFactory2Trait for WavetableFactory {
    unsafe fn getClassInfo2(&self, index: int32, info: *mut PClassInfo2) -> tresult {
        if info.is_null() || index != 0 {
            return kInvalidArgument;
        }
        let info = unsafe { &mut *info };
        info.cid = WAVETABLE_CID;
        info.cardinality = MANY_INSTANCES;
        write_ascii(&mut info.category, CATEGORY_AUDIO_EFFECT.to_str().unwrap());
        write_ascii(&mut info.name, PLUGIN_NAME);
        info.classFlags = 0;
        write_ascii(
            &mut info.subCategories,
            SUBCATEGORIES_SYNTH.to_str().unwrap(),
        );
        write_ascii(&mut info.vendor, PLUGIN_VENDOR);
        write_ascii(&mut info.version, PLUGIN_VERSION);
        write_ascii(&mut info.sdkVersion, SDK_VERSION);
        kResultOk
    }
}

#[unsafe(no_mangle)]
pub extern "system" fn GetPluginFactory() -> *mut c_void {
    let factory = ComWrapper::new(WavetableFactory);
    factory
        .to_com_ptr::<IPluginFactory>()
        .map(|p| p.into_raw().cast::<c_void>())
        .unwrap_or(std::ptr::null_mut())
}

#[cfg(target_os = "macos")]
#[unsafe(no_mangle)]
pub extern "C" fn bundleEntry(_bundle_ref: *mut c_void) -> bool {
    true
}

#[cfg(target_os = "macos")]
#[unsafe(no_mangle)]
pub extern "C" fn bundleExit() -> bool {
    true
}

#[cfg(target_os = "linux")]
#[unsafe(no_mangle)]
pub extern "C" fn ModuleEntry(_shared_library_handle: *mut c_void) -> bool {
    true
}

#[cfg(target_os = "linux")]
#[unsafe(no_mangle)]
pub extern "C" fn ModuleExit() -> bool {
    true
}

#[cfg(target_os = "windows")]
#[unsafe(no_mangle)]
pub extern "system" fn InitDll() -> bool {
    true
}

#[cfg(target_os = "windows")]
#[unsafe(no_mangle)]
pub extern "system" fn ExitDll() -> bool {
    true
}
