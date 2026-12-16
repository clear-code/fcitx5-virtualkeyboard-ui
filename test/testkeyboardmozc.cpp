/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Headless tests with a recording engine, not the real Mozc add-on.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeygeneral.h"
#include "virtualkeyboardanthy.h"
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

// Reproduce the swapped alpha-mode names in the tested Mozc version.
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

// Also accept an upstream version with corrected registration names.
const std::vector<ModeActionSpec> matchingModeActions = {
    {"mozc-mode-direct", "fcitx_mozc_direct"},
    {"mozc-mode-hiragana", "fcitx_mozc_hiragana"},
    {"mozc-mode-katakana_full", "fcitx_mozc_katakana_full"},
    {"mozc-mode-alpha_half", "fcitx_mozc_alpha_half"},
    {"mozc-mode-alpha_full", "fcitx_mozc_alpha_full"},
    {"mozc-mode-katakana_half", "fcitx_mozc_katakana_half"},
};

// Registered names alone must not enable the mode controls.
const std::vector<ModeActionSpec> namelessModeActions = {
    {"mozc-mode-direct", ""},   {"mozc-mode-hiragana", ""},
    {"mozc-mode-katakana_full", ""}, {"mozc-mode-alpha_half", ""},
    {"mozc-mode-alpha_full", ""},    {"mozc-mode-katakana_half", ""},
};

const std::vector<std::string> mozcModeLabels = {
    "あ", "ア", "ｱ", "半角英数", "全角英数",
};

guint16 channelValue(double value) {
    return static_cast<guint16>(value * std::numeric_limits<uint16_t>::max());
}

// Probe Pango colours without rendering pixels; own only the references.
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
        probe->onMatches += pango_attribute_equal(attribute, probe->on.get());
        probe->offMatches += pango_attribute_equal(attribute, probe->off.get());
        // The caller owns the returned list of selected attributes.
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
    std::vector<InputContext *> modeActivations;
    std::vector<InputContext *> modeStateQueries;
    std::string mozcMode = "fcitx_mozc_hiragana";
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
        // Consume handled keys to distinguish IM handling from UI fallbacks.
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
        // Catch accidental Anthy action use even when those actions exist.
        for (const auto &name : anthyActionNames) {
            auto action = std::make_unique<SpyAction>(observations, name);
            FCITX_ASSERT(action->registerAction(name, &instance->userInterfaceManager()));
            spies_.push_back(std::move(action));
        }
        context = std::make_unique<TestContext>(instance->inputContextManager(), observations);
        second = std::make_unique<TestContext>(instance->inputContextManager(), observations);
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
    // Retain removed objects so replacement actions cannot reuse their addresses.
    void removeMozcModeActions() {
        for (auto &action : mozcSpies_) {
            instance->userInterfaceManager().unregisterAction(action.get());
            retiredSpies_.push_back(std::move(action));
        }
        mozcSpies_.clear();
        observations.engineModeChanged = nullptr;
    }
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
    std::unique_ptr<VirtualKeyboard> keyboard(InputContext *which, bool settings = false) {
        auto result = std::make_unique<VirtualKeyboard>(instance.get(), pango.get());
        result->setInputContext(which);
        if (settings) {
            result->i18nKeyboard<MozcKeyboard>()->switchNumpadMode();
        }
        return result;
    }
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
    // Isolate the target key for clicks at (10, 10).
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
    std::vector<MozcModeKey *> modeRow(VirtualKeyboard &vk) {
        std::vector<MozcModeKey *> row;
        for (auto &key : vk.keys()) {
            auto *mode = dynamic_cast<MozcModeKey *>(key.get());
            if (!mode) {
                continue;
            }
            row.push_back(mode);
        }
        return row;
    }
    // Check the production ToggleKey colour selection without pixel rendering.
    bool drawnAsOn(VirtualKeyboard &vk, VirtualKey *key) {
        auto *toggle = dynamic_cast<ToggleKey *>(key);
        FCITX_ASSERT(toggle);
        GObjectUniquePtr<PangoLayout> layout(pango_layout_new(pango.get()));
        fcitx::UniqueCPtr<PangoAttrList, pango_attr_list_unref> attrs(
            pango_attr_list_new());
        FCITX_ASSERT(layout && attrs);
        toggle->fillLayout(&vk, layout.get(), attrs.get());
        ColourProbe probe;
        probe.on.reset(pango_attr_foreground_new(
            channelValue(0.2), channelValue(0.7), channelValue(0.6)));
        probe.off.reset(pango_attr_foreground_new(
            channelValue(0.8), channelValue(0.8), channelValue(0.8)));
        FCITX_ASSERT(probe.on && probe.off);
        fcitx::UniqueCPtr<PangoAttrList, pango_attr_list_unref> selected(
            pango_attr_list_filter(attrs.get(), selectForeground, &probe));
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

bool hasForeignModeKey(VirtualKeyboard &vk) {
    for (const auto &key : vk.keys()) {
        if (dynamic_cast<SwitchKey *>(key.get()) &&
            !dynamic_cast<MozcModeSwitchKey *>(key.get()) &&
            !dynamic_cast<MozcNumpadModeSwitchKey *>(key.get())) return true;
        if (dynamic_cast<ToggleKey *>(key.get()) &&
            !dynamic_cast<ShiftToggleKey *>(key.get()) &&
            !dynamic_cast<MozcZenkakuHankakuKey *>(key.get()) &&
            !dynamic_cast<MozcModeKey *>(key.get()))
            return true;
    }
    return false;
}

template <typename T>
std::pair<unsigned int, unsigned int> keyPosition(I18nKeyboard &keyboard) {
    unsigned int x = 0, y = 0;
    for (const auto &key : keyboard.keys()) {
        if (dynamic_cast<T *>(key.get())) {
            return {x, y};
        }
        x += key->width();
        if (key->newLine()) {
            x = 0;
            y += key->height();
        }
    }
    FCITX_ASSERT(false);
    return {};
}

} // namespace

