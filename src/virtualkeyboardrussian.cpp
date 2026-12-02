/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeyboardrussian.h"
#if USE_CUSTOM_LAYOUT
#include <set>
#include "virtualkeyboardlayout.h"
#endif

namespace fcitx::virtualkeyboardui {

#if USE_CUSTOM_LAYOUT
namespace {

/// The classes the standard RU keyboard can wire: the general keys used by
/// the bundled ru.json and the built-in Text/Mark arrays, plus the general
/// ModeSwitchKey, whose switchState() and currentIndex() reach
/// RussianKeyboard for languageCode "ru" (see virtualkeygeneral.cpp).
/// Language-specific classes (Pinyin*, Chewing*, Anthy*, ZenkakuHankakuKey)
/// require a different I18nKeyboard subtype, and CustomModeSwitchKey
/// requires CustomKeyboard's own state, so neither is adopted here. Case
/// variants and unknown classes are rejected too, and the layer falls back
/// to the built-in arrays. The set is a RU constant even while it matches
/// US: each language decides what its own keyboard can wire.
const std::set<std::string> ruAllowedKeyClasses = {
    "NormalKey",   "DummyKey",          "ShiftToggleKey",
    "LanguageSwitchKey",
    "NumberKey",   "BackSpaceKey",      "SpaceKey",
    "EnterKey",    "MarkKey",           "UpKey",
    "DownKey",     "LeftKey",           "RightKey",
    "ModeSwitchKey",
};

/// RU displays two states (Text and Mark), the same count as its built-in
/// switch key and the ru.json ModeSwitchKey metadata.
constexpr int ruNumberOfStates = 2;

/// The bundled standard RU layout file, relative to a PkgData directory.
/// Fetching, parsing and validation are shared with the other standard
/// language layouts (see KeyboardLayout::fetchLanguageLayout()).
constexpr const char *ruStandardLayoutPath =
    "virtualkeyboardui/virtualkeyboardui-ru.json";

} // namespace
#endif

void RussianKeyboard::updateKeys() {
#if USE_CUSTOM_LAYOUT
    // Text and Mark are the layer indexes of the standard RU JSON: this
    // language keyboard maps its own modes to layers, so no mode array is
    // required. Any failure falls through to the built-in arrays while the
    // mode stays as requested, keeping mode and keys consistent.
    const size_t layer = static_cast<size_t>(mode_);
    if (ensureLayoutSnapshot() && loadLayerKeys(layer)) {
        return;
    }
#endif
    if (mode_ == RussianKeyboardMode::Mark) {
        setMarkKeys();
        return;
    }

    setCyrillicTextKeys();
}

void RussianKeyboard::switchMode() {
    if (mode_ == RussianKeyboardMode::Text) {
        mode_ = RussianKeyboardMode::Mark;
    } else {
        mode_ = RussianKeyboardMode::Text;
    }

    updateKeys();
}

#if USE_CUSTOM_LAYOUT
RussianKeyboard::RussianKeyboard() = default;

RussianKeyboard::~RussianKeyboard() {
    // I18nKeyboard::keys_ would otherwise outlive loader_ and its JSON tree.
    // Destroy borrowed-label keys first.
    keys_.clear();
}

bool RussianKeyboard::ensureLayoutSnapshot() {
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
        loader_ = KeyboardLayout::fetchLanguageLayout(ruStandardLayoutPath);
        return loader_ != nullptr;
    } catch (const std::exception &error) {
        FCITX_ERROR() << "Failed to fetch standard RU keyboard layout: "
                      << error.what();
        return false;
    }
}

bool RussianKeyboard::loadLayerKeys(size_t layer) {
    try {
        // Parse a candidate over the in-memory JSON snapshot, not the
        // filesystem. A failed layer keeps the current keys and loader.
        auto candidate =
            std::unique_ptr<KeyboardLayout>(new KeyboardLayout(*loader_));
        if (!candidate->loadLayerStrict(layer, ruAllowedKeyClasses,
                                        ruNumberOfStates)) {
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
        FCITX_ERROR() << "Failed to load RU keyboard layer: " << error.what();
        return false;
    }
}
#endif

void RussianModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<RussianKeyboard>()->switchMode();
}

int RussianModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    if (keyboard->i18nKeyboard<RussianKeyboard>()->mode() == RussianKeyboardMode::Text) {
        return 0;
    }
    return 1;
}

