/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include <fcitx-utils/log.h>
#include "../src/preedittext.h"

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;

int main() {
    InputPanel panel(nullptr);
    FCITX_ASSERT(keyboardPreedit(panel, true).empty());

    Text client;
    client.append("にほんご", TextFormatFlag::Underline);
    client.setCursor(3);
    panel.setClientPreedit(client);
    auto text = keyboardPreedit(panel, true);
    FCITX_ASSERT(text.toString() == client.toString());
    FCITX_ASSERT(text.cursor() == client.cursor());
    FCITX_ASSERT(text.formatAt(0) == client.formatAt(0));
    FCITX_ASSERT(keyboardPreedit(panel, false).empty());
    FCITX_ASSERT(panel.clientPreedit().toString() == client.toString());

    panel.setPreedit(Text("UI preedit"));
    FCITX_ASSERT(keyboardPreedit(panel, true).toString() == "UI preedit");
    FCITX_ASSERT(keyboardPreedit(panel, false).empty());
    panel.reset();
    FCITX_ASSERT(keyboardPreedit(panel, true).empty());
}
