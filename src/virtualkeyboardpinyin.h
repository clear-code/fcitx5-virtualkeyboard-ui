/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDPINYIN_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDPINYIN_H_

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

enum class PinyinKeyboardMode {
    Text,
    Mark,
};

class PinyinKeyboard : public I18nKeyboard {
public:
    KeyboardType type() const override { return KeyboardType::Pinyin; };
    const char *label() const override { return "CH"; }
    const std::string languageCode() const override { return "zh_CN"; }
    void updateKeys() override;
    void switchMode();
    PinyinKeyboardMode mode() const { return mode_; }
    bool isAdditionalMarkOn() const { return isAdditionalMarkOn_; }
    void toggleMark();
#if USE_CUSTOM_LAYOUT
    // Defined in the .cpp: with loader_ only forward declared, the implicit
    // special members cannot be generated in other translation units.
    PinyinKeyboard();
    ~PinyinKeyboard() override;
#endif

private:
    void setTextKeys();
    void setMarkKeys();
    void setAdditionalMarkKeys();
#if USE_CUSTOM_LAYOUT
    // The standard zh_CN layout JSON is resolved and parsed once per keyboard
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
    PinyinKeyboardMode mode_ = PinyinKeyboardMode::Text;
    bool isAdditionalMarkOn_ = false;
};

class PinyinSpaceKey : public SpaceKey {
public:
    PinyinSpaceKey() {
        setFontSize(18);
    }
    const char* label(VirtualKeyboard *keyboard) const override;
};

class PinyinEnterKey : public EnterKey {
public:
    PinyinEnterKey() {
        setFontSize(18);
    }
    const char* label(VirtualKeyboard *keyboard) const override;
};

class PinyinModeSwitchKey : public SwitchKey {
public:
    PinyinModeSwitchKey() : SwitchKey() {}
    const char* label(VirtualKeyboard *) const override { return "A#"; }

protected:
    int numberOfStates() const override { return 2; }
    const char *stateLabel(int index) const override {
        return index == 0 ? "A" : "#";
    }
    void switchState(VirtualKeyboard *keyboard, InputContext *inputContext) override;
    int currentIndex(VirtualKeyboard *keyboard) override;
};

class PinyinMarkToggleKey : public ToggleKey {
public:
    PinyinMarkToggleKey() {
        setFontSize(18);
    }
    const char* label(VirtualKeyboard *) const override { return "更多"; }

protected:
    void toggle(VirtualKeyboard *keyboard, InputContext *inputContext) override;
    bool isOn(VirtualKeyboard *keyboard) override;
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARDPINYIN_H_
