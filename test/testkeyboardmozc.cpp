/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The Mozc keyboard: selection, state synchronization and key delivery.
 *
 * Headless, and deliberately without the real Mozc add-on: the input method
 * named "mozc" here is a test engine that records what the UI delivers.
 * What the real Mozc makes of those keys is a runtime question, checked
 * separately; this file only proves that the UI selects and keeps the Mozc
 * keyboard and sends ordinary key events for it.
 *
 * Covered: the "mozc" IM name selects MozcKeyboard through the real
 * selection path, syncState() keeps that selection instead of falling back
 * to keyboard-us, no Anthy UserInterfaceManager action is queried or
 * activated, the label of a key and the key that reaches the engine agree
 * (including Shift and the mark keys, which reach a non-V4 engine as a
 * key event through Core's VirtualKeyboardEvent fallback), the key set
 * carries no mode-switch key for the features this keyboard does not
 * implement, the rows are equal-width lines with no trailing break, the
 * Anthy ja.json is not adopted for Mozc, switching to
 * another language group and back restores the Mozc keyboard, and a new
 * input context or a focus cycle keeps the Mozc selection.
 *
 * The composition-mode row is covered separately: it appears only when the
 * Mozc mode actions are registered, it shows the mode the actions report,
 * one click activates one action, an input method that is not Mozc and an
 * input context that is not the one being shown change or repaint nothing,
 * and a mode change reported by the engine repaints the panel.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include "virtualkeyboardmozc.h"
#include <fcitx/action.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/instance.h>
#include <fcitx/userinterfacemanager.h>
#include <fcitx-utils/standardpath.h>
#include <algorithm>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;
namespace filesystem = std::filesystem;

namespace {

// The Anthy action names the Mozc keyboard must never touch.
const std::vector<std::string> anthyActionNames = {
    "anthy-typing-method", "anthy-input-mode",
    "anthy-typing-method-romaji", "anthy-typing-method-kana",
    "anthy-input-mode-hiragana", "anthy-input-mode-katakana",
    "anthy-input-mode-half-katakana",
};

// The Mozc composition-mode action names, copied from the Mozc add-on's
// kPropCompositionModes, paired with the mode each registered action really
// sends. The add-on builds its actions in the order of its mode enum but
// registers them against the name array, and the two orders differ for the
// alpha modes: the action registered as "mozc-mode-alpha_half" sends full
// ASCII and the one registered as "mozc-mode-alpha_full" sends half ASCII.
// Each action sets its icon from the mode it sends, so the icon is what
// identifies a mode. "mozc-mode-direct" is registered as well: the keyboard
// must leave that one out of its own row.
struct ModeActionSpec {
    const char *name;
    const char *mode;
};

const std::vector<ModeActionSpec> upstreamModeActions = {
    {"mozc-mode-direct", "fcitx_mozc_direct"},
    {"mozc-mode-hiragana", "fcitx_mozc_hiragana"},
    {"mozc-mode-katakana_full", "fcitx_mozc_katakana_full"},
    {"mozc-mode-alpha_half", "fcitx_mozc_alpha_full"},
    {"mozc-mode-alpha_full", "fcitx_mozc_alpha_half"},
    {"mozc-mode-katakana_half", "fcitx_mozc_katakana_half"},
};

// The same actions with names that match their modes, in case the add-on
// fixes that pairing: the keyboard must behave the same either way.
const std::vector<ModeActionSpec> matchingModeActions = {
    {"mozc-mode-direct", "fcitx_mozc_direct"},
    {"mozc-mode-hiragana", "fcitx_mozc_hiragana"},
    {"mozc-mode-katakana_full", "fcitx_mozc_katakana_full"},
    {"mozc-mode-alpha_half", "fcitx_mozc_alpha_half"},
    {"mozc-mode-alpha_full", "fcitx_mozc_alpha_full"},
    {"mozc-mode-katakana_half", "fcitx_mozc_katakana_half"},
};

// Actions under the right names but with no mode to read: the keyboard has
// nothing to show then and must not build a row.
const std::vector<ModeActionSpec> namelessModeActions = {
    {"mozc-mode-direct", ""},   {"mozc-mode-hiragana", ""},
    {"mozc-mode-katakana_full", ""}, {"mozc-mode-alpha_half", ""},
    {"mozc-mode-alpha_full", ""},    {"mozc-mode-katakana_half", ""},
};

// The five modes this keyboard offers, in the order it draws them.
const std::vector<std::string> mozcModeLabels = {
    "ひらがな", "全角カタカナ", "半角カタカナ", "半角英数", "全角英数",
};

// The colour channel value that marks a toggle key as on, computed the way
// ToggleKey::fillLayout computes it.
guint16 channelValue(double value) {
    return static_cast<guint16>(value * std::numeric_limits<uint16_t>::max());
}

/// The colours the label of a drawn key used. The attributes belong to the
/// list being read, so only the two reference colours are owned here.
struct ColourProbe {
    fcitx::UniqueCPtr<PangoAttribute, pango_attribute_destroy> on;
    fcitx::UniqueCPtr<PangoAttribute, pango_attribute_destroy> off;
    int foregrounds = 0;
    int onMatches = 0;
    int offMatches = 0;
};

gboolean selectForeground(PangoAttribute *attribute, gpointer data) {
    auto *probe = static_cast<ColourProbe *>(data);
    if (attribute->klass->type == PANGO_ATTR_FOREGROUND) {
        probe->foregrounds++;
        // The reference colours cover the whole label as the production code's
        // does, so this compares the colour and nothing else.
        probe->onMatches += pango_attribute_equal(attribute, probe->on.get());
        probe->offMatches += pango_attribute_equal(attribute, probe->off.get());
        // Selected: the filter moves it into the list it returns, which the
        // caller releases. The list being read is not used again.
        return TRUE;
    }
    return FALSE;
}

struct Observations {
    std::vector<std::string> engineKeys;
    std::vector<std::string> forwards;
    std::vector<std::string> commits;
    std::vector<std::string> actionActivations;
    std::vector<std::string> actionQueries;
    std::vector<InputContext *> panelUpdates;
    // The input context each Mozc mode action was activated for or asked
    // about: the state of a mode belongs to one context, so which one is used
    // matters.
    std::vector<InputContext *> modeActivations;
    std::vector<InputContext *> modeStateQueries;
    // What the engine reports as the current composition mode, named by the
    // icon of the mode's action. Only the engine changes it: the UI reads it
    // and asks for a change.
    std::string mozcMode = "fcitx_mozc_hiragana";
    // Set by the fixture: models the engine applying a requested mode change
    // and reporting the new mode to every mode action.
    std::function<void(const std::string &, InputContext *)> engineModeChanged;
    bool consume = false;
    void clear() {
        engineKeys.clear();
        forwards.clear();
        commits.clear();
        actionActivations.clear();
        actionQueries.clear();
        panelUpdates.clear();
        modeActivations.clear();
        modeStateQueries.clear();
    }
};

class SpyAction : public Action {
public:
    SpyAction(Observations &observations, std::string name)
        : observations_(observations), name_(std::move(name)) {}
    std::string shortText(InputContext *) const override {
        observations_.actionQueries.push_back(name_);
        return name_;
    }
    std::string longText(InputContext *) const override {
        observations_.actionQueries.push_back(name_);
        return "Kana";
    }
    std::string icon(InputContext *) const override { return {}; }
    bool isChecked(InputContext *) const override {
        observations_.actionQueries.push_back("checked:" + name_);
        return false;
    }
    void activate(InputContext *) override {
        observations_.actionActivations.push_back(name_);
    }

private:
    Observations &observations_;
    std::string name_;
};

/// Stands in for one of the Mozc add-on's MozcModeSubAction objects: it is
/// registered under one name but sends one mode, which may be a different
/// one, and reports that mode as its icon. It reports whether it is the mode
/// the engine uses, and activating it makes the engine change the mode and
/// report that to every mode action.
class ModeSpyAction : public Action {
public:
    ModeSpyAction(Observations &observations, std::string name, std::string mode)
        : observations_(observations), name_(std::move(name)),
          mode_(std::move(mode)) {
        setCheckable(true);
    }
    std::string shortText(InputContext *) const override { return name_; }
    std::string longText(InputContext *) const override { return name_; }
    std::string icon(InputContext *) const override { return mode_; }
    bool isChecked(InputContext *inputContext) const override {
        observations_.modeStateQueries.push_back(inputContext);
        return mode_ == observations_.mozcMode;
    }
    void activate(InputContext *inputContext) override {
        observations_.actionActivations.push_back(name_);
        observations_.modeActivations.push_back(inputContext);
        if (observations_.engineModeChanged) {
            observations_.engineModeChanged(mode_, inputContext);
        }
    }
    const std::string &name() const { return name_; }

private:
    Observations &observations_;
    std::string name_;
    std::string mode_;
};

class TestEngine : public InputMethodEngine {
public:
    explicit TestEngine(Observations &observations) : observations_(observations) {}
    void keyEvent(const InputMethodEntry &, KeyEvent &event) override {
        observations_.engineKeys.push_back(
            event.key().toString() + (event.isRelease() ? ":release" : ":press"));
        // A real Mozc consumes the keys it handles; the same here, so the
        // UI-side fallbacks can be told apart from the engine's own commit.
        if (observations_.consume && !event.key().isModifier()) {
            event.filterAndAccept();
        }
    }

private:
    Observations &observations_;
};

class TestFactory : public AddonFactory {
public:
    explicit TestFactory(Observations &observations) : observations_(observations) {}
    AddonInstance *create(AddonManager *) override { return new TestEngine(observations_); }

private:
    Observations &observations_;
};

class TestContext : public InputContext {
public:
    TestContext(InputContextManager &manager, Observations &observations)
        : InputContext(manager), observations_(observations) { created(); }
    ~TestContext() override { destroy(); }
    const char *frontend() const override { return "mozc-keyboard-test"; }
    void commitStringImpl(const std::string &text) override {
        observations_.commits.push_back(text);
    }
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &event) override {
        observations_.forwards.push_back(event.rawKey().toString());
    }
    void updatePreeditImpl() override {}

private:
    Observations &observations_;
};

class Fixture {
public:
    Fixture() : factory(observations), registry{{"mozc-test", &factory}} {
        const auto &paths = StandardPath::global();
        FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) == environment.data());
        write(environment.data() + "/addon/mozc-test.conf",
              "[Addon]\nName=Mozc test\nType=StaticLibrary\nLibrary=mozc-test\n"
              "Category=InputMethod\nOnDemand=True\n");
        for (const auto *name : {"keyboard-us", "mozc"}) {
            write(environment.data() + "/inputmethod/" + name + ".conf",
                  std::string("[InputMethod]\nName=") + name + "\nLangCode=ja\nAddon=mozc-test\n");
        }
        char program[] = "testkeyboardmozc";
        char disable[] = "--disable=all";
        char enable[] = "--enable=mozc-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        FCITX_ASSERT(instance->inputMethodManager().entry("mozc"));
        // Every Anthy action name is available, so a Mozc path that asked
        // for one would get an answer and be observed here.
        for (const auto &name : anthyActionNames) {
            auto action = std::make_unique<SpyAction>(observations, name);
            FCITX_ASSERT(action->registerAction(name, &instance->userInterfaceManager()));
            spies_.push_back(std::move(action));
        }
        context = std::make_unique<TestContext>(instance->inputContextManager(), observations);
        second = std::make_unique<TestContext>(instance->inputContextManager(), observations);
        // What the keyboard asks for when it wants its own state redrawn.
        uiWatcher_ = instance->watchEvent(
            EventType::InputContextUpdateUI, EventWatcherPhase::Default,
            [this](Event &event) {
                auto &update = static_cast<InputContextUpdateUIEvent &>(event);
                if (update.component() == UserInterfaceComponent::InputPanel)
                    observations.panelUpdates.push_back(update.inputContext());
            });
        pango.reset(pango_context_new());
        group("Mozc", {"keyboard-us", "mozc"});
        group("UsOnly", {"keyboard-us"});
        select("Mozc");
        context->focusIn();
        instance->setCurrentInputMethod("mozc");
    }
    ~Fixture() {
        removeMozcModeActions();
        for (const auto &action : spies_) {
            instance->userInterfaceManager().unregisterAction(action.get());
        }
    }
    /// The Mozc add-on registers its mode actions when it is loaded, so they
    /// are absent until here. Registering and unregistering them also models
    /// the add-on coming and going. The default pairing of names and modes is
    /// the one the add-on of this checkout registers.
    void addMozcModeActions(
        const std::vector<ModeActionSpec> &specs = upstreamModeActions) {
        if (!mozcSpies_.empty()) return;
        for (const auto &spec : specs) {
            auto action = std::make_unique<ModeSpyAction>(
                observations, spec.name, spec.mode);
            FCITX_ASSERT(
                action->registerAction(spec.name, &instance->userInterfaceManager()));
            mozcSpies_.push_back(std::move(action));
        }
        observations.engineModeChanged = [this](const std::string &mode,
                                                InputContext *inputContext) {
            setMozcMode(mode, inputContext);
        };
    }
    /// What the Mozc add-on does when it is unloaded: the actions leave the
    /// user interface manager. They are kept alive here, as an unloaded
    /// add-on's objects are until it is really destroyed, so that a test can
    /// tell a new object from one it saw before: a freed action's address
    /// would otherwise be reused by the next one.
    void removeMozcModeActions() {
        for (auto &action : mozcSpies_) {
            instance->userInterfaceManager().unregisterAction(action.get());
            retiredSpies_.push_back(std::move(action));
        }
        mozcSpies_.clear();
        observations.engineModeChanged = nullptr;
    }
    /// What the Mozc add-on does in compositionModeUpdated(): the engine's
    /// mode is now something else and every mode action is told to update.
    void setMozcMode(const std::string &mode, InputContext *inputContext) {
        observations.mozcMode = mode;
        for (auto &action : mozcSpies_) {
            action->update(inputContext);
        }
    }
    ModeSpyAction *modeAction(const std::string &name) {
        for (auto &action : mozcSpies_) {
            if (action->name() == name) return action.get();
        }
        return nullptr;
    }
    void write(const std::string &path, const std::string &text) {
        FCITX_ASSERT(path.compare(0, environment.root.size() + 1, environment.root + "/") == 0);
        filesystem::create_directories(filesystem::path(path).parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream.write(text.data(), text.size());
        stream.close();
        FCITX_ASSERT(stream.good());
    }
    void group(const std::string &name, std::initializer_list<const char *> names) {
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup(name);
        InputMethodGroup value(name);
        value.setDefaultLayout("us");
        for (const auto *item : names) value.inputMethodList().emplace_back(item);
        if (value.inputMethodList().size() > 1)
            value.setDefaultInputMethod(value.inputMethodList()[1].name());
        manager.setGroup(std::move(value));
    }
    void select(const std::string &name) { instance->inputMethodManager().setCurrentGroup(name); }
    std::unique_ptr<VirtualKeyboard> keyboard(InputContext *which) {
        auto result = std::make_unique<VirtualKeyboard>(instance.get(), pango.get());
        result->setInputContext(which);
        return result;
    }
    /// The standard Anthy layout file, installed where AnthyKeyboard looks
    /// for it, to prove the Mozc keyboard does not adopt it.
    void installAnthyLayout() {
        std::ifstream file(VIRTUALKEYBOARDUI_KEYBOARDS_DIR "virtualkeyboardui-ja.json",
                           std::ios::binary);
        FCITX_ASSERT(file.is_open());
        std::ostringstream contents;
        contents << file.rdbuf();
        FCITX_ASSERT(!file.bad());
        write(environment.data() + "/virtualkeyboardui/virtualkeyboardui-ja.json",
              contents.str());
    }
    /// Puts every key outside the clickable area except this one, so a click
    /// at (10, 10) reaches exactly it.
    void place(VirtualKeyboard &vk, VirtualKey *key) {
        for (auto &other : vk.keys()) other->setRegion(-1000, -1000);
        key->setRegion(0, 0);
    }
    void click(VirtualKeyboard &vk, VirtualKey *key) {
        place(vk, key);
        FCITX_ASSERT(vk.click(context.get(), 10, 10, false));
        FCITX_ASSERT(vk.click(context.get(), 10, 10, true));
    }
    VirtualKey *byLabel(VirtualKeyboard &vk, const std::string &text) {
        for (auto &key : vk.keys()) {
            if (text == key->label(&vk)) return key.get();
        }
        FCITX_ASSERT(false);
        return nullptr;
    }
    template <typename T>
    T *byType(VirtualKeyboard &vk) {
        for (auto &key : vk.keys()) {
            if (auto *typed = dynamic_cast<T *>(key.get())) return typed;
        }
        FCITX_ASSERT(false);
        return nullptr;
    }
    /// The mode row in the order it is drawn, or empty when the keyboard has
    /// no mode row.
    std::vector<MozcModeKey *> modeRow(VirtualKeyboard &vk) {
        std::vector<MozcModeKey *> row;
        for (auto &key : vk.keys()) {
            auto *mode = dynamic_cast<MozcModeKey *>(key.get());
            if (!mode) {
                break;
            }
            row.push_back(mode);
        }
        return row;
    }
    /// Whether a toggle key would draw its label in the colour that marks it
    /// as on. ToggleKey::fillLayout is the only place that decides this, and
    /// it is public there as SwitchKey's is in the US keyboard test, so
    /// asking it is how these cases see what the user would see.
    bool drawnAsOn(VirtualKeyboard &vk, VirtualKey *key) {
        auto *toggle = dynamic_cast<ToggleKey *>(key);
        FCITX_ASSERT(toggle);
        GObjectUniquePtr<PangoLayout> layout(pango_layout_new(pango.get()));
        // PangoAttrList is not a GObject: it must be released with
        // pango_attr_list_unref, not g_object_unref.
        fcitx::UniqueCPtr<PangoAttrList, pango_attr_list_unref> attrs(
            pango_attr_list_new());
        FCITX_ASSERT(layout && attrs);
        toggle->fillLayout(&vk, layout.get(), attrs.get());
        // The two colours ToggleKey::fillLayout chooses between. The filter
        // callback is given the list's own attributes; the ones it selects are
        // moved to the list the filter returns, which this releases.
        ColourProbe probe;
        probe.on.reset(pango_attr_foreground_new(
            channelValue(0.2), channelValue(0.7), channelValue(0.6)));
        probe.off.reset(pango_attr_foreground_new(
            channelValue(0.8), channelValue(0.8), channelValue(0.8)));
        FCITX_ASSERT(probe.on && probe.off);
        fcitx::UniqueCPtr<PangoAttrList, pango_attr_list_unref> selected(
            pango_attr_list_filter(attrs.get(), selectForeground, &probe));
        // Exactly one colour, and it is one of the two: a key that drew
        // nothing, or in another colour, is not a state this test can read.
        FCITX_ASSERT(probe.foregrounds == 1);
        FCITX_ASSERT(probe.onMatches + probe.offMatches == 1);
        return probe.onMatches == 1;
    }
    KeyboardTestEnvironment environment; // Outlives Core and its cached paths.
    Observations observations;
    TestFactory factory;
    StaticAddonRegistry registry;
    std::unique_ptr<Instance> instance;
    std::vector<std::unique_ptr<SpyAction>> spies_;
    std::vector<std::unique_ptr<ModeSpyAction>> mozcSpies_;
    std::vector<std::unique_ptr<ModeSpyAction>> retiredSpies_;
    std::unique_ptr<TestContext> context;
    std::unique_ptr<TestContext> second;
    std::unique_ptr<HandlerTableEntry<EventHandler>> uiWatcher_;
    GObjectUniquePtr<PangoContext> pango;
};

