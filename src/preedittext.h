/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef FCITX_VIRTUALKEYBOARDUI_PREEDITTEXT_H
#define FCITX_VIRTUALKEYBOARDUI_PREEDITTEXT_H

#include <fcitx/inputpanel.h>
#include <string_view>

namespace fcitx::virtualkeyboardui {

inline Text keyboardAuxUp(const InputPanel &panel, std::string_view inputMethod) {
    const auto &aux = panel.auxUp();
    // Mozc's physical Tab hint is not useful on the screen keyboard.
    if (inputMethod == "mozc" &&
        (aux.toString() == "[Tabキーで選択]" ||
         aux.toString() == "Tabキーで選択")) {
        return {};
    }
    return aux;
}

inline Text keyboardPreedit(const InputPanel &panel, bool showPreedit) {
    if (!showPreedit) {
        return {};
    }
    // Client-side preedit must remain visible on the keyboard as well.
    return panel.preedit().empty() ? panel.clientPreedit() : panel.preedit();
}

} // namespace fcitx::virtualkeyboardui

#endif
