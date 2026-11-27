use std::mem::ManuallyDrop;

use vst3::Steinberg::{FIDString, IPlugFrame, IPlugView, IPlugViewTrait, ViewRect, kResultOk};
use vst3::{ComPtr, ComWrapper};

use super::host_impl::HostPlugFrame;
use super::instance::Vst3Plugin;

#[cfg(target_os = "linux")]
mod linux;
#[cfg(target_os = "macos")]
mod macos;
#[cfg(target_os = "windows")]
mod windows;

#[cfg(target_os = "linux")]
use linux as platform;
#[cfg(target_os = "macos")]
use macos as platform;
#[cfg(target_os = "windows")]
use windows as platform;

pub struct Vst3EditorWindow {
    // Declare `view` before `platform` and drop it explicitly after `removed()`.
    view: ManuallyDrop<ComPtr<IPlugView>>,
    frame: ComWrapper<HostPlugFrame>,
    platform: platform::PlatformEditorWindow,
}

impl Vst3EditorWindow {
    pub fn open(plugin: &Vst3Plugin, title: &str) -> Result<Self, String> {
        let view = plugin
            .create_editor_view()
            .ok_or_else(|| format!("{} has no native GUI editor", plugin.plugin_name()))?;

        let platform_type: FIDString = platform::platform_type();
        if unsafe { view.isPlatformTypeSupported(platform_type) } != kResultOk {
            return Err(format!(
                "{} does not support this platform's native view",
                plugin.plugin_name()
            ));
        }

        let mut rect = ViewRect {
            left: 0,
            top: 0,
            right: 800,
            bottom: 600,
        };
        if unsafe { view.getSize(&mut rect) } != kResultOk {
            rect = ViewRect {
                left: 0,
                top: 0,
                right: 800,
                bottom: 600,
            };
        }
        let width = (rect.right - rect.left).max(120);
        let height = (rect.bottom - rect.top).max(120);
        let resizable = unsafe { view.canResize() } == kResultOk;

        let frame = ComWrapper::new(HostPlugFrame::new());
        if let Some(frame_ref) = frame.as_com_ref::<IPlugFrame>() {
            unsafe {
                view.setFrame(frame_ref.as_ptr());
            }
        }

        let platform =
            platform::PlatformEditorWindow::create(title, width, height, resizable, view.as_ptr())?;

        let attach_res = unsafe { view.attached(platform.native_handle(), platform_type) };
        if attach_res != kResultOk {
            unsafe {
                view.setFrame(std::ptr::null_mut());
            }
            return Err(format!(
                "IPlugView::attached failed for {} (error {attach_res})",
                plugin.plugin_name()
            ));
        }

        let mut initial_rect = ViewRect {
            left: 0,
            top: 0,
            right: width,
            bottom: height,
        };
        unsafe {
            view.onSize(&mut initial_rect);
        }

        platform.show();

        Ok(Self {
            view: ManuallyDrop::new(view),
            frame,
            platform,
        })
    }

    /// Returns `false` if the user closed the editor window.
    pub fn poll(&mut self) -> bool {
        if let Some(req) = self.frame.take_resize() {
            self.platform.resize(req.width, req.height);
        }
        self.platform.poll(&self.view, &self.frame)
    }

    pub fn bring_to_front(&self) {
        self.platform.show();
    }
}

impl Drop for Vst3EditorWindow {
    fn drop(&mut self) {
        #[cfg(target_os = "macos")]
        self.platform.detach();
        unsafe {
            self.view.removed();
            self.view.setFrame(std::ptr::null_mut());
            ManuallyDrop::drop(&mut self.view);
        }
    }
}