/// The keys this keyboard must not offer: the mode and toggle switches of
/// the keyboards that do have input-method state to switch.
bool hasModeSwitchKey(VirtualKeyboard &vk) {
    for (const auto &key : vk.keys()) {
        if (dynamic_cast<SwitchKey *>(key.get())) return true;
        if (dynamic_cast<ToggleKey *>(key.get()) && !dynamic_cast<ShiftToggleKey *>(key.get()))
            return true;
    }
    return false;
}

} // namespace

int main() {
    Fixture fixture;
    int cases = 0;
    const auto test = [&](const char *name, auto body) {
        fixture.observations.clear();
        fixture.observations.consume = false;
        // Each case starts as the Mozc add-on starts: its actions are not
        // registered until a case loads them, and the engine's composition
        // mode is the initial one.
        fixture.removeMozcModeActions();
        fixture.observations.mozcMode = "fcitx_mozc_hiragana";
        fixture.select("Mozc");
        fixture.instance->setCurrentInputMethod("mozc");
        body();
        ++cases;
        std::cout << "case " << name << " ok" << std::endl;
    };

    // 1. The "mozc" item selects MozcKeyboard and the IM selection follows.
    test("select", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        FCITX_ASSERT(!vk->keys().empty());
        FCITX_ASSERT(vk->i18nKeyboard()->languageCode() == "ja");
        FCITX_ASSERT(std::string(vk->i18nKeyboard()->label()) == "JP");
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
    });

    // 2. syncState() keeps mozc: a keyboard-us selection is corrected back,
    // and an already-correct state neither changes the IM nor rebuilds keys.
    test("sync-keeps-mozc", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        const auto *keyboard = vk->i18nKeyboard();
        fixture.instance->setCurrentInputMethod("keyboard-us");
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
        FCITX_ASSERT(vk->i18nKeyboard() == keyboard);
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        const auto count = vk->keys().size();
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
        FCITX_ASSERT(vk->keys().size() == count);
    });

    // 3. No Anthy action is queried or activated, even though every Anthy
    // action name is registered and would answer.
    test("no-anthy-action", [&]() {
        fixture.observations.consume = true;
        auto vk = fixture.keyboard(fixture.context.get());
        for (int i = 0; i < 3; i++) {
            FCITX_ASSERT(!vk->syncState());
        }
        fixture.click(*vk, fixture.byLabel(*vk, "q"));
        fixture.click(*vk, fixture.byLabel(*vk, "a"));
        fixture.click(*vk, fixture.byType<SpaceKey>(*vk));
        fixture.click(*vk, fixture.byLabel(*vk, "Enter"));
        fixture.click(*vk, fixture.byLabel(*vk, "Back"));
        fixture.click(*vk, fixture.byLabel(*vk, "\u3001"));
        FCITX_ASSERT(fixture.observations.actionQueries.empty());
        FCITX_ASSERT(fixture.observations.actionActivations.empty());
    });

    // 4. Label and delivered key agree. The mark keys reach the engine as a
    // key event through Core's VirtualKeyboardEvent fallback, so Mozc can
    // turn "," into "、" itself.
    test("key-delivery", [&]() {
        fixture.observations.consume = true;
        auto vk = fixture.keyboard(fixture.context.get());
        const std::vector<std::pair<std::string, std::string>> expected = {
            {"q", "q"}, {"m", "m"}, {"Enter", "Return"}, {"Back", "BackSpace"},
            {"\u3001", "comma"}, {"\u3002", "period"}, {"\uFF01", "exclam"},
            {"\uFF1F", "question"}, {"\u30FC", "minus"},
        };
        for (const auto &[label, keyName] : expected) {
            fixture.observations.clear();
            fixture.click(*vk, fixture.byLabel(*vk, label));
            const std::vector<std::string> want = {keyName + ":press", keyName + ":release"};
            FCITX_ASSERT(fixture.observations.engineKeys == want);
            // Consumed by the IM: no UI-side commit and no forward.
            FCITX_ASSERT(fixture.observations.commits.empty());
            FCITX_ASSERT(fixture.observations.forwards.empty());
        }
        fixture.observations.clear();
        fixture.click(*vk, fixture.byType<SpaceKey>(*vk));
        const std::vector<std::string> want = {"space:press", "space:release"};
        FCITX_ASSERT(fixture.observations.engineKeys == want);
        FCITX_ASSERT(fixture.observations.commits.empty());
        FCITX_ASSERT(fixture.observations.forwards.empty());
    });

    // 5. An unconsumed mark key still reaches the application: Core's
    // engine fallback commits the label, and the UI adds nothing.
    test("mark-label-fallback", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        const std::vector<std::pair<std::string, std::string>> expected = {
            {"\u3001", "comma"}, {"\u3002", "period"},
        };
        for (const auto &[label, keyName] : expected) {
            fixture.observations.clear();
            fixture.click(*vk, fixture.byLabel(*vk, label));
            const std::vector<std::string> keys = {keyName + ":press", keyName + ":release"};
            FCITX_ASSERT(fixture.observations.engineKeys == keys);
            FCITX_ASSERT(fixture.observations.commits == std::vector<std::string>{label});
            FCITX_ASSERT(fixture.observations.forwards.empty());
        }
    });

    // 6. Shift changes both the label and the delivered key. A letter the IM
    // does not consume follows the ordinary Shift-only text commit; an
    // unshifted letter is forwarded instead.
    test("shift-and-forward", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        fixture.click(*vk, fixture.byLabel(*vk, "\u21E7"));
        FCITX_ASSERT(vk->isShiftOn());
        auto *upper = fixture.byLabel(*vk, "Q");
        FCITX_ASSERT(std::string(upper->label(vk.get())) == "Q");
        fixture.observations.clear();
        fixture.click(*vk, upper);
        // The Shift press and release that wrap the key are part of the
        // existing delivery of every shifted key. Core's KeyEvent normalizes
        // a letter, so the shifted letter arrives as its uppercase keysym
        // without a Shift state: the label and the key still agree.
        const std::vector<std::string> want = {
            "Shift+Shift_R:press", "Q:press", "Shift+Shift_R:release",
            "Shift+Shift_R:press", "Q:release", "Shift+Shift_R:release",
        };
        FCITX_ASSERT(fixture.observations.engineKeys == want);
        FCITX_ASSERT(fixture.observations.commits == std::vector<std::string>{"Q"});
        FCITX_ASSERT(fixture.observations.forwards.empty());
        fixture.click(*vk, fixture.byLabel(*vk, "\u21E7"));
        FCITX_ASSERT(!vk->isShiftOn());

        fixture.observations.clear();
        fixture.click(*vk, fixture.byLabel(*vk, "q"));
        FCITX_ASSERT(fixture.observations.engineKeys ==
                     std::vector<std::string>{"q:press", "q:release"});
        FCITX_ASSERT(fixture.observations.forwards ==
                     std::vector<std::string>{"q", "q"});
        FCITX_ASSERT(fixture.observations.commits.empty());
    });

    // 7. The unimplemented Mozc modes are absent, not shown as inert keys.
    test("no-mode-switch-keys", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(!hasModeSwitchKey(*vk));
        FCITX_ASSERT(std::count_if(vk->keys().begin(), vk->keys().end(),
                                   [](const auto &key) {
                                       return dynamic_cast<LanguageSwitchKey *>(key.get());
                                   }) == 1);
    });

    // 8. The Anthy ja.json is not adopted for the Mozc keyboard: the same
    // built-in array is used with the standard file present.
    test("anthy-layout-not-reused", [&]() {
        fixture.installAnthyLayout();
        auto without = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(without->i18nKeyboard()->type() == KeyboardType::Mozc);
        const auto count = without->keys().size();
        FCITX_ASSERT(std::string(without->keys()[0]->label(without.get())) == "q");
        FCITX_ASSERT(!hasModeSwitchKey(*without));
        auto other = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(other->keys().size() == count);
        FCITX_ASSERT(std::string(other->keys()[0]->label(other.get())) == "q");
    });

    // 9. Another language group and back: the Mozc keyboard is restored and
    // keeps selecting mozc.
    test("language-round-trip", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        vk->switchLanguage();
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Us);
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "keyboard-us");
        vk->switchLanguage();
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
    });

    // 10. A new input context and a focus cycle keep the Mozc selection.
    test("context-and-focus", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        fixture.context->focusOut();
        FCITX_ASSERT(!vk->syncState());
        fixture.second->focusIn();
        vk->setInputContext(fixture.second.get());
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
        fixture.observations.clear();
        fixture.observations.consume = true;
        fixture.context->focusIn();
        vk->setInputContext(fixture.context.get());
        fixture.click(*vk, fixture.byLabel(*vk, "a"));
        FCITX_ASSERT(fixture.observations.engineKeys ==
                     std::vector<std::string>{"a:press", "a:release"});
    });

    // 11. The array is four rows of the same width, and the last row does not
    // end with a line break: VirtualKeyboard::size() would add a fifth, empty
    // row and the window would be one key height too tall.
    test("layout-grid", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        std::vector<unsigned int> rows;
        unsigned int row = 0;
        bool trailingBreak = false;
        for (const auto &key : vk->keys()) {
            row += static_cast<unsigned int>(key->width());
            if (key->newLine()) {
                rows.push_back(row);
                row = 0;
                trailingBreak = true;
            } else {
                trailingBreak = false;
            }
        }
        FCITX_ASSERT(rows == std::vector<unsigned int>{660, 660, 660});
        FCITX_ASSERT(row == 660);
        FCITX_ASSERT(!trailingBreak);
        FCITX_ASSERT(vk->size() == std::make_pair(660u, 200u));
    });

    // 12. With the Mozc mode actions registered, the keyboard shows the five
    // typing modes as its top row: the panel keeps the position it had when it
    // was first mapped and grows downwards as candidates appear, so a mode the
    // user has to reach stays on the screen. The row keeps the width of the
    // other rows.
    test("mode-row", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get());
        // The keyboard object is built before its actions can be asked about,
        // exactly as in the real flow. InputWindow::update() synchronises
        // before every paint, and that is where the row is built.
        FCITX_ASSERT(!vk->syncState());
        const auto row = fixture.modeRow(*vk);
        FCITX_ASSERT(row.size() == mozcModeLabels.size());
        std::vector<std::string> labels;
        std::vector<unsigned int> widths;
        for (auto *key : row) {
            labels.push_back(key->label(vk.get()));
            widths.push_back(static_cast<unsigned int>(key->width()));
        }
        FCITX_ASSERT(labels == mozcModeLabels);
        // The two six-character labels get the wider keys (2.5 units), the
        // four-character labels 2.0 units: 11 units in all, the width of the
        // other rows.
        FCITX_ASSERT(widths ==
                     std::vector<unsigned int>{120, 150, 150, 120, 120});
        std::vector<unsigned int> rows;
        unsigned int rowWidth = 0;
        bool trailingBreak = false;
        for (const auto &key : vk->keys()) {
            rowWidth += static_cast<unsigned int>(key->width());
            if (key->newLine()) {
                rows.push_back(rowWidth);
                rowWidth = 0;
                trailingBreak = true;
            } else {
                trailingBreak = false;
            }
        }
        FCITX_ASSERT(rows == std::vector<unsigned int>{660, 660, 660, 660});
        FCITX_ASSERT(rowWidth == 660);
        FCITX_ASSERT(!trailingBreak);
        FCITX_ASSERT(vk->size() == std::make_pair(660u, 250u));
        // No other switch or toggle key is added. "mozc-mode-direct" is
        // registered but not offered: it is the state of a context that is not
        // using an input method at all, and this keyboard could not leave it
        // again by typing.
        FCITX_ASSERT(std::count_if(vk->keys().begin(), vk->keys().end(),
                                   [](const auto &key) {
                                       return dynamic_cast<SwitchKey *>(key.get());
                                   }) == 0);
        auto toggles = std::count_if(vk->keys().begin(), vk->keys().end(),
                                     [](const auto &key) {
                                         return dynamic_cast<ToggleKey *>(key.get());
                                     });
        // The five modes and the Shift key, and nothing else.
        FCITX_ASSERT(toggles ==
                     static_cast<decltype(toggles)>(mozcModeLabels.size()) + 1);
    });

    // 13. The row shows the mode the actions report, and asks for the context
    // that is being shown: the keyboard keeps no copy of the mode.
    test("mode-row-state", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(!vk->syncState());
        const auto row = fixture.modeRow(*vk);
        FCITX_ASSERT(row.size() == mozcModeLabels.size());
        const auto expectOnly = [&](const std::string &label) {
            for (size_t i = 0; i < row.size(); i++) {
                FCITX_ASSERT(fixture.drawnAsOn(*vk, row[i]) ==
                             (mozcModeLabels[i] == label));
            }
        };
        expectOnly("ひらがな");
        for (const auto *context : fixture.observations.modeStateQueries) {
            FCITX_ASSERT(context == fixture.context.get());
        }
        // A change made by the engine itself, as a physical key makes it, is
        // reported to the actions and the row follows without a click. Mozc
        // reports it to the status area only, which the Wayland UI ignores, so
        // the keyboard has to ask for the repaint.
        fixture.observations.clear();
        fixture.setMozcMode("fcitx_mozc_katakana_half", fixture.context.get());
        expectOnly("半角カタカナ");
        FCITX_ASSERT(std::find(fixture.observations.panelUpdates.begin(),
                               fixture.observations.panelUpdates.end(),
                               fixture.context.get()) !=
                     fixture.observations.panelUpdates.end());
        // The alpha modes are the pair whose registration names are swapped
        // with their modes in the add-on: the row must follow the mode the
        // actions report, not the names they were registered under.
        fixture.setMozcMode("fcitx_mozc_alpha_half", fixture.context.get());
        expectOnly("半角英数");
        fixture.setMozcMode("fcitx_mozc_alpha_full", fixture.context.get());
        expectOnly("全角英数");
    });

    // 14. One click asks the engine to change the mode exactly once, for the
    // context being shown, and the row shows the new mode. The keys do not
    // move: the same key events are sent in every mode and Mozc interprets
    // them itself.
    test("mode-click", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(!vk->syncState());
        const auto count = vk->keys().size();
        auto *key = fixture.byLabel(*vk, "全角カタカナ");
        fixture.observations.clear();
        fixture.click(*vk, key);
        FCITX_ASSERT(fixture.observations.actionActivations ==
                     std::vector<std::string>{"mozc-mode-katakana_full"});
        FCITX_ASSERT(fixture.observations.modeActivations ==
                     std::vector<InputContext *>{fixture.context.get()});
        FCITX_ASSERT(fixture.observations.mozcMode ==
                     "fcitx_mozc_katakana_full");
        FCITX_ASSERT(!fixture.observations.panelUpdates.empty());
        const auto row = fixture.modeRow(*vk);
        for (size_t i = 0; i < row.size(); i++) {
            FCITX_ASSERT(fixture.drawnAsOn(*vk, row[i]) ==
                         (mozcModeLabels[i] == "全角カタカナ"));
        }
        FCITX_ASSERT(vk->keys().size() == count);
        // The row order does not change with the mode: the keys stay where the
        // user reached for them.
        FCITX_ASSERT(std::string(vk->keys()[0]->label(vk.get())) == "ひらがな");
        // The half-width alphanumeric key must reach the action that sends
        // half ASCII even though the add-on registers that action under the
        // full-width name, and the row must then show half-width alphanumeric.
        fixture.observations.clear();
        fixture.click(*vk, fixture.byLabel(*vk, "半角英数"));
        FCITX_ASSERT(fixture.observations.actionActivations ==
                     std::vector<std::string>{"mozc-mode-alpha_full"});
        FCITX_ASSERT(fixture.observations.mozcMode == "fcitx_mozc_alpha_half");
        for (size_t i = 0; i < row.size(); i++) {
            FCITX_ASSERT(fixture.drawnAsOn(*vk, row[i]) ==
                         (mozcModeLabels[i] == "半角英数"));
        }
        fixture.observations.clear();
        fixture.observations.consume = true;
        fixture.click(*vk, fixture.byLabel(*vk, "a"));
        FCITX_ASSERT(fixture.observations.engineKeys ==
                     std::vector<std::string>{"a:press", "a:release"});
    });

    // 15. A mode change reported for another input context does not repaint
    // this keyboard: only the context whose panel is being drawn can be.
    test("mode-other-context", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(!vk->syncState());
        fixture.observations.clear();
        fixture.setMozcMode("fcitx_mozc_alpha_full", fixture.second.get());
        FCITX_ASSERT(fixture.observations.panelUpdates.empty());
        // The state of the shown keyboard is still read for its own context.
        const auto row = fixture.modeRow(*vk);
        FCITX_ASSERT(row.size() == mozcModeLabels.size());
        fixture.drawnAsOn(*vk, row[0]);
        for (const auto *context : fixture.observations.modeStateQueries) {
            FCITX_ASSERT(context == fixture.context.get());
        }
    });

    // 16. A context that another input method serves, or that cannot be used
    // for input at all, shows no mode and changes none: the Mozc actions are
    // global, but their state is not the state of that context.
    test("mode-other-input-method", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(!vk->syncState());
        const auto row = fixture.modeRow(*vk);
        FCITX_ASSERT(row.size() == mozcModeLabels.size());
        FCITX_ASSERT(fixture.drawnAsOn(*vk, row[0]));
        // An input method that is not Mozc: the actions are still there, and
        // none of their state belongs to this context.
        fixture.instance->setCurrentInputMethod("keyboard-us");
        for (auto *key : row) {
            FCITX_ASSERT(!fixture.drawnAsOn(*vk, key));
        }
        fixture.observations.clear();
        fixture.click(*vk, row[1]);
        FCITX_ASSERT(fixture.observations.actionActivations.empty());
        FCITX_ASSERT(fixture.observations.modeActivations.empty());
        FCITX_ASSERT(fixture.observations.panelUpdates.empty());
        // A context that cannot be used for input is the same case.
        fixture.instance->setCurrentInputMethod("mozc");
        FCITX_ASSERT(fixture.drawnAsOn(*vk, row[0]));
        const auto flags = fixture.context->capabilityFlags();
        fixture.context->setCapabilityFlags(flags | fcitx::CapabilityFlag::Disable);
        for (auto *key : row) {
            FCITX_ASSERT(!fixture.drawnAsOn(*vk, key));
        }
        fixture.observations.clear();
        fixture.click(*vk, row[0]);
        FCITX_ASSERT(fixture.observations.actionActivations.empty());
        fixture.context->setCapabilityFlags(flags);
    });

    // 17. The row follows the actions: without them there is no row, and when
    // the add-on is loaded again and registers new ones, the same keyboard
    // builds the row again and observes those new objects.
    test("mode-row-follows-actions", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.modeRow(*vk).size() == mozcModeLabels.size());
        auto *first = fixture.modeAction("mozc-mode-hiragana");
        FCITX_ASSERT(first);
        fixture.removeMozcModeActions();
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.modeRow(*vk).empty());
        FCITX_ASSERT(std::string(vk->keys()[0]->label(vk.get())) == "q");
        FCITX_ASSERT(vk->size() == std::make_pair(660u, 200u));
        fixture.addMozcModeActions();
        // A loaded add-on registers new objects, not the removed ones.
        FCITX_ASSERT(fixture.modeAction("mozc-mode-hiragana") != first);
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.modeRow(*vk).size() == mozcModeLabels.size());
        // Those new objects are the ones being observed.
        fixture.observations.clear();
        fixture.setMozcMode("fcitx_mozc_alpha_half", fixture.context.get());
        FCITX_ASSERT(!fixture.observations.panelUpdates.empty());
    });

    // 18. The row identifies a mode by what its action reports, not by the
    // name it is registered under: with an add-on that pairs each name with
    // its own mode, the same clicks and the same state must result.
    test("mode-row-matching-names", [&]() {
        fixture.addMozcModeActions(matchingModeActions);
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(!vk->syncState());
        const auto row = fixture.modeRow(*vk);
        FCITX_ASSERT(row.size() == mozcModeLabels.size());
        fixture.observations.clear();
        fixture.click(*vk, fixture.byLabel(*vk, "半角英数"));
        FCITX_ASSERT(fixture.observations.actionActivations ==
                     std::vector<std::string>{"mozc-mode-alpha_half"});
        FCITX_ASSERT(fixture.observations.mozcMode == "fcitx_mozc_alpha_half");
        for (size_t i = 0; i < row.size(); i++) {
            FCITX_ASSERT(fixture.drawnAsOn(*vk, row[i]) ==
                         (mozcModeLabels[i] == "半角英数"));
        }
    });

    // 19. Actions that report no mode are not a state to show: the keyboard
    // must build no row rather than keys that can neither read nor change
    // one.
    test("mode-row-needs-modes", [&]() {
        fixture.addMozcModeActions(namelessModeActions);
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.modeRow(*vk).empty());
        FCITX_ASSERT(std::string(vk->keys()[0]->label(vk.get())) == "q");
        FCITX_ASSERT(vk->size() == std::make_pair(660u, 200u));
    });

    std::cout << cases << " cases passed" << std::endl;
    return 0;
}
