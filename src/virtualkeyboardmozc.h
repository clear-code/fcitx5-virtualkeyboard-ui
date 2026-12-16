/*
 * SPDX-FileCopyrightText: 2026 Clear-code Inc.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARDMOZC_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARDMOZC_H_

#include "virtualkeyboard.h"
#include "virtualkeyboardi18n.h"
#include "virtualkeygeneral.h"
#include <fcitx-utils/signals.h>
#include <vector>

namespace fcitx {
namespace virtualkeyboardui {

/// One composition mode of the Mozc input method.
///
/// The Mozc add-on registers a checkable UserInterfaceManager action per mode
/// ("mozc-mode-hiragana" and the others in its kPropCompositionModes), but a
/// registration name does not say which mode its action changes: the add-on
/// builds the actions in the order of its mode enum and registers them
/// against its name array, and the two orders differ for the alpha modes.
/// The action's icon is set from the mode it sends, so the mode is named by
/// that icon and the action is looked up by it. isChecked() reports whether
/// the engine uses that mode and activate() asks it to change, so the state
/// is read from the engine whenever the key is drawn and is never kept here:
/// the engine changes the mode by itself for a physical key, another input
/// context or a new one.
class MozcModeKey : public ToggleKey {
public:
    MozcModeKey(const char *modeIcon, const char *label);
    const char *label(VirtualKeyboard *) const override { return label_; }

protected:
    void toggle(VirtualKeyboard *keyboard, InputContext *inputContext) override;
    bool isOn(VirtualKeyboard *keyboard) override;

private:
    const char *modeIcon_;
    const char *label_;
};

/// Japanese keyboard for the Mozc input method.
///
/// The Mozc add-on publishes its composition modes as UserInterfaceManager
/// actions, so the top row of this keyboard shows and selects them. The
/// actions are read through the input context that is currently shown, and a
/// row is only built when Mozc has registered the actions: without them there
/// is no state to show, and an inert row would claim modes that cannot be
/// used. Everything else is an ordinary key event, which Mozc interprets by
/// itself. The base I18nKeyboard::syncState() keeps the selection on "mozc",
/// which is what the Anthy override exists to avoid for its own
/// zenkaku/hankaku pair.
class MozcKeyboard : public I18nKeyboard {
public:
    KeyboardType type() const override { return KeyboardType::Mozc; };
    const char *label() const override { return "JP"; }
    const std::string languageCode() const override { return "ja"; }
    ~MozcKeyboard() override;
    void updateKeys() override;
    void syncState(
        VirtualKeyboard *keyboard,
        const std::string &currentInputMethodName
    ) override;

private:
    /// Observes the mode actions of the keyboard this object is attached to.
    /// A mode change on the engine side is reported to the status area only,
    /// which the Wayland UI ignores, so the input panel has to be asked to
    /// repaint here.
    void attachModeActions(VirtualKeyboard *keyboard);
    void detachModeActions();
    void modeActionUpdated(VirtualKeyboard *keyboard, InputContext *inputContext);
    /// Whether the actions the mode row needs are the ones being observed.
    /// attachModeActions() has looked them up most recently, so this does not
    /// ask the input method again.
    bool modeRowAvailable() const;
    void setTextKeys();

    VirtualKeyboard *keyboard_ = nullptr;
    /// The mode actions as looked up on the last attach, in the order of
    /// modeKeys, and the connections to them at the same indices. Comparing
    /// the actions is what tells an add-on that was reloaded, and so
    /// registered new objects, from one that is still the same.
    std::vector<Action *> connectedActions_;
    std::vector<Connection> modeActionConnections_;
    bool modeRowBuilt_ = false;
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARDMOZC_H_
