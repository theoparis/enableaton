use std::cell::UnsafeCell;
use std::collections::HashMap;
use std::ffi::{CStr, CString, c_void};
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering};
use std::sync::{Arc, Mutex};

use vst3::Steinberg::Vst::{
    Event, IAttributeList, IAttributeList_::AttrID, IAttributeListTrait, IComponentHandler,
    IComponentHandlerTrait, IEventList, IEventListTrait, IHostApplication, IHostApplicationTrait,
    IMessage, IMessageTrait, IParamValueQueue, IParamValueQueueTrait, IParameterChanges,
    IParameterChangesTrait, ParamID, ParamValue, RestartFlags_, String128, TChar,
};
use vst3::Steinberg::{
    FIDString, IBStream, IBStream_::IStreamSeekMode_, IBStreamTrait, IPlugFrame, IPlugFrameTrait,
    IPlugView, TUID, ViewRect, int32, int64, kInvalidArgument, kNoInterface, kNotImplemented,
    kResultFalse, kResultOk, tresult, uint32,
};
use vst3::com_scrape_types::{Guid, Unknown};
use vst3::{Class, ComWrapper, Interface};

use super::util::str_to_utf16_buf;

// ── HostMessage & HostAttributeList ───────────────────────────────────────────

enum AttrVal {
    Int(int64),
    Float(f64),
    Str(Vec<u16>),
    Bin(Vec<u8>),
}

pub struct HostAttributeList {
    attrs: Mutex<HashMap<String, AttrVal>>,
}

impl HostAttributeList {
    fn new() -> Self {
        Self {
            attrs: Mutex::new(HashMap::new()),
        }
    }
}

impl Class for HostAttributeList {
    type Interfaces = (IAttributeList,);
}

unsafe fn attr_key(id: AttrID) -> Option<String> {
    if id.is_null() {
        None
    } else {
        Some(unsafe { CStr::from_ptr(id) }.to_string_lossy().into_owned())
    }
}

impl IAttributeListTrait for HostAttributeList {
    unsafe fn setInt(&self, id: AttrID, value: int64) -> tresult {
        let Some(k) = (unsafe { attr_key(id) }) else {
            return kInvalidArgument;
        };
        if let Ok(mut m) = self.attrs.lock() {
            m.insert(k, AttrVal::Int(value));
            kResultOk
        } else {
            kResultFalse
        }
    }

    unsafe fn getInt(&self, id: AttrID, value: *mut int64) -> tresult {
        if value.is_null() {
            return kInvalidArgument;
        }
        let Some(k) = (unsafe { attr_key(id) }) else {
            return kInvalidArgument;
        };
        if let Ok(m) = self.attrs.lock()
            && let Some(AttrVal::Int(v)) = m.get(&k)
        {
            unsafe {
                *value = *v;
            }
            return kResultOk;
        }
        kResultFalse
    }

    unsafe fn setFloat(&self, id: AttrID, value: f64) -> tresult {
        let Some(k) = (unsafe { attr_key(id) }) else {
            return kInvalidArgument;
        };
        if let Ok(mut m) = self.attrs.lock() {
            m.insert(k, AttrVal::Float(value));
            kResultOk
        } else {
            kResultFalse
        }
    }

    unsafe fn getFloat(&self, id: AttrID, value: *mut f64) -> tresult {
        if value.is_null() {
            return kInvalidArgument;
        }
        let Some(k) = (unsafe { attr_key(id) }) else {
            return kInvalidArgument;
        };
        if let Ok(m) = self.attrs.lock()
            && let Some(AttrVal::Float(v)) = m.get(&k)
        {
            unsafe {
                *value = *v;
            }
            return kResultOk;
        }
        kResultFalse
    }

    unsafe fn setString(&self, id: AttrID, string: *const TChar) -> tresult {
        if string.is_null() {
            return kInvalidArgument;
        }
        let Some(k) = (unsafe { attr_key(id) }) else {
            return kInvalidArgument;
        };
        let mut len = 0usize;
        while unsafe { *string.add(len) } != 0 {
            len += 1;
        }
        let slice = unsafe { std::slice::from_raw_parts(string, len + 1) };
        if let Ok(mut m) = self.attrs.lock() {
            m.insert(k, AttrVal::Str(slice.to_vec()));
            kResultOk
        } else {
            kResultFalse
        }
    }

