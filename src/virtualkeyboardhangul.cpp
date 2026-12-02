/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeyboardhangul.h"
#if USE_CUSTOM_LAYOUT
#include <set>
#include "virtualkeyboardlayout.h"
#endif

namespace fcitx::virtualkeyboardui {

#if USE_CUSTOM_LAYOUT
namespace {

/// The classes the standard KO keyboard can wire: the general keys used by
/// the bundled ko.json and the built-in Text/Mark arrays, plus the general
/// ModeSwitchKey, whose switchState() and currentIndex() reach
/// HangulKeyboard for languageCode "ko" (see virtualkeygeneral.cpp).
/// Language-specific classes (Pinyin*, Chewing*, Anthy*, ZenkakuHankakuKey)
/// require a different I18nKeyboard subtype, and CustomModeSwitchKey
/// requires CustomKeyboard's own state, so neither is adopted here. Case
/// variants and unknown classes are rejected too, and the layer falls back
/// to the built-in arrays. The set is a KO constant even while it matches
/// US and RU: each language decides what its own keyboard can wire.
const std::set<std::string> koAllowedKeyClasses = {
    "NormalKey",   "DummyKey",          "ShiftToggleKey",
    "LanguageSwitchKey",
    "NumberKey",   "BackSpaceKey",      "SpaceKey",
    "EnterKey",    "MarkKey",           "UpKey",
    "DownKey",     "LeftKey",           "RightKey",
    "ModeSwitchKey",
};

/// KO displays two states (Text and Mark), the same count as its built-in
/// switch key and the ko.json ModeSwitchKey metadata.
constexpr int koNumberOfStates = 2;

/// The bundled standard KO layout file, relative to a PkgData directory.
/// Fetching, parsing and validation are shared with the other standard
/// language layouts (see KeyboardLayout::fetchLanguageLayout()). The file
/// spells four rows per layer through layerOffset [1, 5]; that grouping is
/// the shared loader's job, not a KO special case.
constexpr const char *koStandardLayoutPath =
    "virtualkeyboardui/virtualkeyboardui-ko.json";

} // namespace
#endif

void HangulKeyboard::updateKeys() {
#if USE_CUSTOM_LAYOUT
    // Text and Mark are the layer indexes of the standard KO JSON: this
    // language keyboard maps its own modes to layers, so no mode array is
    // required. Any failure falls through to the built-in arrays while the
    // mode stays as requested, keeping mode and keys consistent.
    const size_t layer = static_cast<size_t>(mode_);
    if (ensureLayoutSnapshot() && loadLayerKeys(layer)) {
        return;
    }
#endif
    if (mode_ == HangulKeyboardMode::Mark) {
        setMarkKeys();
        return;
    }

    setTextKeys();
}

void HangulKeyboard::switchMode() {
    if (mode_ == HangulKeyboardMode::Text) {
        mode_ = HangulKeyboardMode::Mark;
    } else {
        mode_ = HangulKeyboardMode::Text;
    }

    updateKeys();
}

#if USE_CUSTOM_LAYOUT
HangulKeyboard::HangulKeyboard() = default;

HangulKeyboard::~HangulKeyboard() {
    // I18nKeyboard::keys_ would otherwise outlive loader_ and its JSON tree.
    // Destroy borrowed-label keys first.
    keys_.clear();
}

bool HangulKeyboard::ensureLayoutSnapshot() {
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
        // built-in arrays are used.
        loader_ = KeyboardLayout::fetchLanguageLayout(koStandardLayoutPath);
        return loader_ != nullptr;
    } catch (const std::exception &error) {
        FCITX_ERROR() << "Failed to fetch standard KO keyboard layout: "
                      << error.what();
        return false;
    }
}

bool HangulKeyboard::loadLayerKeys(size_t layer) {
    try {
        // Parse a candidate over the in-memory JSON snapshot, not the
        // filesystem. A failed layer keeps the current keys and loader.
        // The shared strict loader reads only "keyName": the five ko.json
        // MarkKeys that spell "keyname" in lowercase stay label-only keys,
        // which is the current loader contract, not a KO special case.
        auto candidate =
            std::unique_ptr<KeyboardLayout>(new KeyboardLayout(*loader_));
        if (!candidate->loadLayerStrict(layer, koAllowedKeyClasses,
                                        koNumberOfStates)) {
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
        FCITX_ERROR() << "Failed to load KO keyboard layer: " << error.what();
        return false;
    }
}
#endif

void HangulModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<HangulKeyboard>()->switchMode();
}

int HangulModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    if (keyboard->i18nKeyboard<HangulKeyboard>()->mode() == HangulKeyboardMode::Text) {
        return 0;
    }
    return 1;
}

