/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeyboardanthy.h"
#include "fcitx-utils/i18n.h"
#if USE_CUSTOM_LAYOUT
#include <set>
#include "virtualkeyboardlayout.h"
#endif

namespace fcitx::virtualkeyboardui {

#if USE_CUSTOM_LAYOUT
namespace {

/// The classes the standard Anthy keyboard can wire: the general keys the
/// bundled ja.json and the built-in Text-Romaji, Mark and JIS-kana arrays
/// use, plus the eight Anthy-specific classes. The general ModeSwitchKey is
/// not in the set: its switchState() and currentIndex() only wire the ru,
/// us and ko keyboards, and the Anthy metadata policy has no ModeSwitchKey
/// metadata block to build one from, so loadLayerStrict() rejects that
/// combination before generating anything. Language-specific classes of the
/// other keyboards (Pinyin*, Chewing*) need another I18nKeyboard subtype
/// and CustomModeSwitchKey needs CustomKeyboard's own state, so they stay
/// out. The plain NumberKey and MarkKey are not forbidden: the built-in
/// JIS-kana array wires MarkKey for its 、/。/. keys and a plain NumberKey
/// only sends a number key event. Case variants, unknown classes and bad
/// key arguments are rejected by the strict loader, and the layer falls
/// back to the built-in array.
const std::set<std::string> anthyAllowedKeyClasses = {
    "NormalKey",    "NumberKey",         "MarkKey",
    "BackSpaceKey", "SpaceKey",          "EnterKey",
    "DummyKey",     "EmptyKey",          "ShiftToggleKey",
    "LanguageSwitchKey", "UpKey",        "DownKey",
    "LeftKey",      "RightKey",          "ZenkakuHankakuKey",
    "AnthyInputModeSwitchKey",  "AnthyTypingMethodSwitchKey",
    "AnthyModeSwitchKey",       "AnthyNumpadModeSwitchKey",
    "AnthyKanaKey",             "AnthyKanaNumPadKey",
    "AnthyMarkKey",
};

/// The six ja.json layers, named after the built-in array and the numpad
/// state they carry: the JSON splits by numpad mode what the built-in
/// arrays branch on internally.
constexpr size_t anthyLayerRomajiTextNumber = 0;
constexpr size_t anthyLayerRomajiTextSetting = 1;
constexpr size_t anthyLayerMarkNumber = 2;
constexpr size_t anthyLayerMarkSetting = 3;
constexpr size_t anthyLayerKanaTextNumber = 4;
constexpr size_t anthyLayerKanaTextSetting = 5;

/// The layer of a keyboard state, the same decision the built-in dispatch
/// in updateKeys() makes: the Mark page in Mark mode, the JIS-kana page in
/// Text mode with Kana typing and zenkaku on, and the Romaji page
/// otherwise (Kana typing with hankaku on draws the Romaji page in the
/// built-in arrays too). The numpad mode picks the Number or the Setting
/// layer; the enum values are never added to a layer number.
/// AnthyInputMode (hiragana, katakana, half-width katakana) selects no
/// layer: it changes the IM state and some key labels only, exactly as in
/// the built-in arrays.
size_t anthyLayerFor(AnthyKeyboardMode mode,
                     AnthyTypingMethod typingMethod,
                     bool isZenkakuOn,
                     AnthyNumpadMode numpadMode) {
    const bool numberPad = numpadMode == AnthyNumpadMode::Number;
    if (mode == AnthyKeyboardMode::Mark) {
        return numberPad ? anthyLayerMarkNumber : anthyLayerMarkSetting;
    }
    if (typingMethod == AnthyTypingMethod::Kana && isZenkakuOn) {
        return numberPad ? anthyLayerKanaTextNumber : anthyLayerKanaTextSetting;
    }
    return numberPad ? anthyLayerRomajiTextNumber : anthyLayerRomajiTextSetting;
}

/// The bundled standard ja layout file, relative to a PkgData directory.
/// Fetching, parsing and validation are shared with the other standard
/// language layouts (see KeyboardLayout::fetchLanguageLayout()).
constexpr const char *anthyStandardLayoutPath =
    "virtualkeyboardui/virtualkeyboardui-ja.json";

} // namespace
#endif

AnthyKeyboard::AnthyKeyboard() :
    typingMethodNameOfKana_(translateDomain(anthyGetTextDomainName.c_str(), "Kana")),
    inputModeNameOfKatakana_(translateDomain(anthyGetTextDomainName.c_str(), "Katakana")),
    inputModeNameOfHalfKatakana_(translateDomain(anthyGetTextDomainName.c_str(), "Half width katakana"))
    {}

void AnthyKeyboard::updateKeys() {
#if USE_CUSTOM_LAYOUT
    // The six JSON layers are the pages this keyboard's own state draws,
    // so no mode array and no JSON mode is used. Any failure falls through
    // to the built-in array of the requested state while mode_,
    // typingMethod_, isZenkakuOn_ and numpadMode_ stay as requested,
    // keeping the state and the keys consistent.
    const size_t layer = anthyLayerFor(mode_, typingMethod_, isZenkakuOn_,
                                       numpadMode_);
    if (ensureLayoutSnapshot() && loadLayerKeys(layer)) {
        return;
    }
#endif
    if (mode_ == AnthyKeyboardMode::Text) {
        if (typingMethod_ == AnthyTypingMethod::Romaji || !isZenkakuOn_) {
            setTextRomajiKeys();
        } else {
            setTextJisKanaKeys();
        }
    } else {
        setMarkKeys();
    }
}

#if USE_CUSTOM_LAYOUT
AnthyKeyboard::~AnthyKeyboard() {
    // I18nKeyboard::keys_ would otherwise outlive loader_ and its JSON
    // tree. Destroy the borrowed-label keys first.
    keys_.clear();
}

bool AnthyKeyboard::ensureLayoutSnapshot() {
    if (loader_) {
        return true;
    }
    if (layoutAttempted_) {
        return false; // One lookup per keyboard object: no per-keystroke retry.
    }
    layoutAttempted_ = true;
    try {
        // The shared fetch pins the first existing entry, reads it once and
        // adopts only a completed array-root parse; every failure is
        // diagnosed there and returns null. On null or an exception the
        // built-in arrays are used, exactly as before.
        loader_ =
            KeyboardLayout::fetchLanguageLayout(anthyStandardLayoutPath);
        return loader_ != nullptr;
    } catch (const std::exception &error) {
        FCITX_ERROR() << "Failed to fetch standard Anthy keyboard layout: "
                      << error.what();
        return false;
    }
}

bool AnthyKeyboard::loadLayerKeys(size_t layer) {
    try {
        // Parse a candidate over the in-memory JSON snapshot, not the
        // filesystem. A failed layer keeps the current keys and loader.
        auto candidate =
            std::unique_ptr<KeyboardLayout>(new KeyboardLayout(*loader_));
        // The standard ja.json carries no ModeSwitchKey metadata block: the
        // Anthy*SwitchKey classes read this keyboard's state directly, so
        // the Anthy policy is explicit here and expectedStates is not part
        // of that contract.
        if (!candidate->loadLayerStrict(
                layer, anthyAllowedKeyClasses, 0,
                KeyboardLayout::LanguageMetadataPolicy::AnthyNoModeSwitchKey)) {
            return false;
        }
        auto nextKeys = std::move(candidate->keys());
        candidate->keys().clear();
        // All potentially failing work is done. Destroy old keys before the
        // JSON they may borrow strings from, then transfer the entire vector
        // (no null remnants).
        keys_.clear();
        loader_ = std::move(candidate);
        keys_ = std::move(nextKeys);
        return true;
    } catch (const std::exception &error) {
        FCITX_ERROR() << "Failed to load Anthy keyboard layer: "
                      << error.what();
        return false;
    }
}
#endif

void AnthyKeyboard::syncState(
    VirtualKeyboard *keyboard,
    const std::string &currentInputMethodName
) {
    isZenkakuOn_ = currentInputMethodName != hankakuImeName;

    // In Mark-mode, TypingMethod of IME must be fixed to Romaji, without depending on
    // this VirtualKeyboard's state.
    // This is because most of Zenkaku-marks can't be handled in Kana-mode.
    if (mode_ != AnthyKeyboardMode::Mark) syncTypingMethod(keyboard);

    syncInputMode(keyboard);
}

void AnthyKeyboard::syncTypingMethod(VirtualKeyboard *keyboard) {
    auto [curName, hasFound] = keyboard->getIMActionText(
        actionNameOfAnthyTypingMethod, false);
    if (!hasFound) return;

    if (curName == typingMethodNameOfKana_) {
        if (typingMethod_ != AnthyTypingMethod::Kana) {
            typingMethod_ = AnthyTypingMethod::Kana;
            updateKeys();
        }
    } else {
        if (typingMethod_ != AnthyTypingMethod::Romaji) {
            typingMethod_ = AnthyTypingMethod::Romaji;
            updateKeys();
        }
    }
}

void AnthyKeyboard::syncInputMode(VirtualKeyboard *keyboard) {
    auto [curName, hasFound] = keyboard->getIMActionText(
        actionNameOfAnthyInputMode, false);
    if (!hasFound) return;

    if (curName == inputModeNameOfKatakana_) {
        inputMode_ = AnthyInputMode::Katakana;
    } else if (curName == inputModeNameOfHalfKatakana_) {
        inputMode_ = AnthyInputMode::HalfKatakana;
    } else {
        inputMode_ = AnthyInputMode::Hiragana;
    }
}

void AnthyKeyboard::switchMode(VirtualKeyboard *keyboard) {
    if (mode_ == AnthyKeyboardMode::Text) {
        mode_ = AnthyKeyboardMode::Mark;
        if (typingMethod_ == AnthyTypingMethod::Kana) {
            // Most of Zenkaku-marks can't be handled in Kana-mode,
            // so fix IME's state to Romaji without changing this keyboard's state.
            keyboard->activateIMAction(actionNameOfAnthyRomaji);
        }
    } else {
        mode_ = AnthyKeyboardMode::Text;
        if (typingMethod_ == AnthyTypingMethod::Kana) {
            // IME's state is fixed to Romaji in Mark-mode, so we have to put it back.
            keyboard->activateIMAction(actionNameOfAnthyKana);
        }
    }

    updateKeys();
}

void AnthyKeyboard::switchNumpadMode() {
    if (numpadMode_ == AnthyNumpadMode::Number) {
        numpadMode_ = AnthyNumpadMode::Setting;
    } else {
        numpadMode_ = AnthyNumpadMode::Number;
    }

    updateKeys();
}

void AnthyKeyboard::switchTypingMethod(VirtualKeyboard *keyboard) {
    if (typingMethod_ == AnthyTypingMethod::Romaji) {
        typingMethod_ = AnthyTypingMethod::Kana;
        // Most of Zenkaku-marks can't be handled in Kana-mode,
        // so fix IME's state to Romaji.
        if (mode_ != AnthyKeyboardMode::Mark) {
            keyboard->activateIMAction(actionNameOfAnthyKana);
        }
    } else {
        typingMethod_ = AnthyTypingMethod::Romaji;
        keyboard->activateIMAction(actionNameOfAnthyRomaji);
    }

    updateKeys();
}

void AnthyKeyboard::switchInputMode(VirtualKeyboard *keyboard) {
    if (inputMode_ == AnthyInputMode::Hiragana) {
        inputMode_ = AnthyInputMode::Katakana;
        keyboard->activateIMAction(actionNameOfAnthyKatakana);
    } else if (inputMode_ == AnthyInputMode::Katakana) {
        inputMode_ = AnthyInputMode::HalfKatakana;
        keyboard->activateIMAction(actionNameOfAnthyHalfKatakana);
    } else {
        inputMode_ = AnthyInputMode::Hiragana;
        keyboard->activateIMAction(actionNameOfAnthyHiragana);
    }
}

void AnthyKeyboard::toggleZenkakuHankaku(VirtualKeyboard *keyboard) {
    isZenkakuOn_ = !isZenkakuOn_;
    if (isZenkakuOn_) {
        keyboard->setCurrentInputMethod(imeNames[type()]);
        if (typingMethod_ == AnthyTypingMethod::Kana) updateKeys();
    } else {
        keyboard->setCurrentInputMethod(hankakuImeName);
        if (typingMethod_ == AnthyTypingMethod::Kana) updateKeys();
    }
}

const char* AnthyMarkKey::label(VirtualKeyboard *keyboard) const {
    if (keyboard->i18nKeyboard<AnthyKeyboard>()->isZenkakuOn()) {
        return zenkakuMark_.c_str();
    }
    return hankakuMark_.c_str();
}

const char *AnthyKanaKey::label(VirtualKeyboard *keyboard) const {
    if (isNumberKey_ && keyboard->isSelectingCandidates()) {
        return name_.c_str();
    }

    return super::label(keyboard);
}

void AnthyKanaNumPadKey::click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) {
    FCITX_KEYBOARD() << "AnthyKanaNumPadKey pushed";

    // In JIS-kana-mode of fcitx5-anthy, number keys are used for inputting KANAs, not numbers.
    // So limit sending the event to IME into the case selecting candidates.
    if (keyboard->isSelectingCandidates()) {
        auto event = KeyEvent(inputContext, fcitx::Key(name_), isRelease);
        inputContext->keyEvent(event);
        return;
    }

    if (isRelease) return;

    inputContext->commitString(label(keyboard));
}