    unsafe fn getString(&self, id: AttrID, string: *mut TChar, size_in_bytes: uint32) -> tresult {
        if string.is_null() || size_in_bytes < 2 {
            return kInvalidArgument;
        }
        let Some(k) = (unsafe { attr_key(id) }) else {
            return kInvalidArgument;
        };
        if let Ok(m) = self.attrs.lock()
            && let Some(AttrVal::Str(v)) = m.get(&k)
        {
            let max_chars = (size_in_bytes as usize) / std::mem::size_of::<TChar>();
            let n = v.len().min(max_chars);
            unsafe {
                std::ptr::copy_nonoverlapping(v.as_ptr(), string, n);
                if n > 0 {
                    *string.add(n - 1) = 0;
                }
            }
            return kResultOk;
        }
        kResultFalse
    }

    unsafe fn setBinary(&self, id: AttrID, data: *const c_void, size_in_bytes: uint32) -> tresult {
        if data.is_null() && size_in_bytes > 0 {
            return kInvalidArgument;
        }
        let Some(k) = (unsafe { attr_key(id) }) else {
            return kInvalidArgument;
        };
        let bytes = if size_in_bytes == 0 {
            Vec::new()
        } else {
            unsafe { std::slice::from_raw_parts(data.cast::<u8>(), size_in_bytes as usize) }
                .to_vec()
        };
        if let Ok(mut m) = self.attrs.lock() {
            m.insert(k, AttrVal::Bin(bytes));
            kResultOk
        } else {
            kResultFalse
        }
    }

    unsafe fn getBinary(
        &self,
        id: AttrID,
        data: *mut *const c_void,
        size_in_bytes: *mut uint32,
    ) -> tresult {
        if data.is_null() || size_in_bytes.is_null() {
            return kInvalidArgument;
        }
        let Some(k) = (unsafe { attr_key(id) }) else {
            return kInvalidArgument;
        };
        if let Ok(m) = self.attrs.lock()
            && let Some(AttrVal::Bin(v)) = m.get(&k)
        {
            unsafe {
                *data = v.as_ptr().cast::<c_void>();
                *size_in_bytes = v.len() as uint32;
            }
            return kResultOk;
        }
        kResultFalse
    }
}

pub struct HostMessage {
    msg_id: Mutex<CString>,
    attrs: ComWrapper<HostAttributeList>,
}

impl HostMessage {
    fn new() -> Self {
        Self {
            msg_id: Mutex::new(CString::default()),
            attrs: ComWrapper::new(HostAttributeList::new()),
        }
    }
}

impl Class for HostMessage {
    type Interfaces = (IMessage,);
}

impl IMessageTrait for HostMessage {
    unsafe fn getMessageID(&self) -> FIDString {
        // Return a stable pointer for the lifetime of the CString; callers copy or use it immediately.
        if let Ok(guard) = self.msg_id.lock() {
            guard.as_ptr()
        } else {
            c"".as_ptr()
        }
    }

    unsafe fn setMessageID(&self, id: FIDString) {
        if id.is_null() {
            return;
        }
        let cstr = unsafe { CStr::from_ptr(id) }.to_owned();
        if let Ok(mut guard) = self.msg_id.lock() {
            *guard = cstr;
        }
    }

    unsafe fn getAttributes(&self) -> *mut IAttributeList {
        self.attrs
            .as_com_ref::<IAttributeList>()
            .map(|r| r.as_ptr())
            .unwrap_or(std::ptr::null_mut())
    }
}

// ── HostApplication ───────────────────────────────────────────────────────────

pub struct HostApplication;

impl Class for HostApplication {
    type Interfaces = (IHostApplication,);
}

impl IHostApplicationTrait for HostApplication {
    unsafe fn getName(&self, name: *mut String128) -> tresult {
        if name.is_null() {
            return kInvalidArgument;
        }
        let buf = unsafe { &mut *name };
        str_to_utf16_buf("Enableaton", buf);
        kResultOk
    }

