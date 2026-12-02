/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDHANGUL_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDHANGUL_H_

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

enum class HangulKeyboardMode {
    Text,
    Mark,
};

class HangulKeyboard : public I18nKeyboard {
public:
    KeyboardType type() const override { return KeyboardType::Hangul; };
    const char *label() const override { return "KR"; }
    const std::string languageCode() const override { return "ko"; }
    void updateKeys() override;
    void switchMode();
    HangulKeyboardMode mode() const { return mode_; }
#if USE_CUSTOM_LAYOUT
    // Defined in the .cpp: with loader_ only forward declared, the implicit
    // special members cannot be generated in other translation units.
    HangulKeyboard();
    ~HangulKeyboard() override;
#endif

private:
    void setTextKeys();
    void setMarkKeys();
#if USE_CUSTOM_LAYOUT
    // The standard KO layout JSON is resolved and parsed once per keyboard
    // object, on the first updateKeys(). Mode switches reuse that in-memory
    // snapshot; a failed lookup or layer is never retried, and every failure
    // keeps the built-in arrays below.
    bool ensureLayoutSnapshot();
    bool loadLayerKeys(size_t layer);
    std::unique_ptr<KeyboardLayout> loader_;
    bool layoutAttempted_ = false;
#endif
    HangulKeyboardMode mode_ = HangulKeyboardMode::Text;
};

class HangulModeSwitchKey : public SwitchKey {
public:
    HangulModeSwitchKey() : SwitchKey() {}
    const char* label(VirtualKeyboard *) const override { return "한#"; }

protected:
    int numberOfStates() const override { return 2; }
    const char *stateLabel(int index) const override {
        return index == 0 ? "한" : "#";
    }
    void switchState(VirtualKeyboard *keyboard, InputContext *inputContext) override;
    int currentIndex(VirtualKeyboard *keyboard) override;
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARDHANGUL_H_
