/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The window side of one Wayland touch sequence: it turns the decisions of
 * TouchSequence into window notifications, and it keeps the window of every
 * live contact as a weak reference so that a notification may destroy a window
 * without any later use of it happening through a raw pointer.
 *
 * The contact state itself lives only in TouchSequence; this class adds the
 * window identity of each contact and nothing else. It is a class template only
 * so that the window type can be the real WaylandWindow in the UI and a plain
 * tracked object in a test; the calls below are the ones the UI runs.
 */
#ifndef _FCITX_UI_CLASSIC_TOUCHDISPATCHER_H_
#define _FCITX_UI_CLASSIC_TOUCHDISPATCHER_H_

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include <fcitx-utils/trackableobject.h>

#include "touchsequence.h"

namespace fcitx {
namespace virtualkeyboardui {

/// What a window is told about one touch sequence. It follows the decisions of
/// TouchSequence closely and adds the two notifications the window side decides
/// for itself: leaving a window whose press was released, and cancelling a
/// sequence that will never get its up events.
enum class TouchNotify {
    Down,      ///< press a key
    ExtraDown, ///< press a key, never with a key repeat of its own
    Motion,    ///< move over the pressed key
    Up,        ///< release the key this contact pressed
    Cancel,    ///< the press ends without a release
    Leave,     ///< the pointer is no longer over the window
};

/// A window the dispatcher can notify. WaylandWindow satisfies this by mapping
/// the notification onto its touch signals; a test window records the calls.
///
///   void notify(TouchNotify notification, int x, int y)
template <typename Window>
class TouchDispatcher {
public:
    /// wl_touch.down. This is the only touch event that names a surface, so it
    /// is where the window of a contact is recorded.
    void down(Window *window, int id, int x, int y) {
        // The contact whose press a later contact ends. The state machine takes
        // the press over in the call below, so the contact to be notified has
        // to be known before it.
        const auto previous = sequence_.pressContact();
        const auto decision = sequence_.down(id, x, y);
        if (decision.operation == TouchDecision::Operation::None) {
            return;
        }
        // The window of this contact is recorded before anything is notified.
        // Two things follow from that: the notification below may destroy this
        // window, and the raw pointer the caller resolved is then never used
        // again; and a notification that starts a new sequence cannot be
        // confused with an entry that was added for it, because entries are
        // keyed by the contact and not by its id - an id that was released and
        // came down again is a different contact and gets its own entry.
        bool registered = false;
        if (window) {
            windows_.emplace(decision.contact.registration, window->watch());
            registered = true;
        }
        if (decision.stopRepeat) {
            // Stopping a running repeat does not depend on this contact having
            // a window to be delivered to: the pressed key of the previous
            // contact must stop repeating even when this press reaches nothing.
            // That stop is a separate notification from the press below, and
            // the pressed key itself stays pressed. A window that is gone is
            // simply not notified.
            notifyContact(previous, TouchNotify::Cancel);
            // The notification ran application code: it may have ended this
            // contact, cancelled the sequence, taken the press over with
            // another down, or started a new sequence. The decision above was
            // taken before it, so it is used only while it still describes the
            // live state, and nothing below may then change that state.
            if (!sequence_.holdsPress(decision.contact)) {
                // Undo what was prepared for a decision that is no longer
                // true. The entry is looked up by its key rather than by an
                // iterator: a reentrant cancel moves the entries out of the
                // map, and an iterator into it does not survive that.
                if (registered) {
                    windows_.erase(decision.contact.registration);
                }
                sequence_.invalidatePress(decision.contact);
                return;
            }
        }
        if (!window) {
            // The contact exists, but nothing can be delivered to it and its
            // end will not be delivered either. It stays tracked so that the
            // rest of this sequence is not mistaken for a new one.
            sequence_.invalidatePress(decision.contact);
            return;
        }
        // The entry is still there: only an up or a cancel of this contact
        // removes it, and both would have left the decision stale above.
        const auto entry = windows_.find(decision.contact.registration);
        if (entry == windows_.end()) {
            // Nothing can be delivered to this contact, so its press is
            // dropped and the sequence stays suppressed.
            sequence_.invalidatePress(decision.contact);
            return;
        }
        if (auto *target = entry->second.get()) {
            notify(target, notificationOf(decision.operation),
                   decision.position.first, decision.position.second);
        } else {
            // The window this contact would press is gone: its press neither
            // happened nor can be ended, and the sequence stays suppressed.
            windows_.erase(entry);
            sequence_.invalidatePress(decision.contact);
        }
    }