    unsafe fn createInstance(
        &self,
        cid: *mut TUID,
        iid: *mut TUID,
        obj: *mut *mut c_void,
    ) -> tresult {
        if obj.is_null() {
            return kInvalidArgument;
        }
        unsafe {
            *obj = std::ptr::null_mut();
        }
        if cid.is_null() || iid.is_null() {
            return kInvalidArgument;
        }
        let req_cid = unsafe { *(cid as *const Guid) };
        if req_cid == IMessage::IID {
            let req_iid = unsafe { *(iid as *const Guid) };
            let msg = ComWrapper::new(HostMessage::new());
            let ptr = msg.as_com_ref::<IMessage>().unwrap().as_ptr();
            if let Some(iface) = unsafe { IMessage::query_interface(ptr, &req_iid) } {
                unsafe {
                    *obj = iface;
                }
                return kResultOk;
            }
            return kNoInterface;
        }
        kNotImplemented
    }
}

// ── HostComponentHandler ──────────────────────────────────────────────────────

#[derive(Clone, Copy)]
pub struct PendingParamChange {
    pub id: ParamID,
    pub norm_value: f64,
}

pub struct HostComponentHandler {
    param_ids: Vec<ParamID>,
    cached_norms: Arc<Vec<AtomicU32>>,
    audio_param_queue: Arc<Mutex<Vec<PendingParamChange>>>,
    ui_dirty: Arc<AtomicBool>,
    resync_params: Arc<AtomicBool>,
}

impl HostComponentHandler {
    pub fn new(
        param_ids: Vec<ParamID>,
        cached_norms: Arc<Vec<AtomicU32>>,
        audio_param_queue: Arc<Mutex<Vec<PendingParamChange>>>,
        ui_dirty: Arc<AtomicBool>,
        resync_params: Arc<AtomicBool>,
    ) -> Self {
        Self {
            param_ids,
            cached_norms,
            audio_param_queue,
            ui_dirty,
            resync_params,
        }
    }
}

impl Class for HostComponentHandler {
    type Interfaces = (IComponentHandler,);
}

impl IComponentHandlerTrait for HostComponentHandler {
    unsafe fn beginEdit(&self, _id: ParamID) -> tresult {
        kResultOk
    }

    unsafe fn performEdit(&self, id: ParamID, value_normalized: ParamValue) -> tresult {
        let clamped = value_normalized.clamp(0.0, 1.0);
        if let Some(idx) = self.param_ids.iter().position(|&pid| pid == id) {
            self.cached_norms[idx].store((clamped as f32).to_bits(), Ordering::Relaxed);
        }
        if let Ok(mut q) = self.audio_param_queue.lock() {
            q.push(PendingParamChange {
                id,
                norm_value: clamped,
            });
        }
        self.ui_dirty.store(true, Ordering::Relaxed);
        kResultOk
    }

    unsafe fn endEdit(&self, _id: ParamID) -> tresult {
        kResultOk
    }

    unsafe fn restartComponent(&self, flags: int32) -> tresult {
        const RESYNC_MASK: i32 =
            RestartFlags_::kParamValuesChanged | RestartFlags_::kReloadComponent;
        if (flags & RESYNC_MASK) != 0 {
            self.resync_params.store(true, Ordering::Relaxed);
            self.ui_dirty.store(true, Ordering::Relaxed);
        }
        kResultOk
    }
}

// ── HostEventList ─────────────────────────────────────────────────────────────

pub struct HostEventList {
    events: UnsafeCell<Vec<Event>>,
}

unsafe impl Send for HostEventList {}
unsafe impl Sync for HostEventList {}

impl HostEventList {
    pub fn new() -> Self {
        Self {
            events: UnsafeCell::new(Vec::with_capacity(32)),
        }
    }

    pub fn clear(&self) {
        unsafe { (*self.events.get()).clear() };
    }

    pub fn push(&self, event: Event) {
        unsafe { (*self.events.get()).push(event) };
    }
}

impl Class for HostEventList {
    type Interfaces = (IEventList,);
}

impl IEventListTrait for HostEventList {
    unsafe fn getEventCount(&self) -> int32 {
        unsafe { (*self.events.get()).len() as int32 }
    }

    unsafe fn getEvent(&self, index: int32, e: *mut Event) -> tresult {
        if e.is_null() || index < 0 {
            return kInvalidArgument;
        }
        let events = unsafe { &*self.events.get() };
        let Some(src) = events.get(index as usize) else {
            return kInvalidArgument;
        };
        unsafe {
            *e = *src;
        }
        kResultOk
    }

