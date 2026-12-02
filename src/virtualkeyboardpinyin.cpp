/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeyboardpinyin.h"
#if USE_CUSTOM_LAYOUT
#include <set>
#include "virtualkeyboardlayout.h"
#endif

namespace fcitx::virtualkeyboardui {

#if USE_CUSTOM_LAYOUT
namespace {

/// The classes the standard Pinyin keyboard can wire: the general keys used
/// by the bundled zh_CN.json and the built-in Text/Mark/AdditionalMark
/// arrays, plus the four Pinyin-specific keys. The general ModeSwitchKey is
/// not adopted: its switchState() and currentIndex() only wire the ru, us
/// and ko keyboards, so a zh_CN layer carrying it would switch nothing.
/// Language-specific classes of other keyboards (Chewing*, Anthy*,
/// ZenkakuHankakuKey) require a different I18nKeyboard subtype, and
/// CustomModeSwitchKey requires CustomKeyboard's own state. Case variants
/// and unknown classes are rejected too, and the layer falls back to the
/// built-in array.
const std::set<std::string> pinyinAllowedKeyClasses = {
    "NormalKey",   "DummyKey",          "ShiftToggleKey",
    "LanguageSwitchKey", "NumberKey",   "BackSpaceKey",
    "SpaceKey",    "EnterKey",          "MarkKey",
    "UpKey",       "DownKey",           "LeftKey",
    "RightKey",    "PinyinModeSwitchKey",
    "PinyinSpaceKey", "PinyinEnterKey", "PinyinMarkToggleKey",
};

/// Pinyin displays two modes (Text and Mark); the additional-mark page is
/// the same Mark mode with the toggle flag on. The bundled zh_CN.json
/// declares the same two states on its ModeSwitchKey metadata.
constexpr int pinyinNumberOfStates = 2;

/// The bundled standard zh_CN layout file, relative to a PkgData directory.
/// Fetching, parsing and validation are shared with the other standard
/// language layouts (see KeyboardLayout::fetchLanguageLayout()).
constexpr const char *pinyinStandardLayoutPath =
    "virtualkeyboardui/virtualkeyboardui-zh_CN.json";

} // namespace
#endif

void PinyinKeyboard::updateKeys() {
#if USE_CUSTOM_LAYOUT
    // The three JSON layers are the Text, Mark and additional-Mark pages
    // of this keyboard's own state, so no mode array is required. Any
    // failure falls through to the built-in arrays while mode_ and
    // isAdditionalMarkOn_ stay as requested, keeping state and keys
    // consistent.
    const size_t layer = mode_ == PinyinKeyboardMode::Text
        ? 0
        : (isAdditionalMarkOn_ ? 2 : 1);
    if (ensureLayoutSnapshot() && loadLayerKeys(layer)) {
        return;
    }
#endif
    if (mode_ == PinyinKeyboardMode::Text) {
        setTextKeys();
        return;
    }
    if (isAdditionalMarkOn()) {
        setAdditionalMarkKeys();
    } else {
        setMarkKeys();
    }
}

void PinyinKeyboard::switchMode() {
    if (mode_ == PinyinKeyboardMode::Text) {
        mode_ = PinyinKeyboardMode::Mark;
    } else {
        mode_ = PinyinKeyboardMode::Text;
    }

    updateKeys();
}

void PinyinKeyboard::toggleMark() {
    isAdditionalMarkOn_ = !isAdditionalMarkOn_;
    updateKeys();
}

#if USE_CUSTOM_LAYOUT
PinyinKeyboard::PinyinKeyboard() = default;

PinyinKeyboard::~PinyinKeyboard() {
    // I18nKeyboard::keys_ would otherwise outlive loader_ and its JSON tree.
    // Destroy borrowed-label keys first.
    keys_.clear();
}

bool PinyinKeyboard::ensureLayoutSnapshot() {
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
            KeyboardLayout::fetchLanguageLayout(pinyinStandardLayoutPath);
        return loader_ != nullptr;
    } catch (const std::exception &error) {
        FCITX_ERROR() << "Failed to fetch standard Pinyin keyboard layout: "
                      << error.what();
        return false;
    }
}

