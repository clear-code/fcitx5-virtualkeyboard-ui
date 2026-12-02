/*
 * SPDX-FileCopyrightText: 2024 Kentaro Hayashi <hayashi@clear-code.com>
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "virtualkeyboardcustom.h"
#include "virtualkeyboardlayout.h"

namespace fcitx::virtualkeyboardui {

CustomKeyboard::CustomKeyboard(std::unique_ptr<KeyboardLayout> loader)
    : loader_(std::move(loader)) {}

CustomKeyboard::~CustomKeyboard() {
    // I18nKeyboard::keys_ would otherwise outlive all derived members, including
    // the loader and its JSON tree. Destroy borrowed-label keys first.
    keys_.clear();
}

bool CustomKeyboard::bindInputMethod(const std::string &name) {
    if (name.empty() || name.find('\0') != std::string::npos) return false;
    if (!selectedInputMethod_.empty()) return selectedInputMethod_ == name;
    selectedInputMethod_ = name;
    return true;
}

void CustomKeyboard::syncState(VirtualKeyboard *keyboard, const std::string &current) {
    if (!selectedInputMethod_.empty() && selectedInputMethod_ != current) {
        keyboard->setCurrentInputMethod(selectedInputMethod_);
    }
}

std::unique_ptr<CustomKeyboard> CustomKeyboard::create(const std::string &path) {
    if (path.empty() || path.front() != '/' || path.find('\0') != std::string::npos) {
        return nullptr;
    }
    try {
        auto keyboard = std::unique_ptr<CustomKeyboard>(new CustomKeyboard(
            std::make_unique<KeyboardLayout>(path.c_str())));
        if (!keyboard->loadMode(0)) {
            return nullptr;
        }
        keyboard->label_ = keyboard->loader_->label();
        keyboard->languageCode_ = keyboard->loader_->languageCode();
        return keyboard;
    } catch (const std::exception &error) {
        FCITX_ERROR() << "Failed to create Custom keyboard: " << error.what();
        return nullptr;
    }
}

bool CustomKeyboard::loadMode(int mode) {
    try {
        // Parse a candidate over the original JSON snapshot, not the filesystem.
        // A failed switch does not discard the current keys or mode.
        auto candidate = std::unique_ptr<KeyboardLayout>(new KeyboardLayout(*loader_));
        if (!candidate->loadCustomMode(mode)) {
            return false;
        }
        auto nextKeys = std::move(candidate->keys());
        candidate->keys().clear();
        for (auto &key : nextKeys) {
            if (auto *modeKey = dynamic_cast<CustomModeSwitchKey *>(key.get())) {
                modeKey->owner_ = watch();
            }
        }
        // All potentially failing work is done. Destroy old keys before their
        // JSON reference, then transfer the entire vector (no null remnants).
        keys_.clear();
        loader_ = std::move(candidate);
        keys_ = std::move(nextKeys);
        mode_ = mode;
        return true;
    } catch (const std::exception &error) {
        FCITX_ERROR() << "Failed to load Custom keyboard mode: " << error.what();
        return false;
    }
}

bool CustomKeyboard::reloadKeys() { return loadMode(mode_); }

void CustomKeyboard::updateKeys() {
    // The base interface cannot report failure. Explicit callers use reloadKeys;
    // either way loadMode preserves the previous state on failure.
    reloadKeys();
}

bool CustomKeyboard::switchMode() {
    const auto next = loader_->modeActions().find(loader_->modeLabel(mode_));
    return next != loader_->modeActions().end() && loadMode(next->second);
}

CustomModeSwitchKey::CustomModeSwitchKey(
    const char *label, int numberOfStates, std::vector<std::string> stateLabels,
    bool updateInputPanel)
    : label_(label ? label : ""), numberOfStates_(numberOfStates),
      stateLabels_(std::move(stateLabels)), updateInputPanel_(updateInputPanel) {}

const char *CustomModeSwitchKey::stateLabel(int index) const {
    return index >= 0 && static_cast<size_t>(index) < stateLabels_.size()
        ? stateLabels_[index].c_str() : "";
}

int CustomModeSwitchKey::currentIndex(VirtualKeyboard *) {
    auto *owner = owner_.get();
    return owner ? owner->mode() : 0;
}

void CustomModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    // switchMode may delete this key. Copy every value used after it first.
    auto *owner = owner_.get();
    const bool update = updateInputPanel_;
    if (owner && owner->switchMode() && update && keyboard) {
        keyboard->updateInputPanel();
    }
}

} // namespace fcitx::virtualkeyboardui
