/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Key-repeat policy for on-screen keys. Capability, settings and context are
 * three serial gates; this file holds only the pure decision part. The timer
 * and the delivery live in VirtualKeyboard and in the key classes.
 */
#ifndef _FCITX_UI_CLASSIC_KEYREPEAT_H_
#define _FCITX_UI_CLASSIC_KEYREPEAT_H_

#include <cstdint>
#include <string>
#include <vector>
#include <fcitx-utils/key.h>

namespace fcitx {
namespace virtualkeyboardui {

/// Whether re-running the press half of a key class' click() is a valid
/// repeated delivery. Unknown is the safe default: undecided classes never
/// repeat.
enum class RepeatCapability {
    Unknown,
    Repeatable,
    NotRepeatable,
};

/// What a delivered key means, classified from its keysym only, never from a
/// label string or a class name.
enum class RepeatGroup {
    None = 0,
    Delete = 1,
    Cursor = 2,
    Text = 3,
    Composition = 4,
};

/// The initial delay is fixed; the rate is configurable. All time values are
/// microseconds on a monotonic clock.
constexpr uint64_t RepeatDelayUs = 400000;
constexpr int RepeatRateMax = 100;
constexpr uint64_t RepeatPeriodUsMin = 10000;

/// Request an explicit timer accuracy: zero selects the backend default,
/// which may coalesce events beyond the repeat period.
constexpr uint64_t RepeatTimerAccuracyUs = 1;

/// Validated repeat settings. rate 0 means disabled: no timer is created.
struct RepeatSettings {
    int rate = 0;
    uint32_t groups = 0;

    bool operator==(const RepeatSettings &other) const {
        return rate == other.rate && groups == other.groups;
    }
    bool operator!=(const RepeatSettings &other) const {
        return !(*this == other);
    }
};

/// Validate the rate and internal group flags. Negative rates become 0,
/// rates above RepeatRateMax are clamped, and unknown group bits are dropped.
RepeatSettings sanitizeRepeatSettings(int rawRate, int rawGroups);

/// Convert configured group names to internal flags. Unknown names are ignored.
uint32_t repeatGroupsFromNames(const std::vector<std::string> &names);

/// Repeat period in microseconds; 0 means "no repeat". The rate is already
/// sanitized, so the result is never below RepeatPeriodUsMin.
uint64_t repeatPeriodUs(int rate);

RepeatGroup repeatGroupOfKey(const Key &key);

uint32_t repeatGroupBit(RepeatGroup group);

/// The context gate disallows repeat while Shift is latched.
struct RepeatContext {
    bool shiftLatchOn = false;
};

/// Serial gates: capability, then settings, then context. A later gate can
/// never widen an earlier one. Unknown capability and None group never pass.
bool mayStartRepeat(RepeatCapability capability, RepeatGroup group,
                    const RepeatSettings &settings,
                    const RepeatContext &context);

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_KEYREPEAT_H_
