use std::ffi::{c_int, c_void};
use std::time::Instant;

use vst3::Steinberg::Linux::{IEventHandlerTrait, ITimerHandlerTrait};
use vst3::Steinberg::{
    FIDString, IPlugView, IPlugViewTrait, ViewRect, kPlatformTypeX11EmbedWindowID,
};
use vst3::{ComPtr, ComWrapper};
use x11rb::COPY_DEPTH_FROM_PARENT;
use x11rb::connection::Connection;
use x11rb::protocol::Event;
use x11rb::protocol::xproto::{
    Atom, AtomEnum, ConfigureWindowAux, ConnectionExt, CreateWindowAux, EventMask, PropMode,
    Window, WindowClass,
};
use x11rb::rust_connection::RustConnection;
use x11rb::wrapper::ConnectionExt as _;

use crate::vst3::host_impl::HostPlugFrame;

#[repr(C)]
struct PollFd {
    fd: c_int,
    events: i16,
    revents: i16,
}

const POLLIN: i16 = 1;

unsafe extern "C" {
    fn poll(fds: *mut PollFd, nfds: usize, timeout: c_int) -> c_int;
}

pub fn platform_type() -> FIDString {
    kPlatformTypeX11EmbedWindowID
}

pub struct PlatformEditorWindow {
    conn: RustConnection,
    window_id: Window,
    wm_delete_window: Atom,
    closed: bool,
}

impl PlatformEditorWindow {
    pub fn create(
        title: &str,
        width: i32,
        height: i32,
        resizable: bool,
        _view_ptr: *mut IPlugView,
    ) -> Result<Self, String> {
        let (conn, screen_num) =
            x11rb::connect(None).map_err(|e| format!("failed to connect to X11 display: {e}"))?;
        let screen = conn
            .setup()
            .roots
            .get(screen_num)
            .ok_or_else(|| "missing X11 root screen".to_string())?;

        let window_id = conn
            .generate_id()
            .map_err(|e| format!("X11 generate_id failed: {e}"))?;

        let aux = CreateWindowAux::new()
            .background_pixel(screen.black_pixel)
            .event_mask(EventMask::STRUCTURE_NOTIFY);

        conn.create_window(
            COPY_DEPTH_FROM_PARENT,
            window_id,
            screen.root,
            0,
            0,
            width.max(100) as u16,
            height.max(100) as u16,
            0,
            WindowClass::INPUT_OUTPUT,
            0,
            &aux,
        )
        .map_err(|e| format!("X11 create_window failed: {e}"))?;

        let _ = conn.change_property8(
            PropMode::REPLACE,
            window_id,
            AtomEnum::WM_NAME,
            AtomEnum::STRING,
            title.as_bytes(),
        );

        if let (Some(wm_protocols), Some(wm_delete)) = (
            conn.intern_atom(false, b"WM_PROTOCOLS")
                .ok()
                .and_then(|c| c.reply().ok())
                .map(|r| r.atom),
            conn.intern_atom(false, b"WM_DELETE_WINDOW")
                .ok()
                .and_then(|c| c.reply().ok())
                .map(|r| r.atom),
        ) {
            let _ = conn.change_property32(
                PropMode::REPLACE,
                window_id,
                wm_protocols,
                AtomEnum::ATOM,
                &[wm_delete],
            );
            if !resizable {
                // PMinSize | PMaxSize (bits 4 | 5 = 48) in WM_SIZE_HINTS (18 u32s).
                let mut hints = [0_u32; 18];
                hints[0] = (1 << 4) | (1 << 5);
                hints[5] = width.max(100) as u32;
                hints[6] = height.max(100) as u32;
                hints[7] = width.max(100) as u32;
                hints[8] = height.max(100) as u32;
                let _ = conn.change_property32(
                    PropMode::REPLACE,
                    window_id,
                    AtomEnum::WM_NORMAL_HINTS,
                    AtomEnum::WM_SIZE_HINTS,
                    &hints,
                );
            }
            let _ = conn.flush();
            return Ok(Self {
                conn,
                window_id,
                wm_delete_window: wm_delete,
                closed: false,
            });
        }

        let _ = conn.flush();
        Ok(Self {
            conn,
            window_id,
            wm_delete_window: 0,
            closed: false,
        })
    }

    pub fn native_handle(&self) -> *mut c_void {
        (self.window_id as usize) as *mut c_void
    }

    pub fn show(&self) {
        let _ = self.conn.map_window(self.window_id);
        let _ = self.conn.flush();
    }

    pub fn resize(&self, width: i32, height: i32) {
        let aux = ConfigureWindowAux::new()
            .width(width.max(100) as u32)
            .height(height.max(100) as u32);
        let _ = self.conn.configure_window(self.window_id, &aux);
        let _ = self.conn.flush();
    }

    pub fn poll(&mut self, view: &ComPtr<IPlugView>, frame: &ComWrapper<HostPlugFrame>) -> bool {
        while let Ok(Some(event)) = self.conn.poll_for_event() {
            match event {
                Event::ClientMessage(msg) => {
                    if self.wm_delete_window != 0
                        && msg.data.as_data32()[0] == self.wm_delete_window
                    {
                        self.closed = true;
                    }
                }
                Event::DestroyNotify(ev) if ev.window == self.window_id => {
                    self.closed = true;
                }
                Event::ConfigureNotify(ev) if ev.window == self.window_id => {
                    let mut rect = ViewRect {
                        left: 0,
                        top: 0,
                        right: ev.width as i32,
                        bottom: ev.height as i32,
                    };
                    unsafe {
                        view.onSize(&mut rect);
                    }
                }
                _ => {}
            }
        }

        if let Ok(fds) = frame.fds.lock()
            && !fds.is_empty()
        {
            let mut pollfds: Vec<PollFd> = fds
                .iter()
                .map(|e| PollFd {
                    fd: e.fd,
                    events: POLLIN,
                    revents: 0,
                })
                .collect();
            let ready = unsafe { poll(pollfds.as_mut_ptr(), pollfds.len(), 0) };
            if ready > 0 {
                for (pfd, entry) in pollfds.iter().zip(fds.iter()) {
                    if (pfd.revents & POLLIN) != 0 {
                        unsafe {
                            entry.handler.onFDIsSet(entry.fd);
                        }
                    }
                }
            }
        }

        if let Ok(mut timers) = frame.timers.lock() {
            let now = Instant::now();
            for t in timers.iter_mut() {
                if now.duration_since(t.last_fired).as_millis() as u64 >= t.interval_ms {
                    t.last_fired = now;
                    unsafe {
                        t.handler.onTimer();
                    }
                }
            }
        }

        !self.closed
    }
}

impl Drop for PlatformEditorWindow {
    fn drop(&mut self) {
        let _ = self.conn.destroy_window(self.window_id);
        let _ = self.conn.flush();
    }
}
