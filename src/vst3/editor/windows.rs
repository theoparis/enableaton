use std::cell::Cell;
use std::ffi::c_void;
use std::rc::Rc;
use std::sync::Once;

use vst3::ComPtr;
use vst3::Steinberg::{FIDString, IPlugView, ViewRect, kPlatformTypeHWND};
use windows::Win32::Foundation::{HINSTANCE, HWND, LPARAM, LRESULT, RECT, WPARAM};
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::UI::WindowsAndMessaging::{
    AdjustWindowRectEx, CW_USEDEFAULT, CreateWindowExW, DefWindowProcW, DestroyWindow,
    GWLP_USERDATA, GetWindowLongPtrW, RegisterClassW, SW_SHOW, SWP_NOMOVE, SWP_NOZORDER,
    SetWindowLongPtrW, SetWindowPos, ShowWindow, WINDOW_EX_STYLE, WINDOW_STYLE, WM_CLOSE, WM_SIZE,
    WNDCLASSW, WS_CAPTION, WS_MINIMIZEBOX, WS_OVERLAPPEDWINDOW, WS_SYSMENU,
};
use windows::core::PCWSTR;

use crate::vst3::host_impl::HostPlugFrame;

pub fn platform_type() -> FIDString {
    kPlatformTypeHWND
}

struct WindowUserData {
    closed: Rc<Cell<bool>>,
    view_ptr: *mut IPlugView,
    resizing: Cell<bool>,
}

static REGISTER_CLASS: Once = Once::new();
const CLASS_NAME: &[u16] = &[
    b'E' as u16,
    b'n' as u16,
    b'a' as u16,
    b'b' as u16,
    b'l' as u16,
    b'e' as u16,
    b't' as u16,
    b'o' as u16,
    b'n' as u16,
    b'V' as u16,
    b's' as u16,
    b't' as u16,
    b'3' as u16,
    b'E' as u16,
    b'd' as u16,
    b'i' as u16,
    b't' as u16,
    b'o' as u16,
    b'r' as u16,
    0,
];

unsafe extern "system" fn wnd_proc(
    hwnd: HWND,
    msg: u32,
    wparam: WPARAM,
    lparam: LPARAM,
) -> LRESULT {
    let ud_ptr = unsafe { GetWindowLongPtrW(hwnd, GWLP_USERDATA) } as *mut WindowUserData;
    if !ud_ptr.is_null() {
        let ud = unsafe { &*ud_ptr };
        match msg {
            WM_CLOSE => {
                ud.closed.set(true);
                return LRESULT(0);
            }
            WM_SIZE => {
                if !ud.resizing.get() && !ud.view_ptr.is_null() {
                    let w = (lparam.0 & 0xffff) as i32;
                    let h = ((lparam.0 >> 16) & 0xffff) as i32;
                    let mut rect = ViewRect {
                        left: 0,
                        top: 0,
                        right: w,
                        bottom: h,
                    };
                    unsafe {
                        let view = &*ud.view_ptr;
                        ((*view.vtbl).onSize)(ud.view_ptr, &mut rect);
                    }
                }
                return LRESULT(0);
            }
            _ => {}
        }
    }
    unsafe { DefWindowProcW(hwnd, msg, wparam, lparam) }
}

pub struct PlatformEditorWindow {
    hwnd: HWND,
    style: WINDOW_STYLE,
    closed: Rc<Cell<bool>>,
    user_data: *mut WindowUserData,
}

impl PlatformEditorWindow {
    pub fn create(
        title: &str,
        width: i32,
        height: i32,
        resizable: bool,
        view_ptr: *mut IPlugView,
    ) -> Result<Self, String> {
        let hmod = unsafe { GetModuleHandleW(None) }
            .map_err(|e| format!("GetModuleHandleW failed: {e}"))?;
        let hinstance: HINSTANCE = hmod.into();

        REGISTER_CLASS.call_once(|| unsafe {
            let wc = WNDCLASSW {
                lpfnWndProc: Some(wnd_proc),
                hInstance: hinstance,
                lpszClassName: PCWSTR(CLASS_NAME.as_ptr()),
                ..Default::default()
            };
            RegisterClassW(&wc);
        });

        let style = if resizable {
            WS_OVERLAPPEDWINDOW
        } else {
            WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX
        };

        let mut rect = RECT {
            left: 0,
            top: 0,
            right: width.max(100),
            bottom: height.max(100),
        };
        unsafe {
            let _ = AdjustWindowRectEx(&mut rect, style, false, WINDOW_EX_STYLE(0));
        }

        let mut title_w: Vec<u16> = title.encode_utf16().collect();
        title_w.push(0);

        let hwnd = unsafe {
            CreateWindowExW(
                WINDOW_EX_STYLE(0),
                PCWSTR(CLASS_NAME.as_ptr()),
                PCWSTR(title_w.as_ptr()),
                style,
                CW_USEDEFAULT,
                CW_USEDEFAULT,
                rect.right - rect.left,
                rect.bottom - rect.top,
                None,
                None,
                Some(hinstance),
                None,
            )
        }
        .map_err(|e| format!("CreateWindowExW failed: {e}"))?;

        let closed = Rc::new(Cell::new(false));
        let user_data = Box::into_raw(Box::new(WindowUserData {
            closed: Rc::clone(&closed),
            view_ptr,
            resizing: Cell::new(false),
        }));
        unsafe {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, user_data as isize);
        }

        Ok(Self {
            hwnd,
            style,
            closed,
            user_data,
        })
    }

    pub fn native_handle(&self) -> *mut c_void {
        self.hwnd.0
    }

    pub fn show(&self) {
        unsafe {
            let _ = ShowWindow(self.hwnd, SW_SHOW);
        }
    }

    pub fn resize(&self, width: i32, height: i32) {
        let mut rect = RECT {
            left: 0,
            top: 0,
            right: width.max(100),
            bottom: height.max(100),
        };
        unsafe {
            let ud = &*self.user_data;
            ud.resizing.set(true);
            let _ = AdjustWindowRectEx(&mut rect, self.style, false, WINDOW_EX_STYLE(0));
            let _ = SetWindowPos(
                self.hwnd,
                None,
                0,
                0,
                rect.right - rect.left,
                rect.bottom - rect.top,
                SWP_NOMOVE | SWP_NOZORDER,
            );
            ud.resizing.set(false);
        }
    }

    pub fn poll(
        &self,
        _view: &ComPtr<IPlugView>,
        _frame: &vst3::ComWrapper<HostPlugFrame>,
    ) -> bool {
        !self.closed.get()
    }
}

impl Drop for PlatformEditorWindow {
    fn drop(&mut self) {
        unsafe {
            SetWindowLongPtrW(self.hwnd, GWLP_USERDATA, 0);
            let _ = DestroyWindow(self.hwnd);
            drop(Box::from_raw(self.user_data));
        }
    }
}