    unsafe fn addEvent(&self, e: *mut Event) -> tresult {
        if e.is_null() {
            return kInvalidArgument;
        }
        unsafe { (*self.events.get()).push(*e) };
        kResultOk
    }
}

// ── HostParameterChanges & HostParamValueQueue ────────────────────────────────

struct ParamPoint {
    sample_offset: int32,
    value: ParamValue,
}

pub struct HostParamValueQueue {
    id: UnsafeCell<ParamID>,
    points: UnsafeCell<Vec<ParamPoint>>,
}

unsafe impl Send for HostParamValueQueue {}
unsafe impl Sync for HostParamValueQueue {}

impl HostParamValueQueue {
    fn new(id: ParamID) -> Self {
        Self {
            id: UnsafeCell::new(id),
            points: UnsafeCell::new(Vec::with_capacity(4)),
        }
    }
}

impl Class for HostParamValueQueue {
    type Interfaces = (IParamValueQueue,);
}

impl IParamValueQueueTrait for HostParamValueQueue {
    unsafe fn getParameterId(&self) -> ParamID {
        unsafe { *self.id.get() }
    }

    unsafe fn getPointCount(&self) -> int32 {
        unsafe { (*self.points.get()).len() as int32 }
    }

    unsafe fn getPoint(
        &self,
        index: int32,
        sample_offset: *mut int32,
        value: *mut ParamValue,
    ) -> tresult {
        if index < 0 || sample_offset.is_null() || value.is_null() {
            return kInvalidArgument;
        }
        let points = unsafe { &*self.points.get() };
        let Some(p) = points.get(index as usize) else {
            return kInvalidArgument;
        };
        unsafe {
            *sample_offset = p.sample_offset;
            *value = p.value;
        }
        kResultOk
    }

    unsafe fn addPoint(
        &self,
        sample_offset: int32,
        value: ParamValue,
        index: *mut int32,
    ) -> tresult {
        let points = unsafe { &mut *self.points.get() };
        let idx = points.len() as int32;
        points.push(ParamPoint {
            sample_offset,
            value,
        });
        if !index.is_null() {
            unsafe {
                *index = idx;
            }
        }
        kResultOk
    }
}

pub struct HostParameterChanges {
    queues: UnsafeCell<Vec<ComWrapper<HostParamValueQueue>>>,
}

unsafe impl Send for HostParameterChanges {}
unsafe impl Sync for HostParameterChanges {}

impl HostParameterChanges {
    pub fn new() -> Self {
        Self {
            queues: UnsafeCell::new(Vec::with_capacity(16)),
        }
    }

    pub fn clear(&self) {
        unsafe { (*self.queues.get()).clear() };
    }

    pub fn push_change(&self, id: ParamID, sample_offset: int32, norm_value: f64) {
        let queues = unsafe { &mut *self.queues.get() };
        for q in queues.iter() {
            let q_ref = q.as_com_ref::<IParamValueQueue>().unwrap();
            if unsafe { q_ref.getParameterId() } == id {
                let mut idx = 0;
                unsafe { q_ref.addPoint(sample_offset, norm_value, &mut idx) };
                return;
            }
        }
        let q = ComWrapper::new(HostParamValueQueue::new(id));
        let q_ref = q.as_com_ref::<IParamValueQueue>().unwrap();
        let mut idx = 0;
        unsafe { q_ref.addPoint(sample_offset, norm_value, &mut idx) };
        queues.push(q);
    }
}

impl Class for HostParameterChanges {
    type Interfaces = (IParameterChanges,);
}

impl IParameterChangesTrait for HostParameterChanges {
    unsafe fn getParameterCount(&self) -> int32 {
        unsafe { (*self.queues.get()).len() as int32 }
    }

    unsafe fn getParameterData(&self, index: int32) -> *mut IParamValueQueue {
        if index < 0 {
            return std::ptr::null_mut();
        }
        let queues = unsafe { &*self.queues.get() };
        queues
            .get(index as usize)
            .and_then(|q| q.as_com_ref::<IParamValueQueue>())
            .map(|r| r.as_ptr())
            .unwrap_or(std::ptr::null_mut())
    }

