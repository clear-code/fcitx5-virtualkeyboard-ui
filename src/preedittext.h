/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef FCITX_VIRTUALKEYBOARDUI_PREEDITTEXT_H
#define FCITX_VIRTUALKEYBOARDUI_PREEDITTEXT_H

#include <fcitx/inputpanel.h>

namespace fcitx::virtualkeyboardui {

inline Text keyboardPreedit(const InputPanel &panel, bool showPreedit) {
    if (!showPreedit) {
        return {};
    }
    // Client-side preedit must remain visible on the keyboard as well.
    return panel.preedit().empty() ? panel.clientPreedit() : panel.preedit();
}

} // namespace fcitx::virtualkeyboardui

#endif
