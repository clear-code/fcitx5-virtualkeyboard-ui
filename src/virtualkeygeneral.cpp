/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeygeneral.h"
#include <fcitx-utils/utf8.h>
#include <optional>
#include <pango/pangocairo.h>

#if USE_CUSTOM_LAYOUT
#include "virtualkeyboardhangul.h"
#include "virtualkeyboardrussian.h"
#include "virtualkeyboardus.h"
#endif

namespace fcitx::virtualkeyboardui {

namespace {

bool isSymbolOnlyTextKey(const Key &key) {
    if (key.code() != 0 ||
        (key.states() != KeyStates() &&
         key.states() != KeyStates(KeyState::Shift))) {
        return false;
    }
    const uint32_t scalar = Key::keySymToUnicode(key.sym());
    return scalar && utf8::UCS4IsValid(scalar) && scalar >= 0x20 &&
           scalar != 0x7f && !(scalar >= 0x80 && scalar <= 0x9f);
}

void sendSymbolOnlyTextKey(InputContext *inputContext, const Key &key,
                           const char *text, bool isRelease) {
    // Semantic text keys have no physical code to re-derive through custom
    // XKB. This dedicated event deliberately skips ordinary KeyEvent filters;
    // it is not the Full/toKeyEvent path used by NormalKey.
    VirtualKeyboardEvent event(inputContext, isRelease, 0);
    event.setKey(key);
    if (!isRelease) {
        event.setText(text);
    }
    // The engine's standard fallback may commit text while returning false.
    // Never add a UI-side commit/forward based on this return value (nor when
    // there is no engine). V4 engines own their dedicated-event semantics.
    inputContext->virtualKeyboardEvent(event);
}

/// Text to commit for a key whose only modifier state is Shift. This is a
/// Shift-only fallback written with reference to the core's
/// WaylandIMServerBase::mayCommitAsText() (waylandimserverbase.cpp); the
/// conditions below are not identical to it. Such a key carries a modifier
/// state, so waylandim's forwardKeyDelegate() cannot use the raw-code path
/// for it and can only send a keysym, which some text-input-v1 clients
/// (e.g. weston-editor) ignore for printable keysyms.
/// Returns nothing for keys that are not such text keys, so the caller
/// keeps the existing forwardKey() path for them.
std::optional<std::string> printableTextOfShiftOnlyKey(const Key &key) {
    // Only Shift-modified keys; unmodified keys keep the raw-code path.
    if (key.states() != KeyStates(KeyState::Shift)) {
        return std::nullopt;
    }
    const uint32_t utf32 = Key::keySymToUnicode(key.sym());
    // UCS4IsValid() rejects values that are not Unicode scalar values
    // (>= 0x110000 and the surrogates). keySymToUnicode() already applies
    // it to code points encoded in Unicode keysyms (0x01000000+), but the
    // Latin-1 and `sym & 0x7f` paths bypass it, and it also returns a
    // non-zero value not only for printable characters: it maps
    // BackSpace/Tab/Linefeed/Clear/Return/Escape/KP_Tab/KP_Enter/
    // KP_Equal/Delete keysyms to C0/DEL control characters by `sym & 0x7f`.
    // So reject control characters by code point (C0, DEL, C1) as well,
    // instead of a fixed list.
    if (!utf32 || !utf8::UCS4IsValid(utf32) || utf32 < 0x20 ||
        utf32 == 0x7f || (utf32 >= 0x80 && utf32 <= 0x9f)) {
        return std::nullopt;
    }
    return utf8::UCS4ToUTF8(utf32);
}

} // namespace

const char* NormalKey::label(VirtualKeyboard *keyboard) const {
    if (!keyboard->isShiftOn() || upperLabel_.empty()) {
        return label_.c_str();
    }
    return upperLabel_.c_str();
}

void NormalKey::click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) {
    FCITX_KEYBOARD() << "NormalKey pushed: " << label(keyboard);

    if (!inputContext || !inputContext->hasFocus()) {
        return;
    }

    deliverKey(keyboard, inputContext, convert(keyboard->isShiftOn()), isRelease);
}

