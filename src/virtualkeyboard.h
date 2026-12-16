/*
 * SPDX-FileCopyrightText: 2021-2021 daipom <fukuda@clear-code.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_UI_CLASSIC_VIRTUALKEYBOARD_H_
#define _FCITX_UI_CLASSIC_VIRTUALKEYBOARD_H_

#include "common.h"
#include "keyrepeat.h"
#include "virtualkeyboardi18n.h"
#if USE_CUSTOM_LAYOUT
#include "virtualkeyboardselection.h"
#endif
#include <cairo/cairo.h>
#include <pango/pango.h>
#include "fcitx/instance.h"
#include "fcitx/inputcontext.h"
#include "fcitx/inputmethodmanager.h"
#include "fcitx/inputmethodentry.h"
#include "fcitx/userinterfacemanager.h"
#include "fcitx/action.h"
#include "fcitx/inputpanel.h"
#include <fcitx-utils/event.h>
#include <fcitx-utils/trackableobject.h>
#include "fcitx-utils/log.h"
#include <optional>

namespace fcitx {
namespace virtualkeyboardui {

class VirtualKeyboard;
class VirtualKey : public TrackableObject<VirtualKey> {
public:
    using PangoAttrListUniquePtr = UniqueCPtr<PangoAttrList, pango_attr_list_unref>;
    static constexpr double DefaultFontSize = 22;
    static void addForegroundAttr(PangoAttrList *attrList,
                                  double r, double g, double b,
                                  guint start_index = 0,
                                  guint end_index = G_MAXUINT) {
        const auto scale = std::numeric_limits<uint16_t>::max();
        auto attr = pango_attr_foreground_new(r * scale, g * scale, b * scale);
        attr->start_index = start_index;
        attr->end_index = end_index;
        pango_attr_list_insert(attrList, attr);
    }

public:
    virtual const char* label(VirtualKeyboard *keyboard) const = 0;
    virtual void click(VirtualKeyboard *keyboard, InputContext *inputContext, bool isRelease) = 0;
    virtual void paintLabel(VirtualKeyboard *keyboard, cairo_t *cr, PangoLayout *layout);

    /// Key-repeat capability of this class' click() implementation. The
    /// default is Unknown, so new or undecided key classes never repeat.
    virtual RepeatCapability repeatCapability() const {
        return RepeatCapability::Unknown;
    }
    /// The key a repeat tick would re-deliver, or nothing when the press half
    /// has no key event (for example a label-only commit key).
    virtual std::optional<Key> repeatDeliveredKey(VirtualKeyboard *) const {
        return std::nullopt;
    }
    /// Re-delivers only the press half for one repeat tick. Called after the
    /// session has been revalidated; must not change UI state.
    virtual void deliverRepeatedPress(VirtualKeyboard *, InputContext *,
                                     const Key &) {}
    void paintBackground(cairo_t *cr, bool highlight);

    void setRegion(int x, int y) {
        region_
            .setPosition(x, y)
            .setSize(width_, height_);
    }
    bool contains(int x, int y) const { return region_.contains(x, y); }

    void setCustomWidth(double width) {
        width_ = width;
    }

    void setCustomLayout(double scale, bool newLine = false) {
        newLine_ = newLine;
        width_ *= scale;
    }

    void setFontColor(std::tuple<double, double, double> colorRgb) {
        fontColorRgb_ = colorRgb;
    }

    void setFontSize(double size) {
        fontSize_ = size;
    }

    void setCustomBackgroundColor(std::tuple<double, double, double> colorRgb) {
        useCustomBackgroundColor_ = true;
        customBackgroundColorRgb_ = colorRgb;
    }

    double width() { return width_; }
    double height() { return height_; }
    bool newLine() { return newLine_; }
    bool visible() { return visible_; }

protected:
    virtual void applyFont(
        VirtualKeyboard *keyboard,
        PangoLayout *layout,
        PangoAttrList *attrList
    );
    virtual void fillLayout(
        VirtualKeyboard *keyboard,
        PangoLayout *layout,
        PangoAttrList *attrList
    );

    Rect region_;
    double fontSize_ = DefaultFontSize;
    std::tuple<double, double, double> fontColorRgb_ = {0.3, 0.35, 0.4};
    bool useCustomBackgroundColor_ = false;
    std::tuple<double, double, double> customBackgroundColorRgb_ = {0, 0, 0};
    double width_ = 60;
    double height_ = 50;
    bool newLine_ = false;
    bool visible_ = true;
};

class VirtualKeyboard : public TrackableObject<VirtualKeyboard> {
public:
    VirtualKeyboard(Instance *instance, PangoContext *pangoContext);
#if USE_CUSTOM_LAYOUT
    // The deferred callback observes this object's stable address.
    VirtualKeyboard(VirtualKeyboard &&) = delete;
    VirtualKeyboard &operator=(VirtualKeyboard &&) = delete;
#endif
    void paint(cairo_t *cr, unsigned int offsetX, unsigned int offsetY);
    bool click(InputContext *inputContext, int x, int y, bool isRelease,
               bool allowRepeat = false);
    bool syncState();
    void setInputContext(InputContext *inputContext) {
        // Switching the input context is a stop point: the pressed key belongs
        // to the previous context, and that context may still be alive and
        // focused. Only the context this keyboard is currently showing may
        // keep repeating.
        if (inputContext != lastInputContext_.get()) {
            cancelRepeat();
        }
        lastInputContext_ = inputContext->watch();
    }
    void switchLanguage();
    void setCurrentInputMethod(const std::string &name);
    void enumerateGroup();
    std::tuple<const std::string, bool> getIMActionText(
        const std::string &name,
        bool getShort
    );
    bool activateIMAction(const std::string &name);

    /// The input context whose panel and keyboard are being shown, or null
    /// before the first one. Engine state belongs to a context: another
    /// context has its own state and may use another input method.
    InputContext *currentInputContext() const { return lastInputContext_.get(); }
    /// A UserInterfaceManager action by name, or null when no add-on has
    /// registered that name. Actions are global, so this says nothing about
    /// which input method is selected.
    Action *imAction(const std::string &name) const;
    /// The input method serving a context, which is not always the globally
    /// current one. Empty when the context cannot be used for input.
    std::string inputMethodOf(InputContext *inputContext) const;

    /// Some IMs needs to handle the single Shift key event,
    /// not only the states of the main key.
    /// Ex. In IMs using customXkbState such as keyboard-ru, some states of modifiers are not
    /// propagated.
    /// So it is not enough to process states of the main key in `WaylandIMInputContextV1`
    /// in these IMs.
    /// (See event implementation of
    /// `EventWatcherPhase::ReservedFirst` of `EventType::InputContextKeyEvent` in `Instance`.)
    void sendShiftModifierToIM(InputContext *inputContext, bool isRelease);

    bool isPreediting();
    bool isSelectingCandidates();
    void updateInputPanel();

    std::string languageCode() const { return i18nKeyboard_->languageCode(); }
    std::vector<std::unique_ptr<VirtualKey>> &keys() const { return i18nKeyboard_->keys(); }
    I18nKeyboard *i18nKeyboard() const { return i18nKeyboard_.get(); }
    template<class T>
    T *i18nKeyboard() const {
        static_assert(std::is_base_of<I18nKeyboard, T>::value,
            "type parameter of this function must derive from I18nKeyboard");
        return static_cast<T *>(i18nKeyboard_.get());
    }

    std::pair<unsigned int, unsigned int> size();
    unsigned int marginX() { return 15; }
    unsigned int marginY() { return 6; }
    VirtualKey *pushingKey() { return pushingKey_.get(); }
    bool isShiftOn() { return isShiftOn_; }
    void toggleShift() {
        isShiftOn_ = !isShiftOn_;
        // A delivery-state change stops a running repeat. Restoring the
        // previous state never restarts the same press.
        cancelRepeat();
    }

    /// Key-repeat. The configuration layer pushes validated settings; a change
    /// stops any running repeat. rate 0 keeps the feature off and creates no
    /// timer.
    void setRepeatSettings(const RepeatSettings &settings) {
        if (settings == repeatSettings_) {
            return;
        }
        repeatSettings_ = settings;
        cancelRepeat();
    }
    const RepeatSettings &repeatSettings() const { return repeatSettings_; }
    /// Stops the repeat of the current press without sending any event.
    void cancelRepeat() {
        // A stop request does not belong to a session: it also invalidates a
        // press whose first delivery is still running, where there is no
        // session yet. The epoch moves first, so a callback that is already
        // running cannot re-arm after this point.
        ++repeatEpoch_;
        repeat_.reset();
    }
    bool repeatActive() const { return static_cast<bool>(repeat_); }

    /// Stops a running repeat when a pointer or a touch has moved outside the
    /// pressed key, including a leave, which uses a position outside every
    /// key. The pressed state itself is left untouched: the same press still
    /// ends normally and never starts a repeat again.
    void stopRepeatOutsidePressedKey(int x, int y);

    const PangoFontDescription *getFontDesc(double fontSize) {
        int size = fontSize * PANGO_SCALE;
        auto context = pango_layout_get_context(pangoLayout_.get());
        if (fontDescMap_.find(size) == fontDescMap_.end()) {
            auto origFontDesc = pango_context_get_font_description(context);
            auto fontDesc = pango_font_description_copy(origFontDesc);
            pango_font_description_set_absolute_size(fontDesc, size);
            fontDescMap_[size].reset(fontDesc);
        }
        return fontDescMap_[size].get();
    }

private:
    Instance *instance_;
    GObjectUniquePtr<PangoLayout> pangoLayout_;
    std::map<int, UniqueCPtr<PangoFontDescription, pango_font_description_free>> fontDescMap_;
    TrackableObjectReference<InputContext> lastInputContext_;

    struct RepeatSession {
        uint64_t epoch = 0;
        TrackableObjectReference<VirtualKey> key;
        TrackableObjectReference<InputContext> ic;
        Key deliveredKey;
        RepeatGroup group = RepeatGroup::None;
        // Declared last so the timer goes before the references it uses.
        std::unique_ptr<EventSourceTime> timer;
    };

    std::tuple<VirtualKey *, bool> findClickedKey(int x, int y);
    void paintBackground(cairo_t *cr);
    void maybeStartRepeat(VirtualKey *key, InputContext *inputContext,
                         bool allowRepeat, uint64_t stopEpoch);
    bool repeatStillAllowed(const RepeatSession &session) const;
    bool onRepeatTick(uint64_t epoch);
#if !USE_CUSTOM_LAYOUT
    void setI18nKeyboard(I18nKeyboard *i18nKeyboard);
#endif
#if USE_CUSTOM_LAYOUT
    bool syncCustomSelection();
    std::optional<KeyboardSelectionIdentity> selectionIdentity_;
    bool syncingSelection_ = false;
    bool pendingSelection_ = false;
    std::string selectionDiagnostics_;
#endif

    TrackableObjectReference<VirtualKey> pushingKey_;
    bool isShiftOn_ = false;
    std::unique_ptr<I18nKeyboard> i18nKeyboard_;
    I18nKeyboardSelector i18nKeyboardSelector_;
#if USE_CUSTOM_LAYOUT
    // Destroy/cancel the callback before the fields it observes.
    std::unique_ptr<EventSource> selectionDefer_;
#endif

    RepeatSettings repeatSettings_;
    /// One counter per physical press, taken before the first delivery. A
    /// reentrant press moves it, so the outer press can see that it no longer
    /// owns the pressed state.
    uint64_t pressEpoch_ = 0;
    /// One counter per stop request and per session. A session is only current
    /// while this still has the value it was created with, so an older
    /// callback can neither stop nor re-arm a newer generation.
    uint64_t repeatEpoch_ = 0;
    // Declared last: the repeat timer is released before the state its
    // callback observes, including on owner destruction.
    std::unique_ptr<RepeatSession> repeat_;
};

} // namespace virtualkeyboardui
} // namespace fcitx

FCITX_DECLARE_LOG_CATEGORY(keyboard);

#define FCITX_KEYBOARD() FCITX_LOGC(::keyboard, Debug)

#endif // _FCITX_UI_CLASSIC_VIRTUALKEYBOARD_H_
