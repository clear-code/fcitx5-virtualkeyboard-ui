/*
 * SPDX-FileCopyrightText: 2026 Clear-code Inc.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDMOZC_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDMOZC_H_

#include "virtualkeyboard.h"
#include "virtualkeyboardi18n.h"
#include "virtualkeygeneral.h"
#include <fcitx-utils/signals.h>
#include <vector>

namespace fcitx {
namespace virtualkeyboardui {

/// Mode selector whose checked state comes from the Mozc action.
class MozcModeKey : public ToggleKey {
public:
    MozcModeKey(const char *modeIcon, const char *label);
    const char *label(VirtualKeyboard *) const override { return label_; }

protected:
    void toggle(VirtualKeyboard *keyboard, InputContext *inputContext) override;
    bool isOn(VirtualKeyboard *keyboard) override;

private:
    const char *modeIcon_;
    const char *label_;
};

/// Built-in Japanese keyboard with an optional Mozc mode row.
class MozcKeyboard : public I18nKeyboard {
public:
    KeyboardType type() const override { return KeyboardType::Mozc; };
    const char *label() const override { return "JP"; }
    const std::string languageCode() const override { return "ja"; }
    ~MozcKeyboard() override;
    void updateKeys() override;
    void syncState(
        VirtualKeyboard *keyboard,
        const std::string &currentInputMethodName
    ) override;

private:
    void attachModeActions(VirtualKeyboard *keyboard);
    void detachModeActions();
    void modeActionUpdated(VirtualKeyboard *keyboard, InputContext *inputContext);
    bool modeRowAvailable() const;
    void setTextKeys();

    VirtualKeyboard *keyboard_ = nullptr;
    // Actions and connections share the modeKeys order.
    std::vector<Action *> connectedActions_;
    std::vector<Connection> modeActionConnections_;
    bool modeRowBuilt_ = false;
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARDMOZC_H_
