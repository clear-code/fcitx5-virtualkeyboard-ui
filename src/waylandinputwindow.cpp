/*
 * SPDX-FileCopyrightText: 2017-2017 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "waylandinputwindow.h"
#include "waylandui.h"
#include "waylandwindow.h"
#include "zwp_input_panel_v1.h"

#ifdef __linux__
#include <linux/input-event-codes.h>
#elif __FreeBSD__
#include <dev/evdev/input-event-codes.h>
#else
#define BTN_LEFT 0x110
#endif

namespace fcitx::virtualkeyboardui {

WaylandInputWindow::WaylandInputWindow(WaylandUI *ui)
    : InputWindow(ui->parent()), ui_(ui), window_(ui->newWindow()) {
    window_->createWindow();
    window_->repaint().connect([this]() {
        if (auto *ic = repaintIC_.get()) {
            if (ic->hasFocus()) {
                update(ic);
            }
        }
    });
    window_->click().connect([this](int x, int y, uint32_t button,
                                    uint32_t state) {
        if (hasVirtualKeyboard()) {
            // Work around to correct the position of the pointer.
            // Because the position is updated only on hover(), x & y points old
            // position when the window size is changed while clicking.
            // See also waylandpointer.cpp for more detail.
            // The window type is assumed to be `toplevel` of
            // `zwp_input_panel_surface_v1` which is always placed at certer-
            // bottom of the screen. Please note that this correction is wrong
            // for the window type `overlay_panel`.
            if (window_->width() != widthAtPrevPointerEvent_)
                x += (window_->width() - widthAtPrevPointerEvent_) / 2;
            if (window_->height() != heightAtPrevPointerEvent_)
                y += window_->height() - heightAtPrevPointerEvent_;
        }
        if (button == BTN_LEFT) {
            click(x, y, state == WL_POINTER_BUTTON_STATE_RELEASED);
            repaint();
        }
    });
    window_->hover().connect([this](int x, int y) {
        widthAtPrevPointerEvent_ = window_->width();
        heightAtPrevPointerEvent_ = window_->height();
        if (hover(x, y)) {
            repaint();
        }
    });
    window_->leave().connect([this]() {
        widthAtPrevPointerEvent_ = 0;
        heightAtPrevPointerEvent_ = 0;
        if (hover(-1, -1)) {
            repaint();
        }
    });
    window_->touchDown().connect([this](int x, int y) {
        widthAtPrevPointerEvent_ = window_->width();
        heightAtPrevPointerEvent_ = window_->height();
        click(x, y, false);
        repaint();
    });
    window_->extraTouchDown().connect([this](int x, int y) {
        // A later contact of the same touch sequence presses as usual, but it
        // never starts a key repeat of its own. The repeat of the first
        // contact has already been stopped by the touchCancel notification.
        widthAtPrevPointerEvent_ = window_->width();
        heightAtPrevPointerEvent_ = window_->height();
        click(x, y, false, /*allowRepeat=*/false);
        repaint();
    });
    window_->touchUp().connect([this](int x, int y) {
        if (hasVirtualKeyboard()) {
            // Ditto
            if (window_->width() != widthAtPrevPointerEvent_)
                x += (window_->width() - widthAtPrevPointerEvent_) / 2;
            if (window_->height() != heightAtPrevPointerEvent_)
                y += window_->height() - heightAtPrevPointerEvent_;
        }
        click(x, y, true);
        repaint();
    });
    window_->touchMotion().connect([this](int x, int y) {
        if (hasVirtualKeyboard()) {
            // Ditto
            if (window_->width() != widthAtPrevPointerEvent_)
                x += (window_->width() - widthAtPrevPointerEvent_) / 2;
            if (window_->height() != heightAtPrevPointerEvent_)
                y += window_->height() - heightAtPrevPointerEvent_;
        }
        touchMotion(x, y);
    });
    window_->touchCancel().connect([this]() {
        // A cancelled touch never reaches touchUp(): stop the repeat here.
        cancelKeyRepeat();
    });
    window_->axis().connect([this](int, int, uint32_t axis, wl_fixed_t value) {
        if (axis != WL_POINTER_AXIS_VERTICAL_SCROLL) {
            return;
        }
        scroll_ += value;
        bool triggered = false;
        while (scroll_ >= 2560) {
            scroll_ -= 2560;
            wheel(/*up=*/false);
            triggered = true;
        }
        while (scroll_ <= -2560) {
            scroll_ += 2560;
            wheel(/*up=*/true);
            triggered = true;
        }
        if (triggered) {
            repaint();
        }
    });
    initPanel();
}

