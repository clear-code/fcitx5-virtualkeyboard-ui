/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#include "virtualkeyboard.h"
#include <pango/pangocairo.h>
#if USE_CUSTOM_LAYOUT
#include "virtualkeyboardcustom.h"
#include <sstream>
#endif

FCITX_DEFINE_LOG_CATEGORY(keyboard, "keyboard")

namespace fcitx::virtualkeyboardui {

#if USE_CUSTOM_LAYOUT
namespace {
class UnavailableCustomKeyboard final : public NullI18nKeyboard {
public:
    void syncState(VirtualKeyboard *, const std::string &) override {}
};

class SelectionSyncGuard {
public:
    explicit SelectionSyncGuard(bool &busy) : busy_(busy) { busy_ = true; }
    ~SelectionSyncGuard() { busy_ = false; }
private:
    bool &busy_;
};
} // namespace
#endif

void VirtualKey::paintLabel(VirtualKeyboard *keyboard, cairo_t *cr, PangoLayout *layout) {
    cairo_save(cr);

    PangoAttrListUniquePtr attrList(pango_attr_list_new());
    pango_layout_set_attributes(layout, attrList.get());

    applyFont(keyboard, layout, attrList.get());
    fillLayout(keyboard, layout, attrList.get());

    int width, height;
    pango_layout_get_pixel_size(layout, &width, &height);
    cairo_translate(cr, (width_ - width) / 2, (height_ - height) / 2);
    pango_cairo_show_layout(cr, layout);

    pango_layout_set_text(layout, "", -1);
    pango_layout_set_attributes(layout, NULL);
    pango_layout_set_font_description(layout, NULL);

    cairo_restore(cr);
}

void VirtualKey::applyFont(
    VirtualKeyboard *keyboard,
    PangoLayout *layout,
    PangoAttrList *attrList
) {
    auto fontDesc = keyboard->getFontDesc(fontSize_);
    pango_layout_set_font_description(layout, fontDesc);

    if (keyboard->languageCode().empty()) return;
    auto language = pango_language_from_string(keyboard->languageCode().c_str());
    if (!language) return;

    pango_attr_list_insert(attrList, pango_attr_language_new(language));
}

void VirtualKey::fillLayout(
    VirtualKeyboard *keyboard,
    PangoLayout *layout,
    PangoAttrList *attrList
) {
    auto [r, g, b] = fontColorRgb_;
    auto text = label(keyboard);
    addForegroundAttr(attrList, r, g, b);
    pango_layout_set_text(layout, text, -1);
}

void VirtualKey::paintBackground(cairo_t *cr, bool highlight) {
    cairo_save(cr);

    cairo_set_source_rgb(cr, 0.8, 0.8, 0.8);
    cairo_rectangle(cr, 0, 0, width_, height_);
    cairo_stroke(cr);

    if (highlight) {
        cairo_set_source_rgb(cr, 0.7, 0.7, 0.7);
        cairo_rectangle(cr, 1, 1, width_ - 2, height_ - 2);
        cairo_fill(cr);
    } else if (useCustomBackgroundColor_) {
        auto [r, g, b] = customBackgroundColorRgb_;
        cairo_set_source_rgb(cr, r, g, b);
        cairo_rectangle(cr, 1, 1, width_ - 2, height_ - 2);
        cairo_fill(cr);
    }

    cairo_restore(cr);
}

VirtualKeyboard::VirtualKeyboard(Instance *instance, PangoContext *pangoContext)
    : instance_(instance) {
    pangoLayout_.reset(pango_layout_new(pangoContext));
    i18nKeyboard_.reset(new NullI18nKeyboard());

#if USE_CUSTOM_LAYOUT
    // Same existing EventLoop/one-shot mechanism as Core's UI update queue.
    // Coalesce nested notifications but do not lose their required reevaluation.
    selectionDefer_ = instance_->eventLoop().addDeferEvent([this](EventSource *) {
        if (pendingSelection_) {
            syncState();
            updateInputPanel();
        }
        return true;
    });
    selectionDefer_->setEnabled(false);
#endif
    syncState();
}

bool VirtualKeyboard::syncState() {
    FCITX_KEYBOARD() << "Try to sync state.";
#if USE_CUSTOM_LAYOUT
    if (syncingSelection_) {
        pendingSelection_ = true;
        selectionDefer_->setOneShot();
        return false;
    }
    SelectionSyncGuard guard(syncingSelection_);
    pendingSelection_ = false;
    selectionDefer_->setEnabled(false);
    return syncCustomSelection();
#else
    auto imItems = instance_->inputMethodManager().currentGroup().inputMethodList();

    auto [newI18nKeyboard, hasFound] = i18nKeyboardSelector_.select(imItems);
    if (hasFound && newI18nKeyboard->type() != i18nKeyboard_->type()) {
        setI18nKeyboard(newI18nKeyboard);
        return true;
    }
    if (newI18nKeyboard) {
        delete newI18nKeyboard;
    }

    auto curImName = instance_->currentInputMethod();

    i18nKeyboard_->syncState(this, curImName);
    return false;
#endif
}

#if USE_CUSTOM_LAYOUT
bool VirtualKeyboard::syncCustomSelection() {
    std::optional<KeyboardSelectionIdentity> current;
    if (selectionIdentity_ && !i18nKeyboard_->keys().empty()) {
        if (const auto *builtin = std::get_if<BuiltinKeyboardIdentity>(&*selectionIdentity_)) {
            if (builtin->type == i18nKeyboard_->type()) current = selectionIdentity_;
        } else if (auto *custom = dynamic_cast<CustomKeyboard *>(i18nKeyboard_.get())) {
            const auto &identity = std::get<LayoutCandidate>(*selectionIdentity_);
            if (identity.inputMethodName == custom->selectedInputMethod_) current = selectionIdentity_;
        }
    }
    const auto &paths = StandardPath::global();
    auto config = readLayoutConfiguration(paths);
    auto evaluation = evaluateCurrentKeyboardSelection(
        config.config, paths, instance_->inputMethodManager(), current);
    std::ostringstream diagnostics;
    const auto append = [&](const std::vector<LayoutDiagnostic> &items) {
        for (const auto &item : items) {
            // An absent optional file/group is normal for built-in layouts.
            if (item.issue == LayoutIssue::ConfigMissing || item.issue == LayoutIssue::GroupMissing) continue;
            diagnostics << static_cast<int>(item.issue) << ':' << item.subject << ':' << item.systemError << '\n';
        }
    };
    append(config.diagnostics);
    append(evaluation.diagnostics);
    const auto message = diagnostics.str();
    if (message != selectionDiagnostics_) {
        if (!message.empty()) FCITX_WARN() << "Keyboard selection diagnostics:\n" << message;
        selectionDiagnostics_ = message;
    }

    if (auto replacement = evaluation.result.takeReplacement()) {
        auto *custom = dynamic_cast<CustomKeyboard *>(replacement->keyboard.get());
        if (const auto *identity = std::get_if<LayoutCandidate>(&replacement->identity)) {
            if (!custom) {
                FCITX_ERROR() << "Custom selection has no CustomKeyboard";
                return false;
            }
            if (!isCurrentCustomInputMethod(instance_->inputMethodManager(), *identity)) {
                pendingSelection_ = true;
                selectionDefer_->setOneShot();
                return false;
            }
            if (!custom->bindInputMethod(identity->inputMethodName)) {
                FCITX_ERROR() << "Custom selection cannot bind its input method";
                return false;
            }
        } else if (custom || replacement->keyboard->type() == KeyboardType::Custom) {
            FCITX_ERROR() << "Built-in selection has a CustomKeyboard";
            return false;
        }
        // Prepare/bind first. Publish BOTH fields before releasing old keys or
        // invoking IM callbacks. No second updateKeys on prepared candidates.
        auto old = std::move(i18nKeyboard_);
        // Layout replacement invalidates the pressed key: stop its repeat.
        cancelRepeat();
        pushingKey_.unwatch();
        i18nKeyboard_ = std::move(replacement->keyboard);
        selectionIdentity_ = std::move(replacement->identity);
        old.reset();
        if (custom) {
            custom->syncState(this, instance_->currentInputMethod());
        } else {
            // Preserve the initial built-in IM selection, including Anthy.
            setCurrentInputMethod(imeNames[i18nKeyboard_->type()]);
        }
        return true;
    }
    if (std::holds_alternative<SelectionUnavailable>(evaluation.result.value()) &&
        i18nKeyboard_->type() == KeyboardType::Custom) {
        auto empty = std::make_unique<UnavailableCustomKeyboard>();
        auto old = std::move(i18nKeyboard_);
        cancelRepeat();
        pushingKey_.unwatch();
        i18nKeyboard_ = std::move(empty);
        selectionIdentity_.reset();
        old.reset();
        return false; // No valid selection for switchLanguage to stop at.
    }
    // Reuse, non-Custom Unavailable, and the Custom-only inactive state.
    // The existing 0647956 correction and Anthy override remain untouched.
    i18nKeyboard_->syncState(this, instance_->currentInputMethod());
    return false;
}
#endif

#if !USE_CUSTOM_LAYOUT
void VirtualKeyboard::setI18nKeyboard(I18nKeyboard *i18nKeyboard) {
    FCITX_KEYBOARD() << "Set I18nKeyboard:" << imeNames[i18nKeyboard->type()];
    setCurrentInputMethod(imeNames[i18nKeyboard->type()]);
    // The old keyboard's keys are deleted by this replacement.
    cancelRepeat();
    i18nKeyboard_.reset(i18nKeyboard);
    i18nKeyboard_->updateKeys();
}
#endif

void VirtualKeyboard::switchLanguage() {
    if (instance_->inputMethodManager().groupCount() < 2) return;

    // Language switching rebuilds the keys and clears the Shift latch without
    // toggleShift(): stop the repeat explicitly.
    cancelRepeat();
    pushingKey_.unwatch();
    isShiftOn_ = false;

    const auto maxTryCount = 10;
    auto tryCount = 0;
    do
    {
        enumerateGroup();

        tryCount ++;
        if (maxTryCount <= tryCount) {
            break;
        }
    } while (!syncState());
}

void VirtualKeyboard::setCurrentInputMethod(const std::string &name) {
#if USE_CUSTOM_LAYOUT
    // Invalid names cannot be forwarded even from the legacy Unknown/Null
    // synchronization path. Core would ignore them; keep OFF unchanged.
    if (name.empty() || name.find('\0') != std::string::npos) return;
#endif
    instance_->setCurrentInputMethod(name);
}

void VirtualKeyboard::enumerateGroup() {
    instance_->inputMethodManager().enumerateGroup(true);
}

std::tuple<const std::string, bool> VirtualKeyboard::getIMActionText(
    const std::string &name,
    bool getShort
) {
    auto inputContext = lastInputContext_.get();
    if (!inputContext) return {"", false};

    const auto action = imAction(name);
    if (!action) return {"", false};

    const auto text = getShort ? action->shortText(inputContext) : action->longText(inputContext);
    return {text, true};
}

bool VirtualKeyboard::activateIMAction(const std::string &name) {
    auto inputContext = lastInputContext_.get();
    if (!inputContext) return false;

    const auto action = imAction(name);
    if (!action) return false;

    action->activate(inputContext);
    return true;
}

Action *VirtualKeyboard::imAction(const std::string &name) const {
    return instance_->userInterfaceManager().lookupAction(name);
}

std::string VirtualKeyboard::inputMethodOf(InputContext *inputContext) const {
    if (!inputContext) return {};
    return instance_->inputMethod(inputContext);
}

void VirtualKeyboard::sendShiftModifierToIM(InputContext *inputContext, bool isRelease) {
    const auto keyFromName = fcitx::Key("SHIFT_Shift_R");
    const auto shiftKey = fcitx::Key(keyFromName.sym(), keyFromName.states(), 62);
    auto event = KeyEvent(inputContext, shiftKey, isRelease);
    inputContext->keyEvent(event);
}

bool VirtualKeyboard::isPreediting() {
    auto inputContext = lastInputContext_.get();
    if (!inputContext) {
        return false;
    }

    return !inputContext->inputPanel().empty();
}

void VirtualKeyboard::updateInputPanel() {
    auto inputContext = lastInputContext_.get();
    if (!inputContext) {
        return;
    }

    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
}

bool VirtualKeyboard::isSelectingCandidates() {
    auto inputContext = lastInputContext_.get();
    if (!inputContext) {
        return false;
    }

    auto candidateList = inputContext->inputPanel().candidateList();
    return !!candidateList;
}

void VirtualKeyboard::paint(cairo_t *cr, unsigned int offsetX, unsigned int offsetY) {
    int curX = offsetX;
    int curY = offsetY;

    cairo_save(cr);
    cairo_translate(cr, curX, curY);

    paintBackground(cr);

    for (const auto &key : keys())
    {
        if (key->visible()) {
            auto highlight = (pushingKey() == key.get());
            key->paintBackground(cr, highlight);
            key->paintLabel(this, cr, pangoLayout_.get());
            key->setRegion(curX, curY);
        }

        if (key->newLine()) {
            curX = offsetX;
            curY += key->height();
            cairo_restore(cr);
            cairo_save(cr);
            cairo_translate(cr, offsetX, curY);
        } else {
            curX += key->width();
            cairo_translate(cr, key->width(), 0);
        }
    }

    cairo_restore(cr);
}

void VirtualKeyboard::paintBackground(cairo_t *cr) {
    auto [keyboardWidth, keyboardHeight] = size();
    cairo_set_source_rgb(cr, 0.95, 0.95, 0.95);
    cairo_rectangle(cr,
                    -static_cast<double>(marginX()),
                    -static_cast<double>(marginY()),
                    keyboardWidth  + 2 * marginX(),
                    keyboardHeight + 2 * marginY());
    cairo_fill(cr);
}

std::pair<unsigned int, unsigned int> VirtualKeyboard::size() {
    unsigned int width = 0, height = 0, w = 0;

    for (const auto &key : keys())
    {
        w += key->width();
        if (height == 0)
            height += key->height();

        if (key->newLine()) {
            width = MAX(width, w);
            height += key->height();
            w = 0;
        }
    }

    return {width, height};
}

bool VirtualKeyboard::click(InputContext *inputContext, int x, int y,
                            bool isRelease, bool allowRepeat) {
    // A delivery may destroy this keyboard, e.g. by rebuilding the window that
    // owns it. Every use of this object after a delivery is guarded by this
    // reference.
    auto self = watch();

    // A release callback may rebuild the layout, including deleting itself.
    // Clear the pressed state before calling it and never reuse an earlier hit.
    const auto releasePushingKey = [this, inputContext]() {
        auto *key = pushingKey();
        pushingKey_.unwatch();
        // Stopping the repeat and delivering the terminal release are separate
        // actions: the stop itself sends nothing.
        cancelRepeat();
        if (key) {
            key->click(this, inputContext, true);
        }
    };

    auto [clickedKey, hasFound] = findClickedKey(x, y);
    if (!hasFound) {
        releasePushingKey();
        return false;
    }

    if (isRelease) {
        cancelRepeat();
        if (pushingKey()) {
            releasePushingKey();
        } else {
            pushingKey_.unwatch();
            clickedKey->click(this, inputContext, true);
        }
    } else {
        if (pushingKey() && pushingKey() != clickedKey) {
            releasePushingKey();
            if (!self.get()) {
                // The release rebuilt the window, and this keyboard with it.
                return false;
            }
            std::tie(clickedKey, hasFound) = findClickedKey(x, y);
            if (!hasFound) {
                return false;
            }
        }
        // Weak identity, not an address comparison: even a replacement allocated
        // at the same address must not become the pressed key of this event.
        auto pressed = clickedKey->watch();
        // The press generation is taken before the first delivery. A stop
        // request that arrives inside that delivery moves stopEpoch, and a
        // reentrant press moves pressEpoch, so neither can be missed below.
        const auto pressEpoch = ++pressEpoch_;
        const auto stopEpoch = repeatEpoch_;
        clickedKey->click(this, inputContext, false);
        // The delivery may have destroyed this keyboard, the key or the input
        // context, switched the input context, or started another press. In
        // every one of those cases this press gets no timer, and the pressed
        // state is left with whoever owns it now.
        if (!self.get() || pressEpoch != pressEpoch_ || !pressed.get() ||
            inputContext != lastInputContext_.get()) {
            return true;
        }
        pushingKey_ = pressed;
        maybeStartRepeat(pressed.get(), inputContext, allowRepeat, stopEpoch);
    }

    return true;
}

void VirtualKeyboard::maybeStartRepeat(VirtualKey *key,
                                      InputContext *inputContext,
                                      bool allowRepeat, uint64_t stopEpoch) {
    if (!allowRepeat || repeatSettings_.rate <= 0 || !inputContext) {
        return;
    }
    // A stop request that arrived while the first press was being delivered
    // belongs to this press. Restoring the setting, the focus or the delivery
    // state afterwards never makes the same press repeat.
    if (stopEpoch != repeatEpoch_) {
        return;
    }
    // Only the input context this keyboard is currently showing may repeat. An
    // older context can still be alive and focused, and that is not permission.
    if (inputContext != lastInputContext_.get()) {
        return;
    }
    const auto capability = key->repeatCapability();
    const auto deliveredKey = key->repeatDeliveredKey(this);
    const auto group = deliveredKey ? repeatGroupOfKey(*deliveredKey)
                                    : RepeatGroup::None;
    const RepeatContext context{isShiftOn_};
    if (!deliveredKey ||
        !mayStartRepeat(capability, group, repeatSettings_, context)) {
        return;
    }

    auto session = std::make_unique<RepeatSession>();
    session->epoch = ++repeatEpoch_;
    session->key = key->watch();
    session->ic = inputContext->watch();
    session->deliveredKey = *deliveredKey;
    session->group = group;
    session->timer = instance_->eventLoop().addTimeEvent(
        CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + RepeatDelayUs,
        RepeatTimerAccuracyUs,
        [this, epoch = session->epoch](EventSourceTime *, uint64_t) {
            return onRepeatTick(epoch);
        });
    // One-shot: every later tick re-arms from the current time, so a delayed
    // event loop never produces a burst of catch-up deliveries.
    session->timer->setOneShot();
    repeat_ = std::move(session);
}

bool VirtualKeyboard::repeatStillAllowed(const RepeatSession &session) const {
    if (repeatSettings_.rate <= 0) {
        return false;
    }
    if ((repeatSettings_.groups & repeatGroupBit(session.group)) == 0) {
        return false;
    }
    // The press-time Shift latch is not re-checked here: a latch change calls
    // cancelRepeat() through toggleShift(). This is the auxiliary guard.
    return !isShiftOn_;
}

bool VirtualKeyboard::onRepeatTick(uint64_t epoch) {
    // The delivery below may destroy this keyboard along with the session that
    // owns this callback, so every later use of this object is guarded.
    auto self = watch();
    if (!repeat_ || repeat_->epoch != epoch) {
        // A stale generation must not reserve or stop anything for the current
        // press.
        return false;
    }
    auto *key = repeat_->key.get();
    auto *inputContext = repeat_->ic.get();
    if (!key || !inputContext || !inputContext->hasFocus() ||
        inputContext != lastInputContext_.get() ||
        !repeatStillAllowed(*repeat_)) {
        cancelRepeat();
        return false;
    }

    // The delivery must not read through the session: it may stop the repeat,
    // and that destroys the session this callback is running for.
    const Key deliveredKey = repeat_->deliveredKey;
    key->deliverRepeatedPress(self.get(), inputContext, deliveredKey);

    if (!self.get()) {
        // The keyboard is gone with this session and its timer: there is
        // nothing left to stop or to re-arm.
        return false;
    }
    // The delivery may have changed the layout, the input context, the
    // settings or the Shift state, or started a new press generation.
    // Re-validate before reserving the next tick.
    if (!repeat_ || repeat_->epoch != epoch) {
        return false;
    }
    key = repeat_->key.get();
    inputContext = repeat_->ic.get();
    if (!key || !inputContext || !inputContext->hasFocus() ||
        inputContext != lastInputContext_.get() ||
        !repeatStillAllowed(*repeat_)) {
        cancelRepeat();
        return false;
    }
    auto *timer = repeat_->timer.get();
    timer->setTime(now(timer->clock()) + repeatPeriodUs(repeatSettings_.rate));
    timer->setOneShot();
    return true;
}

void VirtualKeyboard::stopRepeatOutsidePressedKey(int x, int y) {
    if (!repeat_) {
        return;
    }
    // The pressed key is still the pressed key after this: only the repeat
    // stops, and the same press never starts a new one.
    auto *key = pushingKey();
    if (!key || key->contains(x, y)) {
        return;
    }
    cancelRepeat();
}

std::tuple<VirtualKey *, bool> VirtualKeyboard::findClickedKey(int x, int y) {
    for (const auto &key : keys())
    {
        if (!(key->visible() && key->contains(x, y))) continue;
        return {key.get(), true};
    }
    return {nullptr, false};
}

} // namespace fcitx::virtualkeyboardui
