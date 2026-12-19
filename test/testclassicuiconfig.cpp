/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include <fcitx-utils/log.h>
#include "../src/classicui.h"

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;

int main() {
    ClassicUIConfig config;
    FCITX_ASSERT(!*config.showPhysicalKeyHints);

    config.showPhysicalKeyHints.setValue(true);
    RawConfig raw;
    config.save(raw);
    const auto *value = raw.valueByPath("ShowPhysicalKeyHints");
    FCITX_ASSERT(value && *value == "True");

    ClassicUIConfig reloaded;
    reloaded.load(raw);
    FCITX_ASSERT(*reloaded.showPhysicalKeyHints);

    ClassicUIConfig untouched;
    RawConfig empty;
    untouched.load(empty, true);
    FCITX_ASSERT(!*untouched.showPhysicalKeyHints);

    RawConfig description;
    config.dumpDescription(description);
    const auto *type = description.valueByPath("ClassicUIConfig/ShowPhysicalKeyHints/Type");
    FCITX_ASSERT(type && *type == "Boolean");
    const auto *label =
        description.valueByPath("ClassicUIConfig/ShowPhysicalKeyHints/Description");
    FCITX_ASSERT(label && *label == "Show physical key hints");
    const auto *fallback =
        description.valueByPath("ClassicUIConfig/ShowPhysicalKeyHints/DefaultValue");
    FCITX_ASSERT(fallback && *fallback == "False");
}