void NormalKey::deliverKey(VirtualKeyboard *keyboard, InputContext *inputContext,
                           const Key &key, bool isRelease) {
    if (keyboard->isShiftOn()) {
        keyboard->sendShiftModifierToIM(inputContext, false);
    }

    // Dispatch through the ordinary key-event pipeline first. If unhandled,
    // commit printable Shift-only text on press; otherwise forward the key.
    auto event = VirtualKeyboardEvent(inputContext, isRelease, 0);
    event.setKey(key);
    const auto hasProcessedInIME = inputContext->keyEvent(*event.toKeyEvent());
    if (!hasProcessedInIME) {
        if (const auto text = printableTextOfShiftOnlyKey(key)) {
            // Commit the character of the converted keysym, not the label,
            // and only on key-press; the matching release must neither
            // commit nor forward again.
            if (!isRelease) {
                inputContext->commitString(*text);
            }
        } else {
            inputContext->forwardKey(key, isRelease, 0);
        }
    }

    if (keyboard->isShiftOn()) {
        keyboard->sendShiftModifierToIM(inputContext, true);
    }
}

const char* MarkKey::label(VirtualKeyboard *) const {
    return label_.c_str();
}

void MarkKey::click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) {
    if (!inputContext || !inputContext->hasFocus()) {
        return;
    }
    FCITX_KEYBOARD() << "MarkKey pushed: " << label(keyboard);

    deliverKey(keyboard, inputContext, convert(withShift_), isRelease);
}

void MarkKey::deliverKey(VirtualKeyboard *keyboard, InputContext *inputContext,
                         const Key &key, bool isRelease) {
    if (sendKeyEventFirst()) {
        if (withShift_) {
            keyboard->sendShiftModifierToIM(inputContext, false);
        }

        const bool symbolOnlyText = isSymbolOnlyTextKey(key);
        bool hasProcessedInIME = false;
        if (symbolOnlyText) {
            sendSymbolOnlyTextKey(inputContext, key, label(keyboard), isRelease);
        } else {
            auto event = KeyEvent(inputContext, key, isRelease);
            hasProcessedInIME = inputContext->keyEvent(event);
        }

        if (withShift_) {
            keyboard->sendShiftModifierToIM(inputContext, true);
        }

        if (symbolOnlyText || hasProcessedInIME) return;
    }

    if (isRelease) {
        return;
    }

    inputContext->commitString(label(keyboard));
}

const char* NumberKey::label(VirtualKeyboard *) const {
    return name_.c_str();
}

void NumberKey::click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) {
    if (!inputContext || !inputContext->hasFocus()) {
        return;
    }
    FCITX_KEYBOARD() << "NumberKey pushed: " << label(keyboard);

    deliverKey(keyboard, inputContext, convert(false), isRelease);
}

void NumberKey::deliverKey(VirtualKeyboard *keyboard, InputContext *inputContext,
                           const Key &key, bool isRelease) {
    if (isSymbolOnlyTextKey(key)) {
        sendSymbolOnlyTextKey(inputContext, key, label(keyboard), isRelease);
        return;
    }
    auto event = fcitx::KeyEvent(inputContext, key, isRelease);
    const auto hasProcessedInIME = inputContext->keyEvent(event);
    if (hasProcessedInIME || isRelease) return;

    inputContext->commitString(label(keyboard));
}

void ToggleKey::click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) {
    FCITX_KEYBOARD() << "ToggleKey pushed: " << label(keyboard);
    // This may be used for changing key layouts.
    // Changin key layouts must be executed on key-release,
    // because VirtualKeyboard has `pushingKey_` pointer.
    if (!isRelease) {
        return;
    }
    toggle(keyboard, inputContext);
}

void ToggleKey::fillLayout(
    VirtualKeyboard *keyboard,
    PangoLayout *layout,
    PangoAttrList *attrList
) {
    if (isOn(keyboard)) {
        addForegroundAttr(attrList, 0.2, 0.7, 0.6);
    } else {
        addForegroundAttr(attrList, 0.8, 0.8, 0.8);
    }
    pango_layout_set_text(layout, label(keyboard), -1);
}

