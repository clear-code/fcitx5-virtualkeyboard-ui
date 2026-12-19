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

enum class MozcKeyboardMode { Text, Mark };
enum class MozcNumpadMode { Number, Setting };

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

class MozcModeSwitchKey : public SwitchKey {
public:
    const char *label(VirtualKeyboard *) const override { return "A#"; }

protected:
    int numberOfStates() const override { return 2; }
    const char *stateLabel(int index) const override { return index ? "#" : "A"; }
    void switchState(VirtualKeyboard *keyboard, InputContext *) override;
    int currentIndex(VirtualKeyboard *keyboard) override;
};

class MozcNumpadModeSwitchKey : public SwitchKey {
public:
    const char *label(VirtualKeyboard *) const override { return "#S"; }

protected:
    int numberOfStates() const override { return 2; }
    const char *stateLabel(int index) const override { return index ? "S" : "#"; }
    void switchState(VirtualKeyboard *keyboard, InputContext *) override;
    int currentIndex(VirtualKeyboard *keyboard) override;
};

class MozcZenkakuHankakuKey : public ToggleKey {
public:
    MozcZenkakuHankakuKey() { setFontSize(18); }
    const char *label(VirtualKeyboard *) const override { return "全角"; }

protected:
    void toggle(VirtualKeyboard *keyboard, InputContext *) override;
    bool isOn(VirtualKeyboard *keyboard) override;
};

/// Anthy-style Japanese keyboard with a number/settings panel.
class MozcKeyboard : public I18nKeyboard {
public:
    KeyboardType type() const override { return KeyboardType::Mozc; };
    const char *label() const override { return "JP"; }
    const std::string languageCode() const override { return "ja"; }
    ~MozcKeyboard() override;
    void updateKeys() override;
    void switchMode();
    void switchNumpadMode();
    void toggleZenkakuHankaku(VirtualKeyboard *keyboard);
    MozcKeyboardMode mode() const { return mode_; }
    MozcNumpadMode numpadMode() const { return numpadMode_; }
    void syncState(
        VirtualKeyboard *keyboard,
        const std::string &currentInputMethodName
    ) override;

private:
    void attachModeActions(VirtualKeyboard *keyboard);
    void detachModeActions();
    void modeActionUpdated(VirtualKeyboard *keyboard, InputContext *inputContext);
    bool modeActionsAvailable() const;
    void setTextKeys();
    void appendSideKeys(unsigned int row);

    VirtualKeyboard *keyboard_ = nullptr;
    // Actions and connections share the modeKeys order.
    std::vector<Action *> connectedActions_;
    std::vector<Connection> modeActionConnections_;
    bool modeControlsBuilt_ = false;
    MozcKeyboardMode mode_ = MozcKeyboardMode::Text;
    MozcNumpadMode numpadMode_ = MozcNumpadMode::Number;
    // Return target for the width toggle; read the current mode from Mozc actions.
    const char *japaneseMode_ = "fcitx_mozc_hiragana";
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARDMOZC_H_
