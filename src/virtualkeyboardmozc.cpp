/*
 * SPDX-FileCopyrightText: 2026 Clear-code Inc.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeyboardmozc.h"
#include <utility>

namespace fcitx::virtualkeyboardui {

namespace {

// Match by icon: some Mozc versions swap the alpha-mode registration names.
const char *const modeActionNames[] = {
    "mozc-mode-direct", "mozc-mode-hiragana", "mozc-mode-katakana_full",
    "mozc-mode-alpha_half", "mozc-mode-alpha_full", "mozc-mode-katakana_half",
};

struct MozcMode {
    const char *label;
    double width;
    const char *modeIcon;
};

// Omit Direct: it can represent an inactive input-method session.
const MozcMode modeKeys[] = {
    {"ひらがな", 2.0, "fcitx_mozc_hiragana"},
    {"全角カタカナ", 2.5, "fcitx_mozc_katakana_full"},
    {"半角カタカナ", 2.5, "fcitx_mozc_katakana_half"},
    {"半角英数", 2.0, "fcitx_mozc_alpha_half"},
    {"全角英数", 2.0, "fcitx_mozc_alpha_full"},
};

Action *findModeAction(VirtualKeyboard *keyboard, InputContext *inputContext,
                       const char *modeIcon) {
    for (const auto *name : modeActionNames) {
        auto *action = keyboard->imAction(name);
        if (action && action->isCheckable() &&
            action->icon(inputContext) == modeIcon) {
            return action;
        }
    }
    return nullptr;
}

// Registered actions are global; only use them for the displayed Mozc context.
std::pair<Action *, InputContext *> modeTarget(VirtualKeyboard *keyboard,
                                               const char *modeIcon) {
    if (keyboard->i18nKeyboard()->type() != KeyboardType::Mozc) {
        return {nullptr, nullptr};
    }
    auto *inputContext = keyboard->currentInputContext();
    if (!inputContext ||
        keyboard->inputMethodOf(inputContext) != imeNames[KeyboardType::Mozc]) {
        return {nullptr, nullptr};
    }
    auto *action = findModeAction(keyboard, inputContext, modeIcon);
    return {action, action ? inputContext : nullptr};
}

} // namespace

MozcModeKey::MozcModeKey(const char *modeIcon, const char *label)
    : modeIcon_(modeIcon), label_(label) {}

void MozcModeKey::toggle(VirtualKeyboard *keyboard, InputContext *) {
    auto [action, inputContext] = modeTarget(keyboard, modeIcon_);
    if (!action) {
        return;
    }
    action->activate(inputContext);
    // Mode changes need not update preedit; request an input-panel repaint.
    keyboard->updateInputPanel();
}

bool MozcModeKey::isOn(VirtualKeyboard *keyboard) {
    auto [action, inputContext] = modeTarget(keyboard, modeIcon_);
    if (!action) {
        return false;
    }
    return action->isChecked(inputContext);
}

MozcKeyboard::~MozcKeyboard() {
    detachModeActions();
}

void MozcKeyboard::updateKeys() {
    setTextKeys();
}

void MozcKeyboard::syncState(VirtualKeyboard *keyboard,
                             const std::string &currentInputMethodName) {
    I18nKeyboard::syncState(keyboard, currentInputMethodName);
    attachModeActions(keyboard);
    // Rebuild only when row availability changes; draw reads the current mode.
    if (modeRowAvailable() != modeRowBuilt_) {
        updateKeys();
    }
}

void MozcKeyboard::attachModeActions(VirtualKeyboard *keyboard) {
    std::vector<Action *> actions;
    for (const auto &mode : modeKeys) {
        actions.push_back(findModeAction(keyboard, nullptr, mode.modeIcon));
    }
    if (keyboard_ == keyboard && actions == connectedActions_) {
        return;
    }
    detachModeActions();
    keyboard_ = keyboard;
    connectedActions_ = actions;
    for (auto *action : actions) {
        // Keep connection indices aligned with actions, including missing ones.
        modeActionConnections_.emplace_back();
        if (!action) {
            continue;
        }
        // Mozc reports external mode changes through status-area actions.
        modeActionConnections_.back() = action->connect<Action::Update>(
            [this, keyboard](InputContext *inputContext) {
                modeActionUpdated(keyboard, inputContext);
            });
    }
}

void MozcKeyboard::detachModeActions() {
    for (auto &connection : modeActionConnections_) {
        connection.disconnect();
    }
    modeActionConnections_.clear();
    connectedActions_.clear();
    keyboard_ = nullptr;
}

void MozcKeyboard::modeActionUpdated(VirtualKeyboard *keyboard,
                                     InputContext *inputContext) {
    if (!inputContext || inputContext != keyboard->currentInputContext()) {
        return;
    }
    keyboard->updateInputPanel();
}

bool MozcKeyboard::modeRowAvailable() const {
    if (connectedActions_.empty()) {
        return false;
    }
    for (const auto *action : connectedActions_) {
        if (!action) {
            return false;
        }
    }
    return true;
}

// Use built-in keys: ja.json requires Anthy-specific state and key classes.
// Keep mode controls at the top to avoid clipping on fixed-origin panels.
void MozcKeyboard::setTextKeys() {
    keys_.clear();
    modeRowBuilt_ = false;
    if (modeRowAvailable()) {
        const auto count = sizeof(modeKeys) / sizeof(modeKeys[0]);
        for (size_t i = 0; i < count; i++) {
            keys_.emplace_back(new MozcModeKey(modeKeys[i].modeIcon, modeKeys[i].label));
            keys_.back()->setCustomLayout(modeKeys[i].width, i + 1 == count);
        }
        modeRowBuilt_ = true;
    }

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
    keys_.emplace_back(new BackSpaceKey()); keys_.back()->setCustomLayout(1.0, true);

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
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5, true);

    keys_.emplace_back(new ShiftToggleKey());
    keys_.emplace_back(new NormalKey("z", 52, "Z", true));
    keys_.emplace_back(new NormalKey("x", 53, "X", true));
    keys_.emplace_back(new NormalKey("c", 54, "C", true));
    keys_.emplace_back(new NormalKey("v", 55, "V", true));
    keys_.emplace_back(new NormalKey("b", 56, "B", true));
    keys_.emplace_back(new NormalKey("n", 57, "N", true));
    keys_.emplace_back(new NormalKey("m", 58, "M", true));
    keys_.emplace_back(new MarkKey("\u30FC", "minus"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey()); keys_.back()->setCustomLayout(1.0, true);

    keys_.emplace_back(new MarkKey("\u3001", "comma"));
    keys_.emplace_back(new MarkKey("\u3002", "period"));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("\uFF01", "exclam"));
    keys_.emplace_back(new MarkKey("\uFF1F", "question"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    // A trailing line break would add an empty row to VirtualKeyboard::size().
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(2.0);
}

}
