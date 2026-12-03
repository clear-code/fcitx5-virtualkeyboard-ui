/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "keyrepeat.h"
#include <fcitx-utils/keysym.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/stringutils.h>
#include <fcitx-utils/utf8.h>

namespace fcitx::virtualkeyboardui {

namespace {

constexpr uint32_t validGroupBits() {
    uint32_t bits = 0;
    for (uint32_t value = static_cast<uint32_t>(RepeatGroup::Delete);
         value <= static_cast<uint32_t>(RepeatGroup::Composition); ++value) {
        bits |= (1U << value);
    }
    return bits;
}

} // namespace

RepeatSettings sanitizeRepeatSettings(int rawRate, int rawGroups) {
    RepeatSettings settings;
    if (rawRate < 0) {
        rawRate = 0;
    } else if (rawRate > RepeatRateMax) {
        rawRate = RepeatRateMax;
    }
    settings.rate = rawRate;
    settings.groups = static_cast<uint32_t>(rawGroups) & validGroupBits();
    return settings;
}

uint32_t repeatGroupsFromNames(const std::vector<std::string> &names) {
    uint32_t groups = 0;
    for (const auto &entry : names) {
        const auto name = stringutils::trim(entry);
        if (name.empty()) {
            continue;
        }
        if (name == "Delete") {
            groups |= repeatGroupBit(RepeatGroup::Delete);
        } else if (name == "Cursor") {
            groups |= repeatGroupBit(RepeatGroup::Cursor);
        } else if (name == "Text") {
            groups |= repeatGroupBit(RepeatGroup::Text);
        } else if (name == "Composition") {
            groups |= repeatGroupBit(RepeatGroup::Composition);
        } else {
            FCITX_WARN() << "Unknown key repeat group: " << name;
        }
    }
    return groups;
}

uint64_t repeatPeriodUs(int rate) {
    if (rate <= 0) {
        return 0;
    }
    const uint64_t period = 1000000ULL / static_cast<uint64_t>(rate);
    return period < RepeatPeriodUsMin ? RepeatPeriodUsMin : period;
}

RepeatGroup repeatGroupOfKey(const Key &key) {
    switch (key.sym()) {
    case FcitxKey_BackSpace:
    case FcitxKey_Delete:
        return RepeatGroup::Delete;
    case FcitxKey_Up:
    case FcitxKey_Down:
    case FcitxKey_Left:
    case FcitxKey_Right:
    case FcitxKey_Home:
    case FcitxKey_End:
    case FcitxKey_Page_Up:
    case FcitxKey_Page_Down:
        return RepeatGroup::Cursor;
    case FcitxKey_Return:
    case FcitxKey_KP_Enter:
    case FcitxKey_space:
        return RepeatGroup::Composition;
    default:
        break;
    }
    // Printable keysyms are text. keySymToUnicode() also maps some named
    // keysyms to control characters, so reject control characters by code
    // point instead of trusting the keysym name.
    const uint32_t utf32 = Key::keySymToUnicode(key.sym());
    if (utf32 && utf8::UCS4IsValid(utf32) && utf32 >= 0x20 &&
        utf32 != 0x7f && !(utf32 >= 0x80 && utf32 <= 0x9f)) {
        return RepeatGroup::Text;
    }
    return RepeatGroup::None;
}

uint32_t repeatGroupBit(RepeatGroup group) {
    const uint32_t value = static_cast<uint32_t>(group);
    if (value < static_cast<uint32_t>(RepeatGroup::Delete) ||
        value > static_cast<uint32_t>(RepeatGroup::Composition)) {
        return 0;
    }
    return 1U << value;
}

bool mayStartRepeat(RepeatCapability capability, RepeatGroup group,
                    const RepeatSettings &settings,
                    const RepeatContext &context) {
    if (capability != RepeatCapability::Repeatable) {
        return false;
    }
    if (settings.rate <= 0 || group == RepeatGroup::None) {
        return false;
    }
    if ((settings.groups & repeatGroupBit(group)) == 0) {
        return false;
    }
    if (context.shiftLatchOn) {
        return false;
    }
    return true;
}

} // namespace fcitx::virtualkeyboardui