void ZenkakuHankakuKey::toggle(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<AnthyKeyboard>()->toggleZenkakuHankaku(keyboard);
    // Because this switching changes the size of the keyboard.
    keyboard->updateInputPanel();
}

bool ZenkakuHankakuKey::isOn(VirtualKeyboard *keyboard) {
    return keyboard->i18nKeyboard<AnthyKeyboard>()->isZenkakuOn();
}

void AnthyModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<AnthyKeyboard>()->switchMode(keyboard);
    // Because this switching changes the size of the keyboard.
    keyboard->updateInputPanel();
}

int AnthyModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    if (keyboard->i18nKeyboard<AnthyKeyboard>()->mode() == AnthyKeyboardMode::Text) {
        return 0;
    }
    return 1;
}

void AnthyNumpadModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<AnthyKeyboard>()->switchNumpadMode();
}

int AnthyNumpadModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    if (keyboard->i18nKeyboard<AnthyKeyboard>()->numpadMode() == AnthyNumpadMode::Number) {
        return 0;
    }
    return 1;
}

void AnthyTypingMethodSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<AnthyKeyboard>()->switchTypingMethod(keyboard);
    keyboard->updateInputPanel();
}

int AnthyTypingMethodSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    if (keyboard->i18nKeyboard<AnthyKeyboard>()->typingMethod() == AnthyTypingMethod::Romaji) {
        return 0;
    }
    return 1;
}

void AnthyInputModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<AnthyKeyboard>()->switchInputMode(keyboard);
}

int AnthyInputModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    if (keyboard->i18nKeyboard<AnthyKeyboard>()->inputMode() == AnthyInputMode::Hiragana) {
        return 0;
    } else if (keyboard->i18nKeyboard<AnthyKeyboard>()->inputMode() == AnthyInputMode::Katakana) {
        return 1;
    }
    return 2;
}

void AnthyKeyboard::setTextRomajiKeys() {
    keys_.clear();
    keys_.emplace_back(new NormalKey("q", 24, "Q", true));
    keys_.emplace_back(new NormalKey("w", 25, "W", true));
    keys_.emplace_back(new NormalKey("e", 26, "E", true));
    keys_.emplace_back(new NormalKey("r", 27, "R", true));
    keys_.emplace_back(new NormalKey("t", 28, "T", true));
    keys_.emplace_back(new NormalKey("y", 29, "Y", true));
    keys_.emplace_back(new NormalKey("u", 30, "U", true));
    keys_.emplace_back(new NormalKey("i", 31, "I", true));
    keys_.emplace_back(new NormalKey("o", 32, "O", true));
    keys_.emplace_back(new NormalKey("p", 33, "P", true));
    keys_.emplace_back(new BackSpaceKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyMarkKey("7", "7", "７"));
        keys_.emplace_back(new AnthyMarkKey("8", "8", "８"));
        keys_.emplace_back(new AnthyMarkKey("9", "9", "９")); keys_.back()->setCustomLayout(1.0, true);
    } else {
        keys_.emplace_back(new AnthyTypingMethodSwitchKey()); keys_.back()->setCustomLayout(3.0, true);
    }

    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NormalKey("a", 38, "A", true));
    keys_.emplace_back(new NormalKey("s", 39, "S", true));
    keys_.emplace_back(new NormalKey("d", 40, "D", true));
    keys_.emplace_back(new NormalKey("f", 41, "F", true));
    keys_.emplace_back(new NormalKey("g", 42, "G", true));
    keys_.emplace_back(new NormalKey("h", 43, "H", true));
    keys_.emplace_back(new NormalKey("j", 44, "J", true));
    keys_.emplace_back(new NormalKey("k", 45, "K", true));
    keys_.emplace_back(new NormalKey("l", 46, "L", true));
    keys_.emplace_back(new EnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyMarkKey("4", "4", "４"));
        keys_.emplace_back(new AnthyMarkKey("5", "5", "５"));
        keys_.emplace_back(new AnthyMarkKey("6", "6", "６")); keys_.back()->setCustomLayout(1.0, true);
    } else {
        keys_.emplace_back(new AnthyInputModeSwitchKey()); keys_.back()->setCustomLayout(3.0, true);
    }

    keys_.emplace_back(new ShiftToggleKey());
    keys_.emplace_back(new NormalKey("z", 52, "Z", true));
    keys_.emplace_back(new NormalKey("x", 53, "X", true));
    keys_.emplace_back(new NormalKey("c", 54, "C", true));
    keys_.emplace_back(new NormalKey("v", 55, "V", true));
    keys_.emplace_back(new NormalKey("b", 56, "B", true));
    keys_.emplace_back(new NormalKey("n", 57, "N", true));
    keys_.emplace_back(new NormalKey("m", 58, "M", true));
    keys_.emplace_back(new AnthyMarkKey("minus", "-", "ー"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyMarkKey("1", "1", "１"));
        keys_.emplace_back(new AnthyMarkKey("2", "2", "２"));
        keys_.emplace_back(new AnthyMarkKey("3", "3", "３")); keys_.back()->setCustomLayout(1.0, true);
    } else {
        keys_.emplace_back(new EmptyKey()); keys_.back()->setCustomLayout(3.0, true);
    }

    keys_.emplace_back(new AnthyModeSwitchKey());
    keys_.emplace_back(new ZenkakuHankakuKey());
    keys_.emplace_back(new AnthyMarkKey("comma", ",", "、"));
    keys_.emplace_back(new AnthyMarkKey("period", ".", "。"));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new AnthyMarkKey("exclam", "!", "！"));
    keys_.emplace_back(new AnthyMarkKey("question", "?", "？"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyMarkKey("0", "0", "０"));
        keys_.emplace_back(new AnthyMarkKey("period", ".", "。"));
    } else {
        keys_.emplace_back(new EmptyKey()); keys_.back()->setCustomLayout(2.0);
    }
    keys_.emplace_back(new AnthyNumpadModeSwitchKey());
}

