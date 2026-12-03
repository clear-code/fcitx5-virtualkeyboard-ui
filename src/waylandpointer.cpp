/*
 * SPDX-FileCopyrightText: 2020-2020 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */

#include "waylandpointer.h"
#include "waylandwindow.h"
#include "wl_surface.h"

namespace fcitx::virtualkeyboardui {

WaylandPointer::WaylandPointer(wayland::WlSeat *seat) {
    capConn_ = seat->capabilities().connect([this, seat](uint32_t caps) {
        if ((caps & WL_SEAT_CAPABILITY_POINTER) && !pointer_) {
            pointer_.reset(seat->getPointer());
            initPointer();
        } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && pointer_) {
            pointer_.reset();
        }

        if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !touch_) {
            touch_.reset(seat->getTouch());
            initTouch();
        } else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && touch_) {
            touch_.reset();
        }
    });
}

void WaylandPointer::initPointer() {
    pointer_->enter().connect([this](uint32_t, wayland::WlSurface *surface,
                                     wl_fixed_t sx, wl_fixed_t sy) {
        auto *window = static_cast<WaylandWindow *>(surface->userData());
        if (!window) {
            return;
        }
        pointerFocus_ = window->watch();
        pointerFocusX_ = wl_fixed_to_int(sx);
        pointerFocusY_ = wl_fixed_to_int(sy);
        window->hover()(pointerFocusX_, pointerFocusY_);
    });
    pointer_->leave().connect([this](uint32_t, wayland::WlSurface *surface) {
        if (auto *window = pointerFocus_.get()) {
            if (window->surface() == surface) {
                pointerFocus_.unwatch();
                window->leave()();
            }
        }
    });
    pointer_->motion().connect([this](uint32_t, wl_fixed_t sx, wl_fixed_t sy) {
        if (auto *window = pointerFocus_.get()) {
            pointerFocusX_ = wl_fixed_to_int(sx);
            pointerFocusY_ = wl_fixed_to_int(sy);
            window->hover()(pointerFocusX_, pointerFocusY_);
        }
    });
    pointer_->button().connect(
        [this](uint32_t, uint32_t, uint32_t button, uint32_t state) {
            if (auto *window = pointerFocus_.get()) {
                window->click()(pointerFocusX_, pointerFocusY_, button, state);
            }
        });
    pointer_->axis().connect([this](uint32_t, uint32_t axis, wl_fixed_t value) {
        if (auto *window = pointerFocus_.get()) {
            window->axis()(pointerFocusX_, pointerFocusY_, axis, value);
        }
    });
}

void WaylandPointer::initTouch() {
    // Only wl_touch.down names a surface. The later events of a contact go to
    // the window recorded for it by the dispatcher, which holds every one of
    // them as a weak reference: a notification may destroy a window, and no
    // later use of it happens through a raw pointer.
    touch_->down().connect([this](uint32_t, uint32_t,
                                  wayland::WlSurface *surface, int id,
                                  wl_fixed_t sx, wl_fixed_t sy) {
        auto *window = static_cast<WaylandWindow *>(surface->userData());
        touchDispatch_.down(window, id, wl_fixed_to_int(sx),
                            wl_fixed_to_int(sy));
    });
    touch_->up().connect([this](uint32_t, uint32_t, int id) {
        touchDispatch_.up(id);
    });
    touch_->motion().connect(
        [this](uint32_t, int id, wl_fixed_t sx, wl_fixed_t sy) {
            touchDispatch_.motion(id, wl_fixed_to_int(sx),
                                  wl_fixed_to_int(sy));
        });
    touch_->cancel().connect([this]() { touchDispatch_.cancel(); });
}

} // namespace fcitx::virtualkeyboardui
