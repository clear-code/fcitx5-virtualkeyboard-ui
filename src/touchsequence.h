/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The input-state part of one Wayland touch sequence: which contacts are down,
 * which of them currently holds the press and at which position, and what the
 * window side should do for the next event. Nothing here refers to Wayland or
 * to a window, so every ordering of a sequence can be exercised without a
 * compositor. The window side only turns these decisions into notifications.
 */
#ifndef _FCITX_UI_CLASSIC_TOUCHSEQUENCE_H_
#define _FCITX_UI_CLASSIC_TOUCHSEQUENCE_H_

#include <cstdint>
#include <map>
#include <optional>
#include <utility>

namespace fcitx {
namespace virtualkeyboardui {

/// One contact of one sequence, as the window side may hold on to it.
///
/// A wl_touch id alone does not identify a contact: the protocol releases an id
/// at its up and lets a later down reuse it, and a whole sequence can be
/// replaced while a notification is running. So "an entry with this id exists"
/// never means "the same contact". The registration number says that: it is
/// raised for every down of every sequence, so it identifies one contact of one
/// sequence and cannot be carried across a reset or an id reuse.
struct ContactRef {
    int id = 0;
    std::uint64_t registration = 0;

    /// A ref of a contact that was never down.
    bool isValid() const { return registration != 0; }
    bool sameAs(const ContactRef &other) const {
        return id == other.id && registration == other.registration;
    }
};

/// What the window side does for one touch event. The operation is the ordinary
/// touch operation of the window; the two flags say only whether a key repeat
/// may start and whether a running one must stop. Keeping them apart is what
/// lets a second finger stop a repeat without hiding the press it still
/// performs.
struct TouchDecision {
    enum class Operation {
        None,      ///< not part of the tracked press: nothing to forward
        Down,      ///< a key is pressed, and this contact may repeat it
        ExtraDown, ///< a key is pressed, and this contact may never repeat it
        Motion,    ///< the pressed key is still being dragged
        Up,        ///< the press this contact started is released
    };
    Operation operation = Operation::None;
    /// The operation may start a key repeat.
    bool allowRepeat = false;
    /// A running key repeat must stop before the operation.
    bool stopRepeat = false;
    /// The position the operation belongs to: where this contact pressed. The
    /// window side must use this and not a position of its own, because the
    /// contact being released is not necessarily the first one of the sequence.
    std::pair<int, int> position{};
    /// The contact this decision was taken for, so that the window side can
    /// tell after a notification whether the decision still describes what is
    /// happening. It is invalid for a decision about nothing.
    ContactRef contact;
};

/// One touch sequence of one seat.
///
/// The first contact of a sequence is the only contact a repeat may start for,
/// and every later contact of it never repeats: a repeat becomes possible again
/// only once every contact of the sequence has ended. That is decided here by
/// one rule, whether a contact ended normally, was dropped because its window
/// was gone, or is still down, so the window side never has to remember the
/// same rule of its own.
///
/// The keyboard has one pressed key, so the contact that holds the press is the
/// one whose press it currently is. A later contact that presses takes that over
/// - the keyboard ended the previous press when it took the new one - and its
/// own up is what ends it. A press is therefore never released by another
/// contact's up.
///
/// Events of an id that never came down are ignored, so an id the compositor
/// already dropped cannot change the state. A contact that never comes up keeps
/// the sequence suppressed, which is the safe direction: it costs a repeat, it
/// does not start one that belongs to a finished gesture.
class TouchSequence {
public:
    TouchDecision down(int id, int x, int y) {
        if (contacts_.count(id)) {
            // A down for a live id is not a second press: ignore it rather
            // than end and restart the press.
            return {};
        }
        const bool startsSequence = contacts_.empty();
        ContactRef ref;
        ref.id = id;
        ref.registration = ++registrations_;
        contacts_.emplace(id, Contact{ref, {x, y}});
        press_ = ref;
        if (startsSequence) {
            return {TouchDecision::Operation::Down, true, false, {x, y}, ref};
        }
        // A later contact of a live sequence presses as usual. It stops a
        // running repeat, it never starts one, and it takes the press over.
        return {
            TouchDecision::Operation::ExtraDown, false, true, {x, y}, ref};
    }

    TouchDecision motion(int id, int x, int y) {
        if (!press_ || press_->id != id) {
            // A motion of another contact moves over its own key, not over the
            // pressed one. It changes neither the repeat nor the sequence.
            return {};
        }
        contacts_.find(id)->second.position = {x, y};
        return {TouchDecision::Operation::Motion, false, false, {x, y}, *press_};
    }

    TouchDecision up(int id) {
        const auto it = contacts_.find(id);
        if (it == contacts_.end()) {
            // An id that is not down cannot end anything.
            return {};
        }
        const Contact contact = it->second;
        contacts_.erase(it);
        if (press_ && press_->sameAs(contact.ref)) {
            press_.reset();
            return {TouchDecision::Operation::Up, false, false,
                    contact.position, contact.ref};
        }
        // Only this contact ends. The press belongs to another one, and that
        // press must not be ended here. The ref is still reported: the contact
        // has ended, and whatever the window side kept for it is gone with it.
        return {{}, false, false, contact.position, contact.ref};
    }

    /// The window a contact would be delivered to is gone, so its press can be
    /// neither delivered nor ended. The contact stays tracked: forgetting it
    /// would make a later contact of the same gesture look like a new sequence
    /// that may repeat again. Only the end of every contact clears that.
    ///
    /// A ref that is not the current press does nothing, so a request that
    /// arrived late cannot take the press away from a later contact.
    void invalidatePress(const ContactRef &contact) {
        if (press_ && press_->sameAs(contact)) {
            press_.reset();
        }
    }

    /// wl_touch.cancel: the sequence has no ends, so it is forgotten as a whole
    /// and the next contact starts a new one.
    void reset() {
        contacts_.clear();
        press_.reset();
    }

    /// True while no contact of this sequence is down.
    bool idle() const { return contacts_.empty(); }

    /// The contact whose press a motion or an up belongs to, if any.
    std::optional<ContactRef> pressContact() const { return press_; }

    /// Whether this ref is still the contact it was taken for: the same
    /// contact of the same sequence, still down.
    bool holds(const ContactRef &contact) const {
        const auto it = contacts_.find(contact.id);
        return it != contacts_.end() && it->second.ref.sameAs(contact);
    }

    /// Whether this ref is still the contact that holds the press. It implies
    /// holds(): a press only ever refers to a contact that is down.
    bool holdsPress(const ContactRef &contact) const {
        return press_ && press_->sameAs(contact);
    }

    /// Whether a contact of this sequence is tracked.
    bool tracked(int id) const { return contacts_.count(id) != 0u; }

    /// Where the press of a tracked contact is. Untracked ids read (0, 0).
    std::pair<int, int> positionOf(int id) const {
        const auto it = contacts_.find(id);
        return it == contacts_.end() ? std::pair<int, int>{}
                                     : it->second.position;
    }

private:
    struct Contact {
        ContactRef ref;
        std::pair<int, int> position;
    };

    std::map<int, Contact> contacts_;
    std::optional<ContactRef> press_;
    std::uint64_t registrations_ = 0;
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_TOUCHSEQUENCE_H_
