/*
 * SPDX-FileCopyrightText: 2022-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDCHEWING_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDCHEWING_H_

#include "virtualkeyboard.h"
#include "virtualkeyboardi18n.h"
#include "virtualkeygeneral.h"
#if USE_CUSTOM_LAYOUT
#include <memory>
#endif

namespace fcitx {
namespace virtualkeyboardui {

#if USE_CUSTOM_LAYOUT
class KeyboardLayout;
#endif

enum class ChewingKeyboardMode {
    Text,
    Mark,
};

class ChewingKeyboard : public I18nKeyboard {
public:
    KeyboardType type() const override { return KeyboardType::Chewing; };
    const char *label() const override { return "TW"; }
    const std::string languageCode() const override { return "zh_TW"; }
    void updateKeys() override;
    void switchMode();
    ChewingKeyboardMode mode() const { return mode_; }
    bool isAdditionalMarkOn() const { return isAdditionalMarkOn_; }
    void toggleMark();
#if USE_CUSTOM_LAYOUT
    // Defined in the .cpp: with loader_ only forward declared, the implicit
    // special members cannot be generated in other translation units.
    ChewingKeyboard();
    ~ChewingKeyboard() override;
#endif

private:
    void setTextKeys();
    void setMarkKeys();
    void setAdditionalMarkKeys();
#if USE_CUSTOM_LAYOUT
    // The standard zh_TW layout JSON is resolved and parsed once per keyboard
    // object, on the first updateKeys(). Mode and toggle switches reuse that
    // in-memory snapshot; a failed lookup or layer is never retried, and every
    // failure keeps the built-in arrays below. The JSON has three layers:
    // Text, Mark and additional Mark, while the keyboard only displays two
    // modes plus the toggle flag.
    bool ensureLayoutSnapshot();
    bool loadLayerKeys(size_t layer);
    std::unique_ptr<KeyboardLayout> loader_;
    bool layoutAttempted_ = false;
#endif
    ChewingKeyboardMode mode_ = ChewingKeyboardMode::Text;
    bool isAdditionalMarkOn_ = false;
};

class ChewingNumberKey : public NormalKey {
public:
    ChewingNumberKey(
        const std::string &label,
        const std::string &number,
        uint32_t code
    ) : NormalKey(
            label,
            code,
            "",
            number,
            ""
        ),
        number_(number) {}
    const char* label(VirtualKeyboard *keyboard) const override;

private:
    const std::string number_;
};

class ChewingNumPadKey : public NumberKey {
public:
    ChewingNumPadKey(const std::string &number) : NumberKey(number) {}
    void click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) override;
    /// Candidate selection can change the delivered key between ticks, so a
    /// fixed-key repeat session cannot reproduce this click().
    RepeatCapability repeatCapability() const override {
        return RepeatCapability::NotRepeatable;
    }
};

class ChewingEnterKey : public EnterKey {
public:
    ChewingEnterKey() {
        setFontSize(18);
    }
    const char* label(VirtualKeyboard *keyboard) const override;
    void click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) override;
    /// Sends Up while selecting candidates and Return otherwise, so the
    /// delivered key is not fixed for one repeat session.
    RepeatCapability repeatCapability() const override {
        return RepeatCapability::NotRepeatable;
    }

private:
    typedef EnterKey super;
};

class ChewingSpaceKey : public SpaceKey {
public:
    ChewingSpaceKey() {
        setFontSize(18);
    }
    const char* label(VirtualKeyboard *keyboard) const override;
};

class ChewingModeSwitchKey : public SwitchKey {
public:
    ChewingModeSwitchKey() : SwitchKey() {}
    const char* label(VirtualKeyboard *) const override { return "注#"; }

protected:
    int numberOfStates() const override { return 2; }
    const char *stateLabel(int index) const override {
        return index == 0 ? "注" : "#";
    }
    void switchState(VirtualKeyboard *keyboard, InputContext *inputContext) override;
    int currentIndex(VirtualKeyboard *keyboard) override;
};

class ChewingMarkToggleKey : public ToggleKey {
public:
    ChewingMarkToggleKey() {
        setFontSize(18);
    }
    const char* label(VirtualKeyboard *) const override { return "更多"; }

protected:
    void toggle(VirtualKeyboard *keyboard, InputContext *inputContext) override;
    bool isOn(VirtualKeyboard *keyboard) override;
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARDCHEWING_H_
