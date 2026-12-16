/*
 * SPDX-FileCopyrightText: 2026 Clear-code Inc.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeyboardmozc.h"

namespace fcitx::virtualkeyboardui {

/*
 * This single array is used in both ENABLE_CUSTOM_LAYOUT builds. The
 * standard ja.json describes the Anthy keyboard's own state (numpad mode,
 * zenkaku/hankaku, typing method and input mode) and wires the Anthy* key
 * classes, which read AnthyKeyboard state that Mozc does not have. Its
 * layers are therefore not reused here, and no Mozc layout file is
 * installed: a Mozc-specific layout data file would need its own state
 * model first.
 *
 * The mark keys send their ordinary key name and let Mozc translate them
 * (Mozc's Japanese keymaps map "," to "、", "." to "。" and so on in the
 * default Hiragana mode). A mark key whose key event Mozc does not handle
 * commits its label instead, which is the existing MarkKey behaviour.
 */
void MozcKeyboard::updateKeys() {
    setTextKeys();
}

void MozcKeyboard::setTextKeys() {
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