void ShiftToggleKey::toggle(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->toggleShift();
}

bool ShiftToggleKey::isOn(VirtualKeyboard *keyboard) {
    return keyboard->isShiftOn();
}

void SwitchKey::click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) {
    FCITX_KEYBOARD() << "SwitchKey pushed: " << label(keyboard);

    // This may be used for changing key layouts.
    // Changin key layouts must be executed on key-release,
    // because VirtualKeyboard has `pushingKey_` pointer.
    if (!isRelease) {
        return;
    }

    switchState(keyboard, inputContext);
}

void SwitchKey::fillLayout(
    VirtualKeyboard *keyboard,
    PangoLayout *layout,
    PangoAttrList *attrList
) {
    std::string label;

    for (int i = 0; i < numberOfStates(); i++)
    {
        int end_index = label.size() + strlen(stateLabel(i));
        if (i == currentIndex(keyboard)) {
            addForegroundAttr(attrList, 0.2, 0.7, 0.6, label.size(), end_index);
        } else {
            addForegroundAttr(attrList, 0.8, 0.8, 0.8, label.size(), end_index);
        }
        label.append(stateLabel(i));
    }

    pango_layout_set_text(layout, label.c_str(), -1);
}

#if USE_CUSTOM_LAYOUT
void ModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    FCITX_KEYBOARD() << "ModeSwitchKey::switchState()";
    if (keyboard->languageCode() == "ru") {
        FCITX_KEYBOARD() << "i18Keyboard switchMode()";
        keyboard->i18nKeyboard<RussianKeyboard>()->switchMode();
    } else if (keyboard->languageCode() == "us") {
        FCITX_KEYBOARD() << "i18Keyboard switchMode()";
        keyboard->i18nKeyboard<UsKeyboard>()->switchMode();
    } else if (keyboard->languageCode() == "ko") {
        FCITX_KEYBOARD() << "i18Keyboard switchMode()";
        keyboard->i18nKeyboard<HangulKeyboard>()->switchMode();
    }
}

int ModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    FCITX_KEYBOARD() << "ModeSwitchKey::currentIndex()";
    if (keyboard->languageCode() == "ru") {
        if (keyboard->i18nKeyboard<RussianKeyboard>()->mode() ==
            RussianKeyboardMode::Text) {
            FCITX_KEYBOARD() << "ModeSwitchKey::currentIndex() RussianKeyboardMode::Text";
            return 0;
        }
    } else if (keyboard->languageCode() == "us") {
        if (keyboard->i18nKeyboard<UsKeyboard>()->mode() ==
            UsKeyboardMode::Text) {
            FCITX_KEYBOARD() << "ModeSwitchKey::currentIndex() UsKeyboardMode::Text";
            return 0;
        }
    } else if (keyboard->languageCode() == "ko") {
        if (keyboard->i18nKeyboard<HangulKeyboard>()->mode() ==
            HangulKeyboardMode::Text) {
            FCITX_KEYBOARD() << "ModeSwitchKey::currentIndex() HangulKeyboardMode::Text";
            return 0;
        }
    }
    return 1;
}
#endif

const char *LanguageSwitchKey::label(VirtualKeyboard *keyboard) const {
    return keyboard->i18nKeyboard()->label();
}

void LanguageSwitchKey::click(VirtualKeyboard *keyboard, InputContext *, bool isRelease) {
    FCITX_KEYBOARD() << "LanguageSwitchKey pushed";
    if (!isRelease) {
        pressed_ = true;
        return;
    }

    // The dispatcher clears pushingKey before release. Keep the press/release
    // guard here, and clear it before switchLanguage may delete this key.
    const bool wasPressed = pressed_;
    pressed_ = false;
    if (wasPressed) {
        keyboard->switchLanguage();
    }

    keyboard->updateInputPanel();
}

}
