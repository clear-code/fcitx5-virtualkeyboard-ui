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
    {"あ", 1.0, "fcitx_mozc_hiragana"},
    {"ア", 1.0, "fcitx_mozc_katakana_full"},
    {"ｱ", 1.0, "fcitx_mozc_katakana_half"},
    {"半角英数", 1.5, "fcitx_mozc_alpha_half"},
    {"全角英数", 1.5, "fcitx_mozc_alpha_full"},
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

const char *currentMode(VirtualKeyboard *keyboard) {
    for (const auto &mode : modeKeys) {
        auto [action, context] = modeTarget(keyboard, mode.modeIcon);
        if (action && action->isChecked(context)) {
            return mode.modeIcon;
        }
    }
    return nullptr;
}

} // namespace

MozcModeKey::MozcModeKey(const char *modeIcon, const char *label)
    : modeIcon_(modeIcon), label_(label) {
    setFontSize(18);
}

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

void MozcModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<MozcKeyboard>()->switchMode();
    keyboard->updateInputPanel();
}

int MozcModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    return keyboard->i18nKeyboard<MozcKeyboard>()->mode() == MozcKeyboardMode::Mark;
}

void MozcNumpadModeSwitchKey::switchState(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<MozcKeyboard>()->switchNumpadMode();
    keyboard->updateInputPanel();
}

int MozcNumpadModeSwitchKey::currentIndex(VirtualKeyboard *keyboard) {
    return keyboard->i18nKeyboard<MozcKeyboard>()->numpadMode() == MozcNumpadMode::Setting;
}

void MozcZenkakuHankakuKey::toggle(VirtualKeyboard *keyboard, InputContext *) {
    keyboard->i18nKeyboard<MozcKeyboard>()->toggleZenkakuHankaku(keyboard);
}

void MozcKeyboard::toggleZenkakuHankaku(VirtualKeyboard *keyboard) {
    const auto *mode = currentMode(keyboard);
    if (!mode) {
        return;
    }
    // Like Anthy's key, switch between Japanese input and half-width ASCII.
    const bool halfAscii = std::string(mode) == "fcitx_mozc_alpha_half";
    if (!halfAscii) {
        japaneseMode_ = mode;
    }
    const auto *target = halfAscii ? japaneseMode_ : "fcitx_mozc_alpha_half";
    auto [action, context] = modeTarget(keyboard, target);
    if (action) {
        action->activate(context);
        keyboard->updateInputPanel();
    }
}

bool MozcZenkakuHankakuKey::isOn(VirtualKeyboard *keyboard) {
    const auto *mode = currentMode(keyboard);
    return mode && std::string(mode) != "fcitx_mozc_alpha_half";
}

MozcKeyboard::~MozcKeyboard() {
    detachModeActions();
}

void MozcKeyboard::updateKeys() {
    setTextKeys();
}

void MozcKeyboard::switchMode() {
    mode_ = mode_ == MozcKeyboardMode::Text ? MozcKeyboardMode::Mark : MozcKeyboardMode::Text;
    updateKeys();
}

void MozcKeyboard::switchNumpadMode() {
    numpadMode_ = numpadMode_ == MozcNumpadMode::Number
        ? MozcNumpadMode::Setting : MozcNumpadMode::Number;
    updateKeys();
}