void HangulKeyboard::setTextKeys() {
    keys_.clear();
    keys_.emplace_back(new NormalKey("ᄇ", 24, "ᄈ", "q", "Q"));
    keys_.emplace_back(new NormalKey("ᄌ", 25, "ᄍ", "w", "W"));
    keys_.emplace_back(new NormalKey("ᄃ", 26, "ᄄ", "e", "E"));
    keys_.emplace_back(new NormalKey("ᄀ", 27, "ᄁ", "r", "R"));
    keys_.emplace_back(new NormalKey("ᄉ", 28, "ᄊ", "t", "T"));
    keys_.emplace_back(new NormalKey("ᅭ", 29, "", "y", "Y"));
    keys_.emplace_back(new NormalKey("ᅧ", 30, "", "u", "U"));
    keys_.emplace_back(new NormalKey("ᅣ", 31, "", "i", "I"));
    keys_.emplace_back(new NormalKey("ᅢ", 32, "ᅤ", "o", "O"));
    keys_.emplace_back(new NormalKey("ᅦ", 33, "ᅨ", "p", "P"));
    keys_.emplace_back(new BackSpaceKey()); keys_.back()->setCustomLayout(1.0);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("7"));
    keys_.emplace_back(new NumberKey("8"));
    keys_.emplace_back(new NumberKey("9")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NormalKey("ᄆ", 38, "", "a", "A"));
    keys_.emplace_back(new NormalKey("ᄂ", 39, "", "s", "S"));
    keys_.emplace_back(new NormalKey("ᄋ", 40, "", "d", "D"));
    keys_.emplace_back(new NormalKey("ᄅ", 41, "", "f", "F"));
    keys_.emplace_back(new NormalKey("ᄒ", 42, "", "g", "G"));
    keys_.emplace_back(new NormalKey("ᅩ", 43, "", "h", "H"));
    keys_.emplace_back(new NormalKey("ᅥ", 44, "", "j", "J"));
    keys_.emplace_back(new NormalKey("ᅡ", 45, "", "k", "K"));
    keys_.emplace_back(new NormalKey("ᅵ", 46, "", "l", "L"));
    keys_.emplace_back(new EnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("4"));
    keys_.emplace_back(new NumberKey("5"));
    keys_.emplace_back(new NumberKey("6")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new ShiftToggleKey());
    keys_.emplace_back(new NormalKey("ᄏ", 52, "", "z", "Z"));
    keys_.emplace_back(new NormalKey("ᄐ", 53, "", "x", "X"));
    keys_.emplace_back(new NormalKey("ᄎ", 54, "", "c", "C"));
    keys_.emplace_back(new NormalKey("ᄑ", 55, "", "v", "V"));
    keys_.emplace_back(new NormalKey("ᅲ", 56, "", "b", "B"));
    keys_.emplace_back(new NormalKey("ᅮ", 57, "", "n", "N"));
    keys_.emplace_back(new NormalKey("ᅳ", 58, "", "m", "M"));
    keys_.emplace_back(new MarkKey("-", "minus"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("1"));
    keys_.emplace_back(new NumberKey("2"));
    keys_.emplace_back(new NumberKey("3")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new HangulModeSwitchKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey(",", "comma"));
    keys_.emplace_back(new MarkKey(".", "period"));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("!", "exclam"));
    keys_.emplace_back(new MarkKey("?", "question"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("0")); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

void HangulKeyboard::setMarkKeys() {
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
    keys_.emplace_back(new MarkKey("&"));
    keys_.emplace_back(new MarkKey("@"));
    keys_.emplace_back(new MarkKey("\u20A9")); // won sign
    keys_.emplace_back(new EnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("4"));
    keys_.emplace_back(new NumberKey("5"));
    keys_.emplace_back(new NumberKey("6")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new DummyKey());
    keys_.emplace_back(new MarkKey("\""));
    keys_.emplace_back(new MarkKey("\'"));
    keys_.emplace_back(new MarkKey("_"));
    keys_.emplace_back(new MarkKey("|"));
    keys_.emplace_back(new MarkKey("~"));
    keys_.emplace_back(new MarkKey("<"));
    keys_.emplace_back(new MarkKey(">"));
    keys_.emplace_back(new MarkKey("-"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("1"));
    keys_.emplace_back(new NumberKey("2"));
    keys_.emplace_back(new NumberKey("3")); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new HangulModeSwitchKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey(","));
    keys_.emplace_back(new MarkKey("."));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("!"));
    keys_.emplace_back(new MarkKey("?"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("0")); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

}