void AnthyKeyboard::setMarkKeys() {
    keys_.clear();
    keys_.emplace_back(new AnthyMarkKey("bracketleft", "[", "「"));
    keys_.emplace_back(new AnthyMarkKey("bracketright", "]", "」"));
    keys_.emplace_back(new AnthyMarkKey("braceleft", "{", "｛"));
    keys_.emplace_back(new AnthyMarkKey("braceright", "}", "｝"));
    keys_.emplace_back(new AnthyMarkKey("numbersign", "#", "＃"));
    keys_.emplace_back(new AnthyMarkKey("percent", "%", "％"));
    keys_.emplace_back(new AnthyMarkKey("asciicircum", "^", "＾"));
    keys_.emplace_back(new AnthyMarkKey("asterisk", "*", "＊"));
    keys_.emplace_back(new AnthyMarkKey("plus", "+", "＋"));
    keys_.emplace_back(new AnthyMarkKey("equal", "=", "＝"));
    keys_.emplace_back(new BackSpaceKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyMarkKey("7", "7", "７"));
        keys_.emplace_back(new AnthyMarkKey("8", "8", "８"));
        keys_.emplace_back(new AnthyMarkKey("9", "9", "９")); keys_.back()->setCustomLayout(1.0, true);
    } else {
        keys_.emplace_back(new AnthyTypingMethodSwitchKey()); keys_.back()->setCustomLayout(3.0, true);
    }

    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new AnthyMarkKey("slash", "/", "・"));
    keys_.emplace_back(new AnthyMarkKey("backslash", "\\", "＼"));
    keys_.emplace_back(new AnthyMarkKey("colon", ":", "："));
    keys_.emplace_back(new AnthyMarkKey("semicolon", ";", "；"));
    keys_.emplace_back(new AnthyMarkKey("parenleft", "(", "（"));
    keys_.emplace_back(new AnthyMarkKey("parenright", ")", "）"));
    keys_.emplace_back(new AnthyMarkKey("ampersand", "&", "＆"));
    keys_.emplace_back(new AnthyMarkKey("at", "@", "＠"));
    // `FcitxKey_yen: 0x00a5` does not work in fcitx5-anthy,
    // so use `FcitxKey_backslash` for Zenkaku.
    keys_.emplace_back(new AnthyMarkKey("backslash", "\u00A5", "＼"));
    keys_.emplace_back(new EnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyMarkKey("4", "4", "４"));
        keys_.emplace_back(new AnthyMarkKey("5", "5", "５"));
        keys_.emplace_back(new AnthyMarkKey("6", "6", "６")); keys_.back()->setCustomLayout(1.0, true);
    } else {
        keys_.emplace_back(new AnthyInputModeSwitchKey()); keys_.back()->setCustomLayout(3.0, true);
    }

    keys_.emplace_back(new ShiftToggleKey());
    keys_.emplace_back(new AnthyMarkKey("quotedbl", "\"", "”"));
    keys_.emplace_back(new AnthyMarkKey("apostrophe", "\'", "’"));
    keys_.emplace_back(new AnthyMarkKey("underscore", "_", "＿"));
    keys_.emplace_back(new AnthyMarkKey("bar", "|", "｜"));
    keys_.emplace_back(new AnthyMarkKey("asciitilde", "~", "〜"));
    keys_.emplace_back(new AnthyMarkKey("less", "<", "＜"));
    keys_.emplace_back(new AnthyMarkKey("greater", ">", "＞"));
    keys_.emplace_back(new AnthyMarkKey("minus", "-", "ー"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyMarkKey("1", "1", "１"));
        keys_.emplace_back(new AnthyMarkKey("2", "2", "２"));
        keys_.emplace_back(new AnthyMarkKey("3", "3", "３")); keys_.back()->setCustomLayout(1.0, true);
    } else {
        keys_.emplace_back(new EmptyKey()); keys_.back()->setCustomLayout(3.0, true);
    }

    keys_.emplace_back(new AnthyModeSwitchKey());
    keys_.emplace_back(new ZenkakuHankakuKey());
    keys_.emplace_back(new AnthyMarkKey("comma", ",", "、"));
    keys_.emplace_back(new AnthyMarkKey("period", ".", "。"));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new AnthyMarkKey("exclam", "!", "！"));
    keys_.emplace_back(new AnthyMarkKey("question", "?", "？"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyMarkKey("0", "0", "０"));
        keys_.emplace_back(new AnthyMarkKey("period", ".", "。"));
    } else {
        keys_.emplace_back(new EmptyKey()); keys_.back()->setCustomLayout(2.0);
    }
    keys_.emplace_back(new AnthyNumpadModeSwitchKey());
}

