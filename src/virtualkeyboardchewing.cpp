/*
 * SPDX-FileCopyrightText: 2022-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeyboardchewing.h"
#if USE_CUSTOM_LAYOUT
#include <set>
#include "virtualkeyboardlayout.h"
#endif

namespace fcitx::virtualkeyboardui {

#if USE_CUSTOM_LAYOUT
namespace {

/// The classes the standard Chewing keyboard can wire: the general keys used
/// by the bundled zh_TW.json and the built-in Text/Mark/AdditionalMark
/// arrays, plus the six Chewing-specific keys. The general ModeSwitchKey is
/// not adopted: its switchState() and currentIndex() only wire the ru, us
/// and ko keyboards, so a zh_TW layer carrying it would switch nothing. The
/// general SpaceKey, EnterKey and NumberKey are not adopted either: every
/// Chewing row wires the Chewing* forms, whose labels and candidate-mode
/// behaviour this keyboard depends on, and the bundled data and the built-in
/// arrays never use the plain forms. Language-specific classes of other
/// keyboards (Pinyin*, Anthy*, ZenkakuHankakuKey) require a different
/// I18nKeyboard subtype, and CustomModeSwitchKey requires CustomKeyboard's
/// own state. Case variants and unknown classes are rejected too, and the
/// layer falls back to the built-in array.
const std::set<std::string> chewingAllowedKeyClasses = {
    "NormalKey",    "DummyKey",           "LanguageSwitchKey",
    "BackSpaceKey", "MarkKey",            "UpKey",
    "DownKey",      "LeftKey",            "RightKey",
    "ChewingNumberKey",  "ChewingNumPadKey",
    "ChewingEnterKey",   "ChewingSpaceKey",
    "ChewingModeSwitchKey", "ChewingMarkToggleKey",
};

/// Chewing displays two modes (Text and Mark); the additional-mark page is
/// the same Mark mode with the toggle flag on. The bundled zh_TW.json
/// declares the same two states on its ModeSwitchKey metadata.
constexpr int chewingNumberOfStates = 2;

/// The bundled standard zh_TW layout file, relative to a PkgData directory.
/// Fetching, parsing and validation are shared with the other standard
/// language layouts (see KeyboardLayout::fetchLanguageLayout()).
constexpr const char *chewingStandardLayoutPath =
    "virtualkeyboardui/virtualkeyboardui-zh_TW.json";

} // namespace
#endif

void ChewingKeyboard::updateKeys() {
#if USE_CUSTOM_LAYOUT
    // The three JSON layers are the Text, Mark and additional-Mark pages
    // of this keyboard's own state, so no mode array is required. Any
    // failure falls through to the built-in arrays while mode_ and
    // isAdditionalMarkOn_ stay as requested, keeping state and keys
    // consistent.
    const size_t layer = mode_ == ChewingKeyboardMode::Text
        ? 0
        : (isAdditionalMarkOn_ ? 2 : 1);
    if (ensureLayoutSnapshot() && loadLayerKeys(layer)) {
        return;
    }
#endif
    if (mode_ == ChewingKeyboardMode::Text) {
        setTextKeys();
        return;
    }
    if (isAdditionalMarkOn()) {
        setAdditionalMarkKeys();
    } else {
        setMarkKeys();
    }
}

void ChewingKeyboard::switchMode() {
    if (mode_ == ChewingKeyboardMode::Text) {
        mode_ = ChewingKeyboardMode::Mark;
    } else {
        mode_ = ChewingKeyboardMode::Text;
    }

    updateKeys();
}

void ChewingKeyboard::toggleMark() {
    isAdditionalMarkOn_ = !isAdditionalMarkOn_;
    updateKeys();
}

#if USE_CUSTOM_LAYOUT
ChewingKeyboard::ChewingKeyboard() = default;

ChewingKeyboard::~ChewingKeyboard() {
    // I18nKeyboard::keys_ would otherwise outlive loader_ and its JSON tree.
    // Destroy borrowed-label keys first.
    keys_.clear();
}

bool ChewingKeyboard::ensureLayoutSnapshot() {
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
            KeyboardLayout::fetchLanguageLayout(chewingStandardLayoutPath);
        return loader_ != nullptr;
    } catch (const std::exception &error) {
        FCITX_ERROR() << "Failed to fetch standard Chewing keyboard layout: "
                      << error.what();
        return false;
    }
}

bool ChewingKeyboard::loadLayerKeys(size_t layer) {
    try {
        // Parse a candidate over the in-memory JSON snapshot, not the
        // filesystem. A failed layer keeps the current keys and loader.
        auto candidate =
            std::unique_ptr<KeyboardLayout>(new KeyboardLayout(*loader_));
        if (!candidate->loadLayerStrict(layer, chewingAllowedKeyClasses,
                                        chewingNumberOfStates)) {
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
        FCITX_ERROR() << "Failed to load Chewing keyboard layer: "
                      << error.what();
        return false;
    }
}
#endif

const char* ChewingNumberKey::label(VirtualKeyboard *keyboard) const {
    // `ㄅ` is NumberKey of `1`, and `1` is used for selecting a candidate while selecting candidates.
    // So need to change the label while selecting candidates.
    if (keyboard->isSelectingCandidates())
    {
        return number_.c_str();
    }

    return label_.c_str();
}

void ChewingNumPadKey::click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) {
    FCITX_KEYBOARD() << "ChewingNumPadKey pushed";

    // In order to numpad-keys can select candidates too.
    // Number sym keys input chewings such as `ㄅ`, so we need `commitString` to input number chars.
    if (keyboard->isSelectingCandidates()) {
        auto event = KeyEvent(inputContext, fcitx::Key(name_), isRelease);
        inputContext->keyEvent(event);
        return;
    }

    if (isRelease) return;

    inputContext->commitString(label(keyboard));
}

const char* ChewingEnterKey::label(VirtualKeyboard *keyboard) const {
    return keyboard->isPreediting() ? "確認" : "換行";
}

void ChewingEnterKey::click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) {
    // In fcitx5-chewing, EnterKey does nothing while selecting candidates.
    // This is weird because EnterKey displays `確認`.
    // So send `Up` key in order to cancel selecting.
    if (keyboard->isSelectingCandidates())
    {
        auto event = KeyEvent(inputContext, fcitx::Key("Up"), isRelease);
        inputContext->keyEvent(event);
        return;
    }

    super::click(keyboard, inputContext, isRelease);
}

const char* ChewingSpaceKey::label(VirtualKeyboard *keyboard) const {
    return keyboard->isPreediting() ? "一聲/變換" : "空格";
}

void ChewingModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<ChewingKeyboard>()->switchMode();
    // Because this switching changes the size of the keyboard.
    keyboard->updateInputPanel();
}

int ChewingModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    if (keyboard->i18nKeyboard<ChewingKeyboard>()->mode() == ChewingKeyboardMode::Text) {
        return 0;
    }
    return 1;
}

void ChewingMarkToggleKey::toggle(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<ChewingKeyboard>()->toggleMark();
}

bool ChewingMarkToggleKey::isOn(VirtualKeyboard *keyboard) {
    return keyboard->i18nKeyboard<ChewingKeyboard>()->isAdditionalMarkOn();
}

void ChewingKeyboard::setTextKeys() {
    keys_.clear();
    keys_.emplace_back(new ChewingNumberKey("ㄅ", "1", 10));
    keys_.emplace_back(new ChewingNumberKey("ㄉ", "2", 11));
    // want to set Top-align to these labels: ˇ, `, ´, ˙,
    // but it is difficult because the number muse be Center-align...
    keys_.emplace_back(new ChewingNumberKey("ˇ", "3", 12));
    keys_.emplace_back(new ChewingNumberKey("`", "4", 13));
    keys_.emplace_back(new ChewingNumberKey("ㄓ", "5", 14));
    keys_.emplace_back(new ChewingNumberKey("´", "6", 15));
    keys_.emplace_back(new ChewingNumberKey("˙", "7", 16));
    keys_.emplace_back(new ChewingNumberKey("ㄚ", "8", 17));
    keys_.emplace_back(new ChewingNumberKey("ㄞ", "9", 18));
    keys_.emplace_back(new ChewingNumberKey("ㄢ", "0", 19));
    keys_.emplace_back(new NormalKey("ㄦ", 20, "", "minus", "")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new NormalKey("ㄆ", 24, "", "q", ""));
    keys_.emplace_back(new NormalKey("ㄊ", 25, "", "w", ""));
    keys_.emplace_back(new NormalKey("ㄍ", 26, "", "e", ""));
    keys_.emplace_back(new NormalKey("ㄐ", 27, "", "r", ""));
    keys_.emplace_back(new NormalKey("ㄔ", 28, "", "t", ""));
    keys_.emplace_back(new NormalKey("ㄗ", 29, "", "y", ""));
    keys_.emplace_back(new NormalKey("ㄧ", 30, "", "u", ""));
    keys_.emplace_back(new NormalKey("ㄛ", 31, "", "i", ""));
    keys_.emplace_back(new NormalKey("ㄟ", 32, "", "o", ""));
    keys_.emplace_back(new NormalKey("ㄣ", 33, "", "p", ""));
    keys_.emplace_back(new BackSpaceKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("7"));
    keys_.emplace_back(new ChewingNumPadKey("8"));
    keys_.emplace_back(new ChewingNumPadKey("9")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new NormalKey("ㄇ", 38, "", "a", ""));
    keys_.emplace_back(new NormalKey("ㄋ", 39, "", "s", ""));
    keys_.emplace_back(new NormalKey("ㄎ", 40, "", "d", ""));
    keys_.emplace_back(new NormalKey("ㄑ", 41, "", "f", ""));
    keys_.emplace_back(new NormalKey("ㄕ", 42, "", "g", ""));
    keys_.emplace_back(new NormalKey("ㄘ", 43, "", "h", ""));
    keys_.emplace_back(new NormalKey("ㄨ", 44, "", "j", ""));
    keys_.emplace_back(new NormalKey("ㄜ", 45, "", "k", ""));
    keys_.emplace_back(new NormalKey("ㄠ", 46, "", "l", ""));
    keys_.emplace_back(new NormalKey("ㄤ", 47, "", "semicolon", ""));
    keys_.emplace_back(new ChewingEnterKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("4"));
    keys_.emplace_back(new ChewingNumPadKey("5"));
    keys_.emplace_back(new ChewingNumPadKey("6")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new NormalKey("ㄈ", 52, "", "z", ""));
    keys_.emplace_back(new NormalKey("ㄌ", 53, "", "x", ""));
    keys_.emplace_back(new NormalKey("ㄏ", 54, "", "c", ""));
    keys_.emplace_back(new NormalKey("ㄒ", 55, "", "v", ""));
    keys_.emplace_back(new NormalKey("ㄖ", 56, "", "b", ""));
    keys_.emplace_back(new NormalKey("ㄙ", 57, "", "n", ""));
    keys_.emplace_back(new NormalKey("ㄩ", 58, "", "m", ""));
    keys_.emplace_back(new NormalKey("ㄝ", 59, "", "comma", ""));
    keys_.emplace_back(new NormalKey("ㄡ", 60, "", "period", ""));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("1"));
    keys_.emplace_back(new ChewingNumPadKey("2"));
    keys_.emplace_back(new ChewingNumPadKey("3")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new ChewingModeSwitchKey());
    keys_.emplace_back(new MarkKey("，", "less"));
    keys_.emplace_back(new MarkKey("。", "greater"));
    keys_.emplace_back(new ChewingSpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("！", "exclam"));
    keys_.emplace_back(new MarkKey("？", "question"));
    keys_.emplace_back(new NormalKey("ㄥ", 61, "", "slash", ""));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("0")); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

void ChewingKeyboard::setMarkKeys() {
    keys_.clear();
    keys_.emplace_back(new MarkKey("“"));
    keys_.emplace_back(new MarkKey("”"));
    keys_.emplace_back(new MarkKey("‘"));
    keys_.emplace_back(new MarkKey("’"));
    keys_.emplace_back(new MarkKey("（"));
    keys_.emplace_back(new MarkKey("）"));
    keys_.emplace_back(new MarkKey("「"));
    keys_.emplace_back(new MarkKey("」"));
    keys_.emplace_back(new MarkKey("『"));
    keys_.emplace_back(new MarkKey("』"));
    keys_.emplace_back(new BackSpaceKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("7"));
    keys_.emplace_back(new ChewingNumPadKey("8"));
    keys_.emplace_back(new ChewingNumPadKey("9")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new MarkKey("《"));
    keys_.emplace_back(new MarkKey("》"));
    keys_.emplace_back(new MarkKey("〈"));
    keys_.emplace_back(new MarkKey("〉"));
    keys_.emplace_back(new MarkKey("："));
    keys_.emplace_back(new MarkKey("；"));
    keys_.emplace_back(new MarkKey("—"));
    keys_.emplace_back(new MarkKey("…"));
    keys_.emplace_back(new MarkKey("@"));
    keys_.emplace_back(new ChewingEnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("4"));
    keys_.emplace_back(new ChewingNumPadKey("5"));
    keys_.emplace_back(new ChewingNumPadKey("6")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new ChewingMarkToggleKey());
    keys_.emplace_back(new MarkKey("·"));
    keys_.emplace_back(new MarkKey("～"));
    keys_.emplace_back(new MarkKey("￥"));
    keys_.emplace_back(new MarkKey("$"));
    keys_.emplace_back(new MarkKey("&"));
    keys_.emplace_back(new MarkKey("|"));
    keys_.emplace_back(new MarkKey("_"));
    keys_.emplace_back(new MarkKey("、"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("1"));
    keys_.emplace_back(new ChewingNumPadKey("2"));
    keys_.emplace_back(new ChewingNumPadKey("3")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new ChewingModeSwitchKey());
    keys_.emplace_back(new MarkKey("，"));
    keys_.emplace_back(new MarkKey("。"));
    keys_.emplace_back(new ChewingSpaceKey()); keys_.back()->setCustomLayout(3.0);
    keys_.emplace_back(new MarkKey("！"));
    keys_.emplace_back(new MarkKey("？"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("0")); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

void ChewingKeyboard::setAdditionalMarkKeys() {
    keys_.clear();
    keys_.emplace_back(new MarkKey("["));
    keys_.emplace_back(new MarkKey("]"));
    keys_.emplace_back(new MarkKey("{"));
    keys_.emplace_back(new MarkKey("}"));
    keys_.emplace_back(new MarkKey("#"));
    keys_.emplace_back(new MarkKey("%"));
    keys_.emplace_back(new MarkKey("^"));
    keys_.emplace_back(new MarkKey("*"));
    keys_.emplace_back(new MarkKey("+"));
    keys_.emplace_back(new MarkKey("="));
    keys_.emplace_back(new BackSpaceKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("7"));
    keys_.emplace_back(new ChewingNumPadKey("8"));
    keys_.emplace_back(new ChewingNumPadKey("9")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new MarkKey("/"));
    keys_.emplace_back(new MarkKey("\\"));
    keys_.emplace_back(new MarkKey(":"));
    keys_.emplace_back(new MarkKey(";"));
    keys_.emplace_back(new MarkKey("("));
    keys_.emplace_back(new MarkKey(")"));
    keys_.emplace_back(new MarkKey("-"));
    keys_.emplace_back(new MarkKey("~"));
    keys_.emplace_back(new MarkKey("@"));
    keys_.emplace_back(new ChewingEnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("4"));
    keys_.emplace_back(new ChewingNumPadKey("5"));
    keys_.emplace_back(new ChewingNumPadKey("6")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new ChewingMarkToggleKey());
    keys_.emplace_back(new MarkKey("\""));
    keys_.emplace_back(new MarkKey("\'"));
    keys_.emplace_back(new MarkKey("\u00A5"));
    keys_.emplace_back(new MarkKey("!"));
    keys_.emplace_back(new MarkKey("?"));
    keys_.emplace_back(new MarkKey("<"));
    keys_.emplace_back(new MarkKey(">"));
    keys_.emplace_back(new MarkKey("、"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("1"));
    keys_.emplace_back(new ChewingNumPadKey("2"));
    keys_.emplace_back(new ChewingNumPadKey("3")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new ChewingModeSwitchKey());
    keys_.emplace_back(new MarkKey("，"));
    keys_.emplace_back(new MarkKey("。"));
    keys_.emplace_back(new ChewingSpaceKey()); keys_.back()->setCustomLayout(3.0);
    keys_.emplace_back(new MarkKey("！"));
    keys_.emplace_back(new MarkKey("？"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new ChewingNumPadKey("0")); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

}
