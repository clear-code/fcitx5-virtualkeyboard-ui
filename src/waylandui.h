/*
 * SPDX-FileCopyrightText: 2016-2016 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_WAYLANDUI_H_
#define _FCITX_UI_CLASSIC_WAYLANDUI_H_

#include <cairo/cairo.h>
#include "borrowed_display.h"
#include "classicui.h"
#include "config.h"
#include "fcitx-utils/trackableobject.h"
#include "waylandpointer.h"
#include "wl_pointer.h"
#include "wl_seat.h"

#ifdef CAIRO_EGL_FOUND

#include <EGL/egl.h>
#include <wayland-egl.h>

#endif

namespace fcitx {
namespace virtualkeyboardui {

class WaylandWindow;
class WaylandInputWindow;

class WaylandUI : public UIInterface {
public:
    WaylandUI(ClassicUI *parent, const std::string &name, wl_display *display);
    ~WaylandUI();

#ifdef CAIRO_EGL_FOUND

    bool initEGL();
    EGLSurface createEGLSurface(wl_egl_window *window,
                                const EGLint *attrib_list);
    void destroyEGLSurface(EGLSurface surface);
    EGLContext argbCtx() { return argbCtx_; }
    EGLDisplay eglDisplay() { return eglDisplay_; }

    cairo_surface_t *createEGLCairoSurface(EGLSurface surface, int width,
                                           int height);
#endif

    ClassicUI *parent() const { return parent_; }
    const std::string &name() const { return name_; }
    wayland::BorrowedDisplay *display() const { return display_.get(); }
    void update(UserInterfaceComponent component,
                InputContext *inputContext) override;
    void suspend() override;
    void resume() override;
    void setEnableTray(bool) override {}
    void setRepeatSettings(const RepeatSettings &settings) override;
    void cancelKeyRepeat() override;

    std::unique_ptr<WaylandWindow> newWindow();

private:
    void setupInputWindow();
    void maybeCreatePointer();
    void applyPendingUpdate();

    ClassicUI *parent_;
    std::string name_;
    // Borrowed wl_display registry manager. Declared before the objects
    // that use its globals, so it is destroyed after inputWindow_ and
    // pointer_.
    std::unique_ptr<wayland::BorrowedDisplay> display_;
    ScopedConnection panelConn_, panelRemovedConn_;
    // The seat the current pointer_ was created from; nullptr when no
    // pointer exists. Non-selected seats do not affect pointer_.
    wayland::WlSeat *pointerSeat_ = nullptr;
    std::unique_ptr<WaylandPointer> pointer_;
    std::unique_ptr<WaylandInputWindow> inputWindow_;
    // Last input panel update received before the window or panel could
    // be created during the asynchronous initialization; applied once
    // both exist. Trackable, so a destroyed InputContext is simply
    // skipped.
    TrackableObjectReference<InputContext> pendingUpdate_;

    bool hasEgl_ = false;
#ifdef CAIRO_EGL_FOUND
    // EGL stuff
    EGLDisplay eglDisplay_ = nullptr;
    EGLConfig argbConfig_ = nullptr;
    EGLContext argbCtx_ = nullptr;
    cairo_device_t *argbDevice_ = nullptr;
#endif
};
} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_WAYLANDUI_H_
