/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDUS_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDUS_H_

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

enum class UsKeyboardMode {
    Text,
    Mark,
};

class UsKeyboard : public I18nKeyboard {
public:
    KeyboardType type() const override { return KeyboardType::Us; };
    const char *label() const override { return "US"; }
    const std::string languageCode() const override { return "us"; }
    void updateKeys() override;
    void switchMode();
    UsKeyboardMode mode() const { return mode_; }
#if USE_CUSTOM_LAYOUT
    // Defined in the .cpp: with loader_ only forward declared, the implicit
    // special members cannot be generated in other translation units.
    UsKeyboard();
    ~UsKeyboard() override;
#endif

private:
    void setTextKeys();
    void setMarkKeys();
#if USE_CUSTOM_LAYOUT
    // The standard US layout JSON is resolved and parsed once per keyboard
    // object, on the first updateKeys(). Mode switches reuse that in-memory
    // snapshot; a failed lookup or layer is never retried, and every failure
    // keeps the built-in arrays below.
    bool ensureLayoutSnapshot();
    bool loadLayerKeys(size_t layer);
    std::unique_ptr<KeyboardLayout> loader_;
    bool layoutAttempted_ = false;
#endif
    UsKeyboardMode mode_ = UsKeyboardMode::Text;
};

class UsModeSwitchKey : public SwitchKey {
public:
    UsModeSwitchKey() : SwitchKey() {}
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

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARDUS_H_