    /// wl_touch.motion. The window of the press is the one recorded for this
    /// contact: a contact that never got a window never became the press
    /// contact, so an untracked id is one the state machine ignores anyway.
    void motion(int id, int x, int y) {
        const auto decision = sequence_.motion(id, x, y);
        if (decision.operation != TouchDecision::Operation::Motion) {
            // A motion of another contact moves over its own key, not over the
            // pressed one. It changes neither the repeat nor the sequence.
            return;
        }
        const auto it = windows_.find(decision.contact.registration);
        if (it == windows_.end()) {
            return;
        }
        const auto ref = it->second;
        if (auto *target = ref.get()) {
            notify(target, TouchNotify::Motion, decision.position.first,
                   decision.position.second);
        } else {
            // The window of the press is gone. The contact stays tracked so
            // that the rest of this sequence is not treated as a new one.
            sequence_.invalidatePress(decision.contact);
        }
    }

    /// wl_touch.up.
    void up(int id) {
        const auto decision = sequence_.up(id);
        // The entry belongs to the contact that ended, whether or not its press
        // is being released here. An unknown id, an up of a contact whose press
        // was invalidated, and a repeated up all have no entry of their own,
        // and only an existing entry is erased.
        const auto it = windows_.find(decision.contact.registration);
        if (it == windows_.end()) {
            // Nothing was ever delivered to this contact, so there is nothing
            // here to end either.
            return;
        }
        const auto ref = it->second;
        windows_.erase(it);
        if (decision.operation != TouchDecision::Operation::Up) {
            // Only this contact ended; the press belongs to another one, and
            // that press must not be ended here.
            return;
        }
        if (!ref.get()) {
            // The window of the press is gone: its release cannot be delivered.
            return;
        }
        // The release belongs to the contact that came up, and not to the first
        // contact of the sequence. wl_touch.up carries no coordinates, so the
        // position here is the last one stored for that contact: its press
        // position, moved by any motion of that same contact.
        notify(ref.get(), TouchNotify::Up, decision.position.first,
               decision.position.second);
        // The release may destroy the window, and a window that is gone cannot
        // be left. The release may also have brought a new contact down on it:
        // a contact that is still over the window makes the leave untrue, and
        // the leave would stop the repeat of that new press.
        if (ref.get() && !contactOn(ref.get())) {
            notify(ref.get(), TouchNotify::Leave, 0, 0);
        }
    }

    /// wl_touch.cancel: no contact of this sequence will ever come up, so every
    /// live window of it is told to cancel and the sequence is forgotten.
    void cancel() {
        // Everything that belongs to this sequence is taken out of the
        // dispatcher before anything is notified. A notification may start a
        // new sequence, and that new sequence is then in windows_ and in the
        // state machine while the loop below works only with what it moved
        // aside here.
        sequence_.reset();
        std::map<std::uint64_t, TrackableObjectReference<Window>> pending;
        pending.swap(windows_);
        std::vector<Window *> notified;
        for (auto &entry : pending) {
            // A cancel notification may destroy another window of the same
            // sequence, so each one is resolved from its own reference.
            auto *target = entry.second.get();
            if (!target) {
                continue;
            }
            // One cancel per window: the sequence is one thing to cancel, not
            // one per contact, and the window side stops its repeat once.
            if (std::find(notified.begin(), notified.end(), target) ==
                notified.end()) {
                notified.push_back(target);
                notify(target, TouchNotify::Cancel, 0, 0);
            }
        }
    }

    const TouchSequence &sequence() const { return sequence_; }

private:
    static TouchNotify notificationOf(TouchDecision::Operation operation) {
        switch (operation) {
        case TouchDecision::Operation::Down:
            return TouchNotify::Down;
        case TouchDecision::Operation::ExtraDown:
            return TouchNotify::ExtraDown;
        case TouchDecision::Operation::Motion:
            return TouchNotify::Motion;
        case TouchDecision::Operation::Up:
            return TouchNotify::Up;
        case TouchDecision::Operation::None:
            break;
        }
        return TouchNotify::Leave; // not reached
    }

    void notify(Window *window, TouchNotify notification, int x, int y) {
        window->notify(notification, x, y);
    }

    /// The notification goes to the window of one contact of the sequence, if
    /// that contact has a window and it is still there.
    void notifyContact(const std::optional<ContactRef> &contact,
                       TouchNotify notification) {
        if (!contact) {
            return;
        }
        const auto it = windows_.find(contact->registration);
        if (it == windows_.end()) {
            return;
        }
        const auto ref = it->second;
        if (ref.get()) {
            notify(ref.get(), notification, 0, 0);
        }
    }

    /// Whether a contact of this sequence is still over that window.
    bool contactOn(Window *window) const {
        for (const auto &entry : windows_) {
            if (entry.second.get() == window) {
                return true;
            }
        }
        return false;
    }

    TouchSequence sequence_;
    /// The window of every live contact, keyed by the contact rather than by
    /// its wl_touch id, which the compositor may reuse.
    std::map<std::uint64_t, TrackableObjectReference<Window>> windows_;
};

} // namespace virtualkeyboardui
} // namespace fcitx

#endif // _FCITX_UI_CLASSIC_TOUCHDISPATCHER_H_
