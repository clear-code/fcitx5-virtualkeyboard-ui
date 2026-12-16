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

/// The names the Mozc add-on registers its composition-mode actions under
/// (its kPropCompositionModes). They are only a way to reach the actions:
/// the add-on builds them in the order of its mode enum but registers them
/// against that name array, and the two orders differ for the alpha modes,
/// so a name does not say which mode its action changes. What does is the
/// icon, which each action sets from the mode it sends.
const char *const modeActionNames[] = {
    "mozc-mode-direct", "mozc-mode-hiragana", "mozc-mode-katakana_full",
    "mozc-mode-alpha_half", "mozc-mode-alpha_full", "mozc-mode-katakana_half",
};

struct MozcMode {
    const char *label;
    double width;
    const char *modeIcon;
};

/// The typing modes a touch user can pick. The icon identifies the mode: it
/// is the one the Mozc add-on sets on the action of that mode, whatever name
/// that action happens to be registered under. The two six-character labels
/// get the wider keys so that they fit at the normal font size.
///
/// Direct is left out: Mozc reports Direct for an input context that is not
/// using an input method at all (its GET_STATUS answer says the session is
/// not activated), not for a Japanese typing mode a user switches to.
/// Showing it would offer a state this keyboard cannot leave again by
/// typing, and the Mozc tool menu already carries it.
const MozcMode modeKeys[] = {
    {"ひらがな", 2.0, "fcitx_mozc_hiragana"},
    {"全角カタカナ", 2.5, "fcitx_mozc_katakana_full"},
    {"半角カタカナ", 2.5, "fcitx_mozc_katakana_half"},
    {"半角英数", 2.0, "fcitx_mozc_alpha_half"},
    {"全角英数", 2.0, "fcitx_mozc_alpha_full"},
};

/// The registered action that changes this mode, or null. Only a checkable
/// action can be a mode action, and its icon names the mode it sends. The
/// input context is only passed through to the action; Mozc's mode actions
/// answer the same without one.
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

/// The action and the input context to read or change a Mozc mode with, or a
/// null pair when that state does not apply: this is not the keyboard being
/// shown, there is no context, the context is served by another input method,
/// or Mozc registered no action for that mode. Reading the state of another
/// input method would show a mode that is not in use, and calling its action
/// would change a state this keyboard does not display.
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
    // Mozc reports the new mode to the status area, which the Wayland UI
    // ignores, and a mode change leaves the preedit alone, so the input panel
    // is asked to repaint here. Same as the Anthy mode keys.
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
    // The observed actions outlive this keyboard whenever the Mozc add-on
    // stays loaded, so the connections have to go with it.
    detachModeActions();
}

void MozcKeyboard::updateKeys() {
    setTextKeys();
}

void MozcKeyboard::syncState(VirtualKeyboard *keyboard,
                             const std::string &currentInputMethodName) {
    I18nKeyboard::syncState(keyboard, currentInputMethodName);
    attachModeActions(keyboard);
    // The keys are first built without a keyboard to ask, and the Mozc add-on
    // may be loaded or unloaded later. Rebuild only when that changes whether
    // the row exists at all; the state of each key is read while drawing.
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
    // The objects to observe changed: this keyboard is a new one, or the Mozc
    // add-on was unloaded and loaded again and registered new actions. Old
    // connections would report state that this keyboard does not show.
    detachModeActions();
    keyboard_ = keyboard;
    connectedActions_ = actions;
    for (auto *action : actions) {
        // A default connection keeps this vector in step with the actions, so
        // that an index means the same mode in both.
        modeActionConnections_.emplace_back();
        if (!action) {
            continue;
        }
        // Mozc emits Action::Update for its mode actions whenever the
        // composition mode changes, including a change made by a physical key
        // or by another input context.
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
    // Only the context whose keyboard is being drawn can be repainted.
    if (!inputContext || inputContext != keyboard->currentInputContext()) {
        return;
    }
    keyboard->updateInputPanel();
}

bool MozcKeyboard::modeRowAvailable() const {
    // The actions are looked up by attachModeActions(), which runs here first.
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

/*
 * The key array is the same in both ENABLE_CUSTOM_LAYOUT builds. The standard
 * ja.json describes the Anthy keyboard's own state (numpad mode,
 * zenkaku/hankaku, typing method and input mode) and wires the Anthy* key
 * classes, which read AnthyKeyboard state that Mozc does not have. Its layers
 * are therefore not reused here, and no Mozc layout file is installed: a
 * Mozc-specific layout data file would need its own state model first.
 *
 * The mark keys send their ordinary key name and let Mozc translate them
 * (Mozc's Japanese keymaps map "," to "、", "." to "。" and so on in the
 * default Hiragana mode). A mark key whose key event Mozc does not handle
 * commits its label instead, which is the existing MarkKey behaviour.
 *
 * The mode row comes first on purpose. The input panel surface keeps the
 * position it had when it was first mapped and grows downwards as candidates
 * appear, so the bottom rows are the ones that can leave the screen; a mode
 * the user has to reach stays at the top.
 */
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
    // The last key of the last row gets no line break: VirtualKeyboard::size()
    // counts one more row than the array has whenever a trailing break is set,
    // and the extra empty row makes the window 50px taller.
    keys_.emplace_back(new DummyKey()); keys_.back()->setCustomLayout(2.0);
}

}