    unsafe fn addParameterData(
        &self,
        id: *const ParamID,
        index: *mut int32,
    ) -> *mut IParamValueQueue {
        if id.is_null() {
            return std::ptr::null_mut();
        }
        let param_id = unsafe { *id };
        let queues = unsafe { &mut *self.queues.get() };
        let idx = queues.len() as int32;
        let q = ComWrapper::new(HostParamValueQueue::new(param_id));
        let ptr = q.as_com_ref::<IParamValueQueue>().unwrap().as_ptr();
        queues.push(q);
        if !index.is_null() {
            unsafe {
                *index = idx;
            }
        }
        ptr
    }
}

// ── MemoryStream (IBStream) ───────────────────────────────────────────────────

struct StreamState {
    data: Vec<u8>,
    pos: usize,
}

pub struct MemoryStream {
    state: Mutex<StreamState>,
}

impl MemoryStream {
    pub fn new() -> Self {
        Self {
            state: Mutex::new(StreamState {
                data: Vec::new(),
                pos: 0,
            }),
        }
    }

    pub fn rewind(&self) {
        if let Ok(mut s) = self.state.lock() {
            s.pos = 0;
        }
    }
}

impl Class for MemoryStream {
    type Interfaces = (IBStream,);
}

impl IBStreamTrait for MemoryStream {
    unsafe fn read(
        &self,
        buffer: *mut c_void,
        num_bytes: int32,
        num_bytes_read: *mut int32,
    ) -> tresult {
        if buffer.is_null() || num_bytes < 0 {
            return kInvalidArgument;
        }
        let Ok(mut s) = self.state.lock() else {
            return kResultFalse;
        };
        let avail = s.data.len().saturating_sub(s.pos);
        let to_read = (num_bytes as usize).min(avail);
        unsafe {
            std::ptr::copy_nonoverlapping(s.data.as_ptr().add(s.pos), buffer.cast::<u8>(), to_read);
        }
        s.pos += to_read;
        if !num_bytes_read.is_null() {
            unsafe {
                *num_bytes_read = to_read as int32;
            }
        }
        kResultOk
    }

    unsafe fn write(
        &self,
        buffer: *mut c_void,
        num_bytes: int32,
        num_bytes_written: *mut int32,
    ) -> tresult {
        if buffer.is_null() || num_bytes < 0 {
            return kInvalidArgument;
        }
        let Ok(mut s) = self.state.lock() else {
            return kResultFalse;
        };
        let n = num_bytes as usize;
        let end = s.pos + n;
        if end > s.data.len() {
            s.data.resize(end, 0);
        }
        let src = unsafe { std::slice::from_raw_parts(buffer.cast::<u8>(), n) };
        let pos = s.pos;
        s.data[pos..end].copy_from_slice(src);
        s.pos = end;
        if !num_bytes_written.is_null() {
            unsafe {
                *num_bytes_written = n as int32;
            }
        }
        kResultOk
    }

    unsafe fn seek(&self, pos: int64, mode: int32, result: *mut int64) -> tresult {
        let Ok(mut s) = self.state.lock() else {
            return kResultFalse;
        };
        const SEEK_SET: i32 = IStreamSeekMode_::kIBSeekSet as i32;
        const SEEK_CUR: i32 = IStreamSeekMode_::kIBSeekCur as i32;
        const SEEK_END: i32 = IStreamSeekMode_::kIBSeekEnd as i32;
        let new_pos: i64 = match mode {
            SEEK_SET => pos,
            SEEK_CUR => s.pos as i64 + pos,
            SEEK_END => s.data.len() as i64 + pos,
            _ => return kInvalidArgument,
        };
        if new_pos < 0 {
            return kInvalidArgument;
        }
        s.pos = new_pos as usize;
        if !result.is_null() {
            unsafe {
                *result = new_pos;
            }
        }
        kResultOk
    }

    unsafe fn tell(&self, pos: *mut int64) -> tresult {
        if pos.is_null() {
            return kInvalidArgument;
        }
        let Ok(s) = self.state.lock() else {
            return kResultFalse;
        };
        unsafe {
            *pos = s.pos as int64;
        }
        kResultOk
    }
}

// ── HostPlugFrame (IPlugFrame + Linux IRunLoop) ───────────────────────────────

