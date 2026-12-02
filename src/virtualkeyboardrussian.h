/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDRUSSIAN_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDRUSSIAN_H_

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

enum class RussianKeyboardMode {
    Text,
    Mark,
};

class RussianKeyboard : public I18nKeyboard {
public:
    KeyboardType type() const override { return KeyboardType::Russian; };
    const char *label() const override { return "RU"; }
    const std::string languageCode() const override { return "ru"; }
    void updateKeys() override;
    void switchMode();
    RussianKeyboardMode mode() const { return mode_; }
#if USE_CUSTOM_LAYOUT
    // Defined in the .cpp: with loader_ only forward declared, the implicit
    // special members cannot be generated in other translation units.
    RussianKeyboard();
    ~RussianKeyboard() override;
#endif

private:
    void setCyrillicTextKeys();
    void setMarkKeys();
#if USE_CUSTOM_LAYOUT
    // The standard RU layout JSON is resolved and parsed once per keyboard
    // object, on the first updateKeys(). Mode switches reuse that in-memory
    // snapshot; a failed lookup or layer is never retried, and every failure
    // keeps the built-in arrays below.
    bool ensureLayoutSnapshot();
    bool loadLayerKeys(size_t layer);
    std::unique_ptr<KeyboardLayout> loader_;
    bool layoutAttempted_ = false;
#endif
    RussianKeyboardMode mode_ = RussianKeyboardMode::Text;
};

class RussianDummyKey : public DummyKey {
public:
    RussianDummyKey(double width) : DummyKey() {
        width_ = width;
    }
};

class RussianShiftToggleKey : public ShiftToggleKey {
public:
    RussianShiftToggleKey() : ShiftToggleKey() {
        width_ = 40;
    }
};

class RussianNormalKey : public NormalKey {
public:
    RussianNormalKey(
        const std::string &label,
        uint32_t code,
        const std::string &upperLabel
    ) : NormalKey(label, code, upperLabel, false) {
        width_ = 50;
    }
};

class RussianModeSwitchKey : public SwitchKey {
public:
    RussianModeSwitchKey() : SwitchKey() {}
    const char* label(VirtualKeyboard *) const override { return "A#"; }

protected:
    int numberOfStates() const override { return 2; }
    const char *stateLabel(int index) const override {
        return index == 0 ? "A" : "#";
    }
    void switchState(VirtualKeyboard *keyboard, InputContext *inputContext) override;
    int currentIndex(VirtualKeyboard *keyboard) override;
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARDRUSSIAN_H_
