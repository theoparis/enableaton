use std::cell::Cell;
use std::ffi::c_void;
use std::rc::Rc;

use objc2::rc::{Allocated, Retained};
use objc2::runtime::ProtocolObject;
use objc2::{DefinedClass, MainThreadOnly, define_class, msg_send};
use objc2_app_kit::{NSBackingStoreType, NSView, NSWindow, NSWindowDelegate, NSWindowStyleMask};
use objc2_foundation::{
    MainThreadMarker, NSNotification, NSObject, NSObjectProtocol, NSPoint, NSRect, NSSize, NSString,
};
use vst3::ComPtr;
use vst3::Steinberg::{FIDString, IPlugView, ViewRect, kPlatformTypeNSView};

use crate::vst3::host_impl::HostPlugFrame;

pub fn platform_type() -> FIDString {
    kPlatformTypeNSView
}

struct DelegateIvars {
    closed: Rc<Cell<bool>>,
    view_ptr: Cell<*mut IPlugView>,
    resizing: Cell<bool>,
}

define_class!(
    // SAFETY: `NSObject` has no subclassing requirements and `EditorWindowDelegate`
    // does not implement `Drop`.
    #[unsafe(super(NSObject))]
    #[thread_kind = MainThreadOnly]
    #[ivars = DelegateIvars]
    struct EditorWindowDelegate;

    unsafe impl NSObjectProtocol for EditorWindowDelegate {}

    unsafe impl NSWindowDelegate for EditorWindowDelegate {
        #[unsafe(method(windowWillClose:))]
        fn window_will_close(&self, _notification: &NSNotification) {
            self.ivars().closed.set(true);
        }

        #[unsafe(method(windowDidBecomeKey:))]
        fn window_did_become_key(&self, _notification: &NSNotification) {
            let vp = self.ivars().view_ptr.get();
            if !vp.is_null() {
                unsafe {
                    let view = &*vp;
                    ((*view.vtbl).onFocus)(vp, 1);
                }
            }
        }

        #[unsafe(method(windowDidResignKey:))]
        fn window_did_resign_key(&self, _notification: &NSNotification) {
            let vp = self.ivars().view_ptr.get();
            if !vp.is_null() {
                unsafe {
                    let view = &*vp;
                    ((*view.vtbl).onFocus)(vp, 0);
                }
            }
        }

        #[unsafe(method(windowDidResize:))]
        fn window_did_resize(&self, notification: &NSNotification) {
            let vp = self.ivars().view_ptr.get();
            if self.ivars().resizing.get() || vp.is_null() {
                return;
            }
            let Some(obj) = notification.object() else {
                return;
            };
            let window: &NSWindow = unsafe { &*(Retained::as_ptr(&obj).cast::<NSWindow>()) };
            let Some(content_view) = window.contentView() else {
                return;
            };
            let bounds = content_view.bounds();
            let mut rect = ViewRect {
                left: 0,
                top: 0,
                right: bounds.size.width.round() as i32,
                bottom: bounds.size.height.round() as i32,
            };
            unsafe {
                let view = &*vp;
                ((*view.vtbl).onSize)(vp, &mut rect);
            }
        }
    }
);

impl EditorWindowDelegate {
    fn new(
        mtm: MainThreadMarker,
        closed: Rc<Cell<bool>>,
        view_ptr: *mut IPlugView,
    ) -> Retained<Self> {
        let this: Allocated<Self> = mtm.alloc();
        let this = this.set_ivars(DelegateIvars {
            closed,
            view_ptr: Cell::new(view_ptr),
            resizing: Cell::new(false),
        });
        unsafe { msg_send![super(this), init] }
    }
}

pub struct PlatformEditorWindow {
    window: Retained<NSWindow>,
    content_view: Retained<NSView>,
    delegate: Retained<EditorWindowDelegate>,
    closed: Rc<Cell<bool>>,
}

impl PlatformEditorWindow {
    pub fn create(
        title: &str,
        width: i32,
        height: i32,
        resizable: bool,
        view_ptr: *mut IPlugView,
    ) -> Result<Self, String> {
        let mtm = MainThreadMarker::new()
            .ok_or_else(|| "VST3 editor window must be opened on the main thread".to_string())?;

        let mut style = NSWindowStyleMask::Titled
            | NSWindowStyleMask::Closable
            | NSWindowStyleMask::Miniaturizable;
        if resizable {
            style |= NSWindowStyleMask::Resizable;
        }

        let rect = NSRect::new(
            NSPoint::new(160.0, 160.0),
            NSSize::new(width as f64, height as f64),
        );

        let window = unsafe {
            NSWindow::initWithContentRect_styleMask_backing_defer(
                NSWindow::alloc(mtm),
                rect,
                style,
                NSBackingStoreType::Buffered,
                false,
            )
        };
        unsafe {
            window.setReleasedWhenClosed(false);
        }
        window.setTitle(&NSString::from_str(title));

        let content_view = window
            .contentView()
            .ok_or_else(|| "NSWindow has no contentView".to_string())?;

        let closed = Rc::new(Cell::new(false));
        let delegate = EditorWindowDelegate::new(mtm, Rc::clone(&closed), view_ptr);
        window.setDelegate(Some(ProtocolObject::from_ref(&*delegate)));

        Ok(Self {
            window,
            content_view,
            delegate,
            closed,
        })
    }

    pub fn native_handle(&self) -> *mut c_void {
        Retained::as_ptr(&self.content_view).cast::<c_void>() as *mut c_void
    }

    pub fn show(&self) {
        self.window.makeKeyAndOrderFront(None);
    }

    pub fn resize(&self, width: i32, height: i32) {
        self.delegate.ivars().resizing.set(true);
        self.window
            .setContentSize(NSSize::new(width.max(100) as f64, height.max(100) as f64));
        self.delegate.ivars().resizing.set(false);
    }

    pub fn poll(
        &self,
        _view: &ComPtr<IPlugView>,
        _frame: &vst3::ComWrapper<HostPlugFrame>,
    ) -> bool {
        !self.closed.get()
    }

    pub fn detach(&self) {
        self.delegate.ivars().view_ptr.set(std::ptr::null_mut());
        self.window.setDelegate(None);
    }
}

impl Drop for PlatformEditorWindow {
    fn drop(&mut self) {
        self.window.setDelegate(None);
        if !self.closed.get() {
            self.window.close();
        }
    }
}