WaylandInputWindow::~WaylandInputWindow() {
    // Release the panel surface before the wl_surface it references, and
    // destroy the window (whose signals own the lambdas capturing this)
    // inside the destructor body, before the remaining members.
    resetPanel();
    window_.reset();
}

void WaylandInputWindow::initPanel() {
    if (!panelWanted_) {
        // No input panel surface is needed by the current request; do not
        // recreate the surface just because a global arrived.
        return;
    }
    if (!window_->surface()) {
        window_->createWindow();
        if (!window_->surface()) {
            // The compositor is still missing; retry on its arrival.
            return;
        }
    }
    wayland::WlOutput *output = nullptr;
    if (hasVirtualKeyboard()) {
        // A toplevel panel needs an output. With none bound, release any
        // existing panel and wait: the globalCreated handler retries
        // when an output appears.
        output = ui_->display()->output();
        if (!output) {
            resetPanel();
            return;
        }
    }
    if (panelSurface_ && panelOutput_ == output) {
        return;
    }
    auto panel = ui_->display()->getGlobal<wayland::ZwpInputPanelV1>();
    if (!panel) {
        return;
    }
    // First setup or the selected output changed: rebuild the panel
    // surface for the new selection.
    panelSurface_.reset();
    panelOutput_ = nullptr;
    panelSurface_.reset(panel->getInputPanelSurface(window_->surface()));
    panelOutput_ = output;
    if (output) {
        panelSurface_->setToplevel(output, 0);
    } else {
        panelSurface_->setOverlayPanel();
    }
}

void WaylandInputWindow::resetPanel() {
    panelSurface_.reset();
    panelOutput_ = nullptr;
}

void WaylandInputWindow::update(fcitx::InputContext *ic) {
    const auto oldVisible = visible();
    InputWindow::update(ic);

    // Record only the current request. A panel is needed while the
    // update is for a visible wayland input context; clear a stale
    // request on hide, a null input context, or a non-wayland frontend.
    // Keep it while only a required global is missing, so its arrival
    // retries through initPanel().
    const bool panelWanted =
        ic && visible() && ic->frontend() == std::string_view("wayland");
    panelWanted_ = panelWanted;
    if (!panelWanted) {
        resetPanel();
    }

    if (!oldVisible && !visible()) {
        return;
    }

    if (!visible()) {
        window_->hide();
        window_->destroyWindow();
        return;
    }

    assert(!visible() || ic != nullptr);
    initPanel();
    if (!panelSurface_) {
        return;
    }
    auto pair = sizeHint();
    int width = pair.first, height = pair.second;

    if (width != window_->width() || height != window_->height()) {
        window_->resize(width, height);
    }

    if (auto *surface = window_->prerender()) {
        cairo_t *c = cairo_create(surface);
        cairo_scale(c, window_->scale(), window_->scale());
        paint(c, width, height);
        cairo_destroy(c);
        window_->render();
    } else {
        repaintIC_ = ic->watch();
    }
}

void WaylandInputWindow::repaint() {
    if (!visible()) {
        return;
    }

    if (auto *surface = window_->prerender()) {
        cairo_t *c = cairo_create(surface);
        cairo_scale(c, window_->scale(), window_->scale());
        paint(c, window_->width(), window_->height());
        cairo_destroy(c);
        window_->render();
    }
}

} // namespace fcitx::virtualkeyboardui