pub struct ResizeRequest {
    pub width: i32,
    pub height: i32,
}

#[cfg(target_os = "linux")]
pub struct LinuxTimerEntry {
    pub handler: vst3::ComPtr<vst3::Steinberg::Linux::ITimerHandler>,
    pub interval_ms: u64,
    pub last_fired: std::time::Instant,
}

#[cfg(target_os = "linux")]
pub struct LinuxFdEntry {
    pub handler: vst3::ComPtr<vst3::Steinberg::Linux::IEventHandler>,
    pub fd: std::ffi::c_int,
}

pub struct HostPlugFrame {
    pub pending_resize: Mutex<Option<ResizeRequest>>,
    #[cfg(target_os = "linux")]
    pub timers: Mutex<Vec<LinuxTimerEntry>>,
    #[cfg(target_os = "linux")]
    pub fds: Mutex<Vec<LinuxFdEntry>>,
}

impl HostPlugFrame {
    pub fn new() -> Self {
        Self {
            pending_resize: Mutex::new(None),
            #[cfg(target_os = "linux")]
            timers: Mutex::new(Vec::new()),
            #[cfg(target_os = "linux")]
            fds: Mutex::new(Vec::new()),
        }
    }

    pub fn take_resize(&self) -> Option<ResizeRequest> {
        self.pending_resize.lock().ok().and_then(|mut g| g.take())
    }
}

#[cfg(not(target_os = "linux"))]
impl Class for HostPlugFrame {
    type Interfaces = (IPlugFrame,);
}

#[cfg(target_os = "linux")]
impl Class for HostPlugFrame {
    type Interfaces = (IPlugFrame, vst3::Steinberg::Linux::IRunLoop);
}

impl IPlugFrameTrait for HostPlugFrame {
    unsafe fn resizeView(&self, _view: *mut IPlugView, new_size: *mut ViewRect) -> tresult {
        if new_size.is_null() {
            return kInvalidArgument;
        }
        let r = unsafe { &*new_size };
        let w = (r.right - r.left).max(100);
        let h = (r.bottom - r.top).max(100);
        if let Ok(mut guard) = self.pending_resize.lock() {
            *guard = Some(ResizeRequest {
                width: w,
                height: h,
            });
        }
        kResultOk
    }
}

#[cfg(target_os = "linux")]
impl vst3::Steinberg::Linux::IRunLoopTrait for HostPlugFrame {
    unsafe fn registerEventHandler(
        &self,
        handler: *mut vst3::Steinberg::Linux::IEventHandler,
        fd: vst3::Steinberg::Linux::FileDescriptor,
    ) -> tresult {
        let Some(ptr) = (unsafe { vst3::ComRef::from_raw(handler) }).map(|r| r.to_com_ptr()) else {
            return kInvalidArgument;
        };
        if let Ok(mut guard) = self.fds.lock() {
            guard.push(LinuxFdEntry { handler: ptr, fd });
        }
        kResultOk
    }

    unsafe fn unregisterEventHandler(
        &self,
        handler: *mut vst3::Steinberg::Linux::IEventHandler,
    ) -> tresult {
        if let Ok(mut guard) = self.fds.lock() {
            guard.retain(|e| e.handler.as_ptr() != handler);
        }
        kResultOk
    }

    unsafe fn registerTimer(
        &self,
        handler: *mut vst3::Steinberg::Linux::ITimerHandler,
        milliseconds: vst3::Steinberg::Linux::TimerInterval,
    ) -> tresult {
        let Some(ptr) = (unsafe { vst3::ComRef::from_raw(handler) }).map(|r| r.to_com_ptr()) else {
            return kInvalidArgument;
        };
        if let Ok(mut guard) = self.timers.lock() {
            guard.push(LinuxTimerEntry {
                handler: ptr,
                interval_ms: milliseconds.max(1),
                last_fired: std::time::Instant::now(),
            });
        }
        kResultOk
    }

    unsafe fn unregisterTimer(
        &self,
        handler: *mut vst3::Steinberg::Linux::ITimerHandler,
    ) -> tresult {
        if let Ok(mut guard) = self.timers.lock() {
            guard.retain(|e| e.handler.as_ptr() != handler);
        }
        kResultOk
    }
}