void MozcKeyboard::syncState(VirtualKeyboard *keyboard,
                             const std::string &currentInputMethodName) {
    I18nKeyboard::syncState(keyboard, currentInputMethodName);
    attachModeActions(keyboard);
    // Rebuild only when controls become available; draw reads the current mode.
    if (modeActionsAvailable() != modeControlsBuilt_) {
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

bool MozcKeyboard::modeActionsAvailable() const {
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

void MozcKeyboard::appendSideKeys(unsigned int row) {
    if (numpadMode_ == MozcNumpadMode::Number) {
        if (row < 3) {
            const unsigned int first = 7 - row * 3;
            for (unsigned int i = 0; i < 3; i++) {
                keys_.emplace_back(new NumberKey(std::to_string(first + i)));
            }
        } else {
            keys_.emplace_back(new NumberKey("0"));
            keys_.emplace_back(new MarkKey("。", "period"));
        }
    } else if (modeControlsBuilt_ && row < 2) {
        const unsigned int first = row == 0 ? 0 : 3;
        const unsigned int last = row == 0 ? 3 : 5;
        for (unsigned int i = first; i < last; i++) {
            keys_.emplace_back(new MozcModeKey(modeKeys[i].modeIcon, modeKeys[i].label));
            keys_.back()->setCustomLayout(modeKeys[i].width);
        }
    } else {
        keys_.emplace_back(new EmptyKey());
        keys_.back()->setCustomLayout(row == 3 ? 2.0 : 3.0);
    }
    if (row < 3) {
        keys_.back()->setCustomLayout(1.0, true);
    } else {
        keys_.emplace_back(new MozcNumpadModeSwitchKey());
    }
}

// Use built-in keys: ja.json requires Anthy-specific state and key classes.
void MozcKeyboard::setTextKeys() {
    keys_.clear();
    modeControlsBuilt_ = modeActionsAvailable();
    struct Symbol { const char *label; const char *name; };
    const Symbol symbols[] = {
        {"「", "bracketleft"}, {"」", "bracketright"}, {"｛", "braceleft"},
        {"｝", "braceright"}, {"＃", "numbersign"}, {"％", "percent"},
        {"＾", "asciicircum"}, {"＊", "asterisk"}, {"＋", "plus"}, {"＝", "equal"},
        {"・", "slash"}, {"＼", "backslash"}, {"：", "colon"}, {"；", "semicolon"},
        {"（", "parenleft"}, {"）", "parenright"}, {"＆", "ampersand"},
        {"＠", "at"}, {"¥", "backslash"},
        {"”", "quotedbl"}, {"’", "apostrophe"}, {"＿", "underscore"},
        {"｜", "bar"}, {"〜", "asciitilde"}, {"＜", "less"}, {"＞", "greater"},
    };
    const auto appendLetters = [this, &symbols](const char *letters, uint32_t code,
                                                unsigned int offset) {
        for (unsigned int i = 0; letters[i]; i++) {
            if (mode_ == MozcKeyboardMode::Mark) {
                keys_.emplace_back(new MarkKey(symbols[offset + i].label, symbols[offset + i].name));
            } else {
                const char lower = letters[i];
                keys_.emplace_back(new NormalKey(std::string(1, lower), code + i,
                                                 std::string(1, lower - 'a' + 'A'), true));
            }
        }
    };

    appendLetters("qwertyuiop", 24, 0);
    keys_.emplace_back(new BackSpaceKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    appendSideKeys(0);

    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    appendLetters("asdfghjkl", 38, 10);
    keys_.emplace_back(new EnterKey()); keys_.back()->setCustomLayout(1.5);
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    appendSideKeys(1);

    keys_.emplace_back(new ShiftToggleKey());
    appendLetters("zxcvbnm", 52, 19);
    keys_.emplace_back(new MarkKey("\u30FC", "minus"));
    keys_.emplace_back(new UpKey());
    keys_.emplace_back(new LanguageSwitchKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    appendSideKeys(2);

    keys_.emplace_back(new MozcModeSwitchKey());
    if (modeControlsBuilt_) {
        keys_.emplace_back(new MozcZenkakuHankakuKey());
    } else {
        keys_.emplace_back(new EmptyKey());
    }
    keys_.emplace_back(new MarkKey("\u3001", "comma"));
    keys_.emplace_back(new MarkKey("\u3002", "period"));
    keys_.emplace_back(new SpaceKey()); keys_.back()->setCustomLayout(2.0);
    keys_.emplace_back(new MarkKey("\uFF01", "exclam"));
    keys_.emplace_back(new MarkKey("\uFF1F", "question"));
    keys_.emplace_back(new LeftKey());
    keys_.emplace_back(new DownKey());
    keys_.emplace_back(new RightKey());
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(0.5);
    // No trailing break: VirtualKeyboard::size() would add an empty row.
    appendSideKeys(3);
}

}