void RussianKeyboard::setCyrillicTextKeys() {
    keys_.clear();
    keys_.emplace_back(new RussianNormalKey("й", 24, "Й"));
    keys_.emplace_back(new RussianNormalKey("ц", 25, "Ц"));
    keys_.emplace_back(new RussianNormalKey("ч", 26, "Ч"));
    keys_.emplace_back(new RussianNormalKey("к", 27, "К"));
    keys_.emplace_back(new RussianNormalKey("е", 28, "Е"));
    keys_.emplace_back(new RussianNormalKey("н", 29, "Н"));
    keys_.emplace_back(new RussianNormalKey("г", 30, "Г"));
    keys_.emplace_back(new RussianNormalKey("ш", 31, "Ш"));
    keys_.emplace_back(new RussianNormalKey("щ", 32, "Щ"));
    keys_.emplace_back(new RussianNormalKey("з", 33, "З"));
    keys_.emplace_back(new RussianNormalKey("х", 34, "Х"));
    keys_.emplace_back(new RussianNormalKey("ъ", 35, "Ъ"));
    keys_.emplace_back(new BackSpaceKey()); keys_.back()->setCustomLayout(1.0);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("7", 16));
    keys_.emplace_back(new NumberKey("8", 17));
    keys_.emplace_back(new NumberKey("9", 18)); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new RussianDummyKey(20));
    keys_.emplace_back(new RussianNormalKey("ф", 38, "Ф"));
    keys_.emplace_back(new RussianNormalKey("ы", 39, "Ы"));
    keys_.emplace_back(new RussianNormalKey("в", 40, "В"));
    keys_.emplace_back(new RussianNormalKey("а", 41, "А"));
    keys_.emplace_back(new RussianNormalKey("п", 42, "П"));
    keys_.emplace_back(new RussianNormalKey("р", 43, "Р"));
    keys_.emplace_back(new RussianNormalKey("о", 44, "О"));
    keys_.emplace_back(new RussianNormalKey("л", 45, "Л"));
    keys_.emplace_back(new RussianNormalKey("д", 46, "Д"));
    keys_.emplace_back(new RussianNormalKey("ж", 47, "Ж"));
    keys_.emplace_back(new RussianNormalKey("э", 48, "Э"));
    keys_.emplace_back(new EnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("4", 13));
    keys_.emplace_back(new NumberKey("5", 14));
    keys_.emplace_back(new NumberKey("6", 15)); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new RussianShiftToggleKey());
    keys_.emplace_back(new RussianNormalKey("я", 52, "Я"));
    keys_.emplace_back(new RussianNormalKey("у", 53, "У"));
    keys_.emplace_back(new RussianNormalKey("с", 54, "С"));
    keys_.emplace_back(new RussianNormalKey("м", 55, "М"));
    keys_.emplace_back(new RussianNormalKey("и", 56, "И"));
    keys_.emplace_back(new RussianNormalKey("т", 57, "Т"));
    keys_.emplace_back(new RussianNormalKey("ь", 58, "Ь"));
    keys_.emplace_back(new RussianNormalKey("б", 59, "Б"));
    keys_.emplace_back(new RussianNormalKey("ю", 60, "Ю"));
    keys_.emplace_back(new RussianNormalKey("ё", 49, "Ё"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("1", 10));
    keys_.emplace_back(new NumberKey("2", 11));
    keys_.emplace_back(new NumberKey("3", 12)); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new RussianModeSwitchKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey(",", "", 61, true));
    keys_.emplace_back(new MarkKey(".", "", 61));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("!", "", 10, true));
    keys_.emplace_back(new MarkKey("?", "", 16, true));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("0", 19)); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

void RussianKeyboard::setMarkKeys() {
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
    keys_.emplace_back(new NumberKey("7", 16));
    keys_.emplace_back(new NumberKey("8", 17));
    keys_.emplace_back(new NumberKey("9", 18)); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new MarkKey("/"));
    keys_.emplace_back(new MarkKey("\\"));
    keys_.emplace_back(new MarkKey(":"));
    keys_.emplace_back(new MarkKey(";"));
    keys_.emplace_back(new MarkKey("("));
    keys_.emplace_back(new MarkKey(")"));
    keys_.emplace_back(new MarkKey("&"));
    keys_.emplace_back(new MarkKey("@"));
    keys_.emplace_back(new MarkKey("\u20BD")); // rouble sign
    keys_.emplace_back(new EnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("4", 13));
    keys_.emplace_back(new NumberKey("5", 14));
    keys_.emplace_back(new NumberKey("6", 15)); keys_.back()->setCustomLayout(1.0, true);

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
    keys_.emplace_back(new NumberKey("1", 10));
    keys_.emplace_back(new NumberKey("2", 11));
    keys_.emplace_back(new NumberKey("3", 12)); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new RussianModeSwitchKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey(","));
    keys_.emplace_back(new MarkKey("."));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("!"));
    keys_.emplace_back(new MarkKey("?"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    keys_.emplace_back(new NumberKey("0", 19)); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("."));
}

}