bool PinyinKeyboard::loadLayerKeys(size_t layer) {
    try {
        // Parse a candidate over the in-memory JSON snapshot, not the
        // filesystem. A failed layer keeps the current keys and loader.
        auto candidate =
            std::unique_ptr<KeyboardLayout>(new KeyboardLayout(*loader_));
        if (!candidate->loadLayerStrict(layer, pinyinAllowedKeyClasses,
                                        pinyinNumberOfStates)) {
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
        FCITX_ERROR() << "Failed to load Pinyin keyboard layer: "
                      << error.what();
        return false;
    }
}
#endif

const char* PinyinSpaceKey::label(VirtualKeyboard *keyboard) const {
    return keyboard->isPreediting() ? "选定" : "空格";
}

const char* PinyinEnterKey::label(VirtualKeyboard *keyboard) const {
    return keyboard->isPreediting() ? "确认" : "换行";
}

void PinyinMarkToggleKey::toggle(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<PinyinKeyboard>()->toggleMark();
}

bool PinyinMarkToggleKey::isOn(VirtualKeyboard *keyboard) {
    return keyboard->i18nKeyboard<PinyinKeyboard>()->isAdditionalMarkOn();
}

void PinyinModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<PinyinKeyboard>()->switchMode();
}

int PinyinModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    if (keyboard->i18nKeyboard<PinyinKeyboard>()->mode() == PinyinKeyboardMode::Text) {
        return 0;
    }
    return 1;
}

void PinyinKeyboard::setTextKeys() {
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
    keys_.emplace_back(new BackSpaceKey()); keys_.back()->setCustomLayout(1.0);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("7"));
    keys_.emplace_back(new NumberKey("8"));
    keys_.emplace_back(new NumberKey("9")); keys_.back()->setCustomLayout(1.0, true);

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
    keys_.emplace_back(new PinyinEnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("4"));
    keys_.emplace_back(new NumberKey("5"));
    keys_.emplace_back(new NumberKey("6")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new ShiftToggleKey());
    keys_.emplace_back(new NormalKey("z", 52, "Z", true));
    keys_.emplace_back(new NormalKey("x", 53, "X", true));
    keys_.emplace_back(new NormalKey("c", 54, "C", true));
    keys_.emplace_back(new NormalKey("v", 55, "V", true));
    keys_.emplace_back(new NormalKey("b", 56, "B", true));
    keys_.emplace_back(new NormalKey("n", 57, "N", true));
    keys_.emplace_back(new NormalKey("m", 58, "M", true));
    keys_.emplace_back(new MarkKey("、", "backslash"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("1"));
    keys_.emplace_back(new NumberKey("2"));
    keys_.emplace_back(new NumberKey("3")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new PinyinModeSwitchKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("，", "comma"));
    keys_.emplace_back(new MarkKey("。", "period"));
    keys_.emplace_back(new PinyinSpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("！", "exclam"));
    keys_.emplace_back(new MarkKey("？", "question"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("0")); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

void PinyinKeyboard::setMarkKeys() {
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
    keys_.emplace_back(new NumberKey("7"));
    keys_.emplace_back(new NumberKey("8"));
    keys_.emplace_back(new NumberKey("9")); keys_.back()->setCustomLayout(1.0, true);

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
    keys_.emplace_back(new PinyinEnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("4"));
    keys_.emplace_back(new NumberKey("5"));
    keys_.emplace_back(new NumberKey("6")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new PinyinMarkToggleKey());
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
    keys_.emplace_back(new NumberKey("1"));
    keys_.emplace_back(new NumberKey("2"));
    keys_.emplace_back(new NumberKey("3")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new PinyinModeSwitchKey());  keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("，"));
    keys_.emplace_back(new MarkKey("。"));
    keys_.emplace_back(new PinyinSpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("！"));
    keys_.emplace_back(new MarkKey("？"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("0")); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

void PinyinKeyboard::setAdditionalMarkKeys() {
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
    keys_.emplace_back(new NumberKey("7"));
    keys_.emplace_back(new NumberKey("8"));
    keys_.emplace_back(new NumberKey("9")); keys_.back()->setCustomLayout(1.0, true);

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
    keys_.emplace_back(new PinyinEnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("4"));
    keys_.emplace_back(new NumberKey("5"));
    keys_.emplace_back(new NumberKey("6")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new PinyinMarkToggleKey());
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
    keys_.emplace_back(new NumberKey("1"));
    keys_.emplace_back(new NumberKey("2"));
    keys_.emplace_back(new NumberKey("3")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new PinyinModeSwitchKey());  keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("，"));
    keys_.emplace_back(new MarkKey("。"));
    keys_.emplace_back(new PinyinSpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("！"));
    keys_.emplace_back(new MarkKey("？"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("0")); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

}