void AnthyKeyboard::setTextJisKanaKeys() {
    keys_.clear();
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.4);
    keys_.emplace_back(new AnthyKanaKey("ぬ", 10, "", "1", "", true));
    keys_.emplace_back(new AnthyKanaKey("ふ", 11, "", "2", "", true));
    keys_.emplace_back(new AnthyKanaKey("あ", 12, "ぁ", "3", "numbersign", true));
    keys_.emplace_back(new AnthyKanaKey("う", 13, "ぅ", "4", "dollar", true));
    keys_.emplace_back(new AnthyKanaKey("え", 14, "ぇ", "5", "percent", true));
    keys_.emplace_back(new AnthyKanaKey("お", 15, "ぉ", "6", "ampersand", true));
    keys_.emplace_back(new AnthyKanaKey("や", 16, "ゃ", "7", "apostrophe", true));
    keys_.emplace_back(new AnthyKanaKey("ゆ", 17, "ゅ", "8", "parenleft", true));
    keys_.emplace_back(new AnthyKanaKey("よ", 18, "ょ", "9", "parenright", true));
    keys_.emplace_back(new AnthyKanaKey("わ", 19, "を", "0", "asciitilde", true));
    keys_.emplace_back(new AnthyKanaKey("ほ", 19, "", "minus", ""));
    keys_.emplace_back(new AnthyKanaKey("へ", 19, "", "asciicircum", ""));
    keys_.emplace_back(new AnthyKanaKey("ー", 20, "", "backslash", "")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.4);
    keys_.emplace_back(new AnthyKanaKey("た", 24, "", "q", "Q"));
    keys_.emplace_back(new AnthyKanaKey("て", 25, "", "w", "W"));
    keys_.emplace_back(new AnthyKanaKey("い", 26, "ぃ", "e", "E"));
    keys_.emplace_back(new AnthyKanaKey("す", 27, "", "r", "R"));
    keys_.emplace_back(new AnthyKanaKey("か", 28, "ヵ", "t", "T"));
    keys_.emplace_back(new AnthyKanaKey("ん", 29, "", "y", "Y"));
    keys_.emplace_back(new AnthyKanaKey("な", 30, "", "u", "U"));
    keys_.emplace_back(new AnthyKanaKey("に", 31, "", "i", "I"));
    keys_.emplace_back(new AnthyKanaKey("ら", 32, "", "o", "O"));
    keys_.emplace_back(new AnthyKanaKey("せ", 33, "", "p", "P"));
    keys_.emplace_back(new AnthyKanaKey("゛", 34, "", "at", ""));
    keys_.emplace_back(new AnthyKanaKey("゜", 35, "「", "bracketleft", "braceleft"));
    keys_.emplace_back(new BackSpaceKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyKanaNumPadKey("7"));
        keys_.emplace_back(new AnthyKanaNumPadKey("8"));
        keys_.emplace_back(new AnthyKanaNumPadKey("9")); keys_.back()->setCustomLayout(1.0, true);
    } else {
        keys_.emplace_back(new AnthyTypingMethodSwitchKey()); keys_.back()->setCustomLayout(3.0, true);
    }

    keys_.emplace_back(new AnthyKanaKey("ち", 38, "", "a", "A"));
    keys_.emplace_back(new AnthyKanaKey("と", 39, "", "s", "S"));
    keys_.emplace_back(new AnthyKanaKey("し", 40, "", "d", "D"));
    keys_.emplace_back(new AnthyKanaKey("は", 41, "ゎ", "f", "F"));
    keys_.emplace_back(new AnthyKanaKey("き", 42, "", "g", "G"));
    keys_.emplace_back(new AnthyKanaKey("く", 43, "", "h", "H"));
    keys_.emplace_back(new AnthyKanaKey("ま", 44, "", "j", "J"));
    keys_.emplace_back(new AnthyKanaKey("の", 45, "", "k", "K"));
    keys_.emplace_back(new AnthyKanaKey("り", 46, "", "l", "L"));
    keys_.emplace_back(new AnthyKanaKey("れ", 47, "", "semicolon", ""));
    keys_.emplace_back(new AnthyKanaKey("け", 48, "", "colon", ""));
    keys_.emplace_back(new AnthyKanaKey("む", 49, "」", "bracketright", "braceright"));
    keys_.emplace_back(new EnterKey()); keys_.back()->setCustomLayout(1.4);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyKanaNumPadKey("4"));
        keys_.emplace_back(new AnthyKanaNumPadKey("5"));
        keys_.emplace_back(new AnthyKanaNumPadKey("6")); keys_.back()->setCustomLayout(1.0, true);
    } else {
        keys_.emplace_back(new AnthyInputModeSwitchKey()); keys_.back()->setCustomLayout(3.0, true);
    }

    keys_.emplace_back(new ShiftToggleKey()); keys_.back()->setCustomLayout(1.0);
    keys_.emplace_back(new AnthyKanaKey("つ", 52, "っ", "z", "Z"));
    keys_.emplace_back(new AnthyKanaKey("さ", 53, "", "x", "X"));
    keys_.emplace_back(new AnthyKanaKey("そ", 54, "", "c", "C"));
    keys_.emplace_back(new AnthyKanaKey("ひ", 55, "ゐ", "v", "V"));
    keys_.emplace_back(new AnthyKanaKey("こ", 56, "", "b", "B"));
    keys_.emplace_back(new AnthyKanaKey("み", 57, "", "n", "N"));
    keys_.emplace_back(new AnthyKanaKey("も", 58, "", "m", "M"));
    keys_.emplace_back(new AnthyKanaKey("ね", 59, "", "comma", ""));
    keys_.emplace_back(new AnthyKanaKey("る", 60, "", "period", ""));
    keys_.emplace_back(new AnthyKanaKey("め", 61, "", "slash", ""));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyKanaNumPadKey("1"));
        keys_.emplace_back(new AnthyKanaNumPadKey("2"));
        keys_.emplace_back(new AnthyKanaNumPadKey("3")); keys_.back()->setCustomLayout(1.0, true);
    } else {
        keys_.emplace_back(new EmptyKey()); keys_.back()->setCustomLayout(3.0, true);
    }

    keys_.emplace_back(new AnthyModeSwitchKey());
    keys_.emplace_back(new ZenkakuHankakuKey());
    keys_.emplace_back(new MarkKey("、", "less", 0, true));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(3.0);
    keys_.emplace_back(new MarkKey("。", "greater", 0, true));
    keys_.emplace_back(new AnthyKanaKey("ろ", 62, "", "underscore", "")); keys_.back()->setCustomLayout(1.25);
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    if (numpadMode_ == AnthyNumpadMode::Number) {
        keys_.emplace_back(new AnthyKanaNumPadKey("0"));
        keys_.emplace_back(new MarkKey("."));
    } else {
        keys_.emplace_back(new EmptyKey()); keys_.back()->setCustomLayout(2.0);
    }
    keys_.emplace_back(new AnthyNumpadModeSwitchKey());
}

}
