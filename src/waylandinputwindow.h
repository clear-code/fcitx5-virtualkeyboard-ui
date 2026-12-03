/*
 * SPDX-FileCopyrightText: 2017-2017 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_WAYLANDINPUTWINDOW_H_
#define _FCITX_UI_CLASSIC_WAYLANDINPUTWINDOW_H_

#include "inputwindow.h"
#include "zwp_input_panel_surface_v1.h"

namespace fcitx {
namespace virtualkeyboardui {

class WaylandUI;
class WaylandWindow;

class WaylandInputWindow : public InputWindow {
public:
    WaylandInputWindow(WaylandUI *ui);
    ~WaylandInputWindow();

    void initPanel();
    void resetPanel();
    bool hasPanel() const { return panelSurface_ != nullptr; }
    void update(InputContext *ic);
    void repaint();

private:
    /// Repeats start only on the Wayland input window: it has the press and
    /// release pair plus every stop path connected.
    bool repeatInputAllowed() const override { return true; }

    WaylandUI *ui_;
    wl_fixed_t scroll_ = 0;
    std::unique_ptr<wayland::ZwpInputPanelSurfaceV1> panelSurface_;
    // The output passed to setToplevel for the current panelSurface_;
    // nullptr for overlay panels and while no output is bound. Owned by
    // the display's globals, re-selected through initPanel() when it
    // changes.
    wayland::WlOutput *panelOutput_ = nullptr;
    // Current display request: true only while the last update is for a
    // visible wayland input context. Globals arriving while it is false
    // must not recreate a panel; it stays true when only a required
    // global is missing so its arrival can retry.
    bool panelWanted_ = false;
    std::unique_ptr<WaylandWindow> window_;
    TrackableObjectReference<InputContext> repaintIC_;
    int widthAtPrevPointerEvent_ = 0;
    int heightAtPrevPointerEvent_ = 0;
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_WAYLANDINPUTWINDOW_H_