int main() {
    Fixture fixture;
    int cases = 0;
    const auto test = [&](const char *name, auto body) {
        fixture.observations.clear();
        fixture.observations.consume = false;
        fixture.removeMozcModeActions();
        fixture.observations.mozcMode = "fcitx_mozc_hiragana";
        fixture.select("Mozc");
        fixture.instance->setCurrentInputMethod("mozc");
        body();
        ++cases;
        std::cout << "case " << name << " ok" << std::endl;
    };

    test("select", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(vk->i18nKeyboard()->type() == KeyboardType::Mozc);
        FCITX_ASSERT(!vk->keys().empty());
        FCITX_ASSERT(vk->i18nKeyboard()->languageCode() == "ja");
        FCITX_ASSERT(std::string(vk->i18nKeyboard()->label()) == "JP");
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "mozc");
    });

    // Correct IM drift without replacing the keyboard or rebuilding its keys.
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

    // Mark keys must reach Mozc as key events, not as committed labels.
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

    test("shift-and-forward", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        fixture.click(*vk, fixture.byLabel(*vk, "\u21E7"));
        FCITX_ASSERT(vk->isShiftOn());
        auto *upper = fixture.byLabel(*vk, "Q");
        FCITX_ASSERT(std::string(upper->label(vk.get())) == "Q");
        fixture.observations.clear();
        fixture.click(*vk, upper);
        // Core normalizes Shift+q to Q; preserve the surrounding Shift events.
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

    test("layout-controls", [&]() {
        auto vk = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(!hasForeignModeKey(*vk));
        FCITX_ASSERT(fixture.byType<MozcModeSwitchKey>(*vk));
        FCITX_ASSERT(fixture.byType<MozcNumpadModeSwitchKey>(*vk));
        FCITX_ASSERT(std::count_if(vk->keys().begin(), vk->keys().end(),
                                   [](const auto &key) {
                                       return dynamic_cast<LanguageSwitchKey *>(key.get());
                                   }) == 1);
    });

    test("anthy-layout-not-reused", [&]() {
        fixture.installAnthyLayout();
        auto without = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(without->i18nKeyboard()->type() == KeyboardType::Mozc);
        const auto count = without->keys().size();
        FCITX_ASSERT(std::string(without->keys()[0]->label(without.get())) == "q");
        FCITX_ASSERT(!hasForeignModeKey(*without));
        auto other = fixture.keyboard(fixture.context.get());
        FCITX_ASSERT(other->keys().size() == count);
        FCITX_ASSERT(std::string(other->keys()[0]->label(other.get())) == "q");
    });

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

    // A trailing break must not add an empty row.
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
        FCITX_ASSERT(rows == std::vector<unsigned int>{870, 870, 870});
        FCITX_ASSERT(row == 870);
        FCITX_ASSERT(!trailingBreak);
        FCITX_ASSERT(vk->size() == std::make_pair(870u, 200u));
    });

    test("mode-row", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get(), true);
        // Synchronize action availability before reading the mode controls.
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
        FCITX_ASSERT(widths ==
                     std::vector<unsigned int>{60, 60, 60, 90, 90});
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
        FCITX_ASSERT(rows == std::vector<unsigned int>{870, 870, 870});
        FCITX_ASSERT(rowWidth == 870);
        FCITX_ASSERT(!trailingBreak);
        FCITX_ASSERT(vk->size() == std::make_pair(870u, 200u));
        // Omit Direct and unsupported switches.
        FCITX_ASSERT(std::count_if(vk->keys().begin(), vk->keys().end(),
                                   [](const auto &key) {
                                       return dynamic_cast<SwitchKey *>(key.get());
                                   }) == 2);
        auto toggles = std::count_if(vk->keys().begin(), vk->keys().end(),
                                     [](const auto &key) {
                                         return dynamic_cast<ToggleKey *>(key.get());
                                     });
        FCITX_ASSERT(toggles ==
                     static_cast<decltype(toggles)>(mozcModeLabels.size()) + 2);
    });

    test("mode-row-state", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get(), true);
        FCITX_ASSERT(!vk->syncState());
        const auto row = fixture.modeRow(*vk);
        FCITX_ASSERT(row.size() == mozcModeLabels.size());
        const auto expectOnly = [&](const std::string &label) {
            for (size_t i = 0; i < row.size(); i++) {
                FCITX_ASSERT(fixture.drawnAsOn(*vk, row[i]) ==
                             (mozcModeLabels[i] == label));
            }
        };
        expectOnly("あ");
        for (const auto *context : fixture.observations.modeStateQueries) {
            FCITX_ASSERT(context == fixture.context.get());
        }
        // An external mode change must repaint without a click.
        fixture.observations.clear();
        fixture.setMozcMode("fcitx_mozc_katakana_half", fixture.context.get());
        expectOnly("ｱ");
        FCITX_ASSERT(std::find(fixture.observations.panelUpdates.begin(),
                               fixture.observations.panelUpdates.end(),
                               fixture.context.get()) !=
                     fixture.observations.panelUpdates.end());
        fixture.setMozcMode("fcitx_mozc_alpha_half", fixture.context.get());
        expectOnly("半角英数");
        fixture.setMozcMode("fcitx_mozc_alpha_full", fixture.context.get());
        expectOnly("全角英数");
    });

    test("mode-click", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get(), true);
        FCITX_ASSERT(!vk->syncState());
        const auto count = vk->keys().size();
        auto *key = fixture.byLabel(*vk, "ア");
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
                         (mozcModeLabels[i] == "ア"));
        }
        FCITX_ASSERT(vk->keys().size() == count);
        FCITX_ASSERT(std::string(vk->keys()[0]->label(vk.get())) == "q");
        // Follow the mode even when its registration name says full-width.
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

    test("mode-other-context", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get(), true);
        FCITX_ASSERT(!vk->syncState());
        fixture.observations.clear();
        fixture.setMozcMode("fcitx_mozc_alpha_full", fixture.second.get());
        FCITX_ASSERT(fixture.observations.panelUpdates.empty());
        const auto row = fixture.modeRow(*vk);
        FCITX_ASSERT(row.size() == mozcModeLabels.size());
        fixture.drawnAsOn(*vk, row[0]);
        for (const auto *context : fixture.observations.modeStateQueries) {
            FCITX_ASSERT(context == fixture.context.get());
        }
    });

    test("mode-other-input-method", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get(), true);
        FCITX_ASSERT(!vk->syncState());
        const auto row = fixture.modeRow(*vk);
        FCITX_ASSERT(row.size() == mozcModeLabels.size());
        FCITX_ASSERT(fixture.drawnAsOn(*vk, row[0]));
        fixture.instance->setCurrentInputMethod("keyboard-us");
        for (auto *key : row) {
            FCITX_ASSERT(!fixture.drawnAsOn(*vk, key));
        }
        fixture.observations.clear();
        fixture.click(*vk, row[1]);
        FCITX_ASSERT(fixture.observations.actionActivations.empty());
        FCITX_ASSERT(fixture.observations.modeActivations.empty());
        FCITX_ASSERT(fixture.observations.panelUpdates.empty());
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

    test("mode-row-follows-actions", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get(), true);
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.modeRow(*vk).size() == mozcModeLabels.size());
        auto *first = fixture.modeAction("mozc-mode-hiragana");
        FCITX_ASSERT(first);
        fixture.removeMozcModeActions();
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.modeRow(*vk).empty());
        FCITX_ASSERT(std::string(vk->keys()[0]->label(vk.get())) == "q");
        FCITX_ASSERT(vk->size() == std::make_pair(870u, 200u));
        fixture.addMozcModeActions();
        FCITX_ASSERT(fixture.modeAction("mozc-mode-hiragana") != first);
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.modeRow(*vk).size() == mozcModeLabels.size());
        fixture.observations.clear();
        fixture.setMozcMode("fcitx_mozc_alpha_half", fixture.context.get());
        FCITX_ASSERT(!fixture.observations.panelUpdates.empty());
    });

    test("mode-row-matching-names", [&]() {
        fixture.addMozcModeActions(matchingModeActions);
        auto vk = fixture.keyboard(fixture.context.get(), true);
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

    test("mode-row-needs-modes", [&]() {
        fixture.addMozcModeActions(namelessModeActions);
        auto vk = fixture.keyboard(fixture.context.get(), true);
        FCITX_ASSERT(!vk->syncState());
        FCITX_ASSERT(fixture.modeRow(*vk).empty());
        FCITX_ASSERT(std::string(vk->keys()[0]->label(vk.get())) == "q");
        FCITX_ASSERT(vk->size() == std::make_pair(870u, 200u));
    });

    test("anthy-layout-geometry", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get());
        vk->syncState();
        AnthyKeyboard anthy;
        anthy.updateKeys();
        const auto check = [&]() {
            auto &mozc = *vk->i18nKeyboard();
            FCITX_ASSERT(vk->size() == std::make_pair(870u, 200u));
            FCITX_ASSERT(keyPosition<BackSpaceKey>(mozc) == keyPosition<BackSpaceKey>(anthy));
            FCITX_ASSERT(keyPosition<EnterKey>(mozc) == keyPosition<EnterKey>(anthy));
            FCITX_ASSERT(keyPosition<SpaceKey>(mozc) == keyPosition<SpaceKey>(anthy));
            FCITX_ASSERT(keyPosition<ShiftToggleKey>(mozc) == keyPosition<ShiftToggleKey>(anthy));
            FCITX_ASSERT(keyPosition<LanguageSwitchKey>(mozc) == keyPosition<LanguageSwitchKey>(anthy));
            FCITX_ASSERT(keyPosition<UpKey>(mozc) == keyPosition<UpKey>(anthy));
            FCITX_ASSERT(keyPosition<DownKey>(mozc) == keyPosition<DownKey>(anthy));
            FCITX_ASSERT(keyPosition<LeftKey>(mozc) == keyPosition<LeftKey>(anthy));
            FCITX_ASSERT(keyPosition<RightKey>(mozc) == keyPosition<RightKey>(anthy));
            FCITX_ASSERT(keyPosition<UpKey>(mozc) == std::make_pair(540u, 100u));
            FCITX_ASSERT(keyPosition<DownKey>(mozc) == std::make_pair(540u, 150u));
        };
        check();
        fixture.click(*vk, fixture.byType<MozcModeSwitchKey>(*vk));
        check();
        fixture.click(*vk, fixture.byType<MozcNumpadModeSwitchKey>(*vk));
        check();
        fixture.click(*vk, fixture.byType<MozcModeSwitchKey>(*vk));
        check();
    });

    test("numpad-and-settings", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get());
        vk->syncState();
        FCITX_ASSERT(fixture.modeRow(*vk).empty());
        for (const auto *digit : {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"}) {
            auto *key = fixture.byLabel(*vk, digit);
            FCITX_ASSERT(dynamic_cast<NumberKey *>(key));
            fixture.observations.clear();
            fixture.observations.consume = true;
            fixture.click(*vk, key);
            FCITX_ASSERT(fixture.observations.engineKeys ==
                std::vector<std::string>{std::string(digit) + ":press", std::string(digit) + ":release"});
        }
        fixture.click(*vk, fixture.byLabel(*vk, "#S"));
        FCITX_ASSERT(fixture.modeRow(*vk).size() == 5);
        FCITX_ASSERT(fixture.byLabel(*vk, "あ")->width() == 60);
        FCITX_ASSERT(fixture.byLabel(*vk, "半角英数")->width() == 90);
        fixture.click(*vk, fixture.byLabel(*vk, "ア"));
        FCITX_ASSERT(fixture.observations.mozcMode == "fcitx_mozc_katakana_full");
        fixture.click(*vk, fixture.byLabel(*vk, "#S"));
        FCITX_ASSERT(fixture.modeRow(*vk).empty());
        FCITX_ASSERT(fixture.byLabel(*vk, "7"));
        FCITX_ASSERT(fixture.observations.mozcMode == "fcitx_mozc_katakana_full");
    });

    test("symbol-page-and-fullwidth-toggle", [&]() {
        fixture.addMozcModeActions();
        auto vk = fixture.keyboard(fixture.context.get());
        vk->syncState();
        auto *widthKey = fixture.byLabel(*vk, "全角");
        FCITX_ASSERT(fixture.drawnAsOn(*vk, widthKey));
        FCITX_ASSERT(widthKey->repeatCapability() != RepeatCapability::Repeatable);
        fixture.observations.clear();
        fixture.click(*vk, widthKey);
        FCITX_ASSERT(fixture.observations.mozcMode == "fcitx_mozc_alpha_half");
        FCITX_ASSERT(fixture.observations.actionActivations.size() == 1);
        FCITX_ASSERT(!fixture.drawnAsOn(*vk, widthKey));
        fixture.click(*vk, widthKey);
        FCITX_ASSERT(fixture.observations.mozcMode == "fcitx_mozc_hiragana");
        fixture.setMozcMode("fcitx_mozc_katakana_full", fixture.context.get());
        fixture.click(*vk, widthKey);
        FCITX_ASSERT(fixture.observations.mozcMode == "fcitx_mozc_alpha_half");
        fixture.click(*vk, fixture.byLabel(*vk, "#S"));
        fixture.click(*vk, fixture.byLabel(*vk, "全角"));
        FCITX_ASSERT(fixture.observations.mozcMode == "fcitx_mozc_katakana_full");
        fixture.click(*vk, fixture.byLabel(*vk, "A#"));
        FCITX_ASSERT(vk->i18nKeyboard<MozcKeyboard>()->mode() == MozcKeyboardMode::Mark);
        fixture.observations.clear();
        fixture.observations.consume = true;
        fixture.click(*vk, fixture.byLabel(*vk, "「"));
        FCITX_ASSERT(fixture.observations.engineKeys ==
            std::vector<std::string>{"bracketleft:press", "bracketleft:release"});
        FCITX_ASSERT(fixture.observations.commits.empty());
        fixture.click(*vk, fixture.byLabel(*vk, "A#"));
        FCITX_ASSERT(fixture.byLabel(*vk, "q"));
        FCITX_ASSERT(vk->size() == std::make_pair(870u, 200u));
    });

    std::cout << cases << " cases passed" << std::endl;
    return 0;
}
