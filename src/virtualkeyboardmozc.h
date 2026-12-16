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

namespace fcitx {
namespace virtualkeyboardui {

/// Japanese keyboard for the Mozc input method.
///
/// The Mozc add-on registers no UserInterfaceManager action and exposes no
/// readable typing-method or composition-mode state, so this keyboard keeps
/// no input-method state of its own and never calls an Anthy action. It
/// only sends ordinary key events and lets Mozc decide what to do with
/// them. The base I18nKeyboard::syncState() keeps the selection on "mozc",
/// which is what the Anthy override exists to avoid for its own
/// zenkaku/hankaku pair.
class MozcKeyboard : public I18nKeyboard {
public:
    KeyboardType type() const override { return KeyboardType::Mozc; };
    const char *label() const override { return "JP"; }
    const std::string languageCode() const override { return "ja"; }
    void updateKeys() override;

private:
    void setTextKeys();
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARDMOZC_H_
