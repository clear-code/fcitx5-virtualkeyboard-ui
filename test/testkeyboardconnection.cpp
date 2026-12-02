/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "testkeyboardenvironment.h"
#include "virtualkeyboardcustom.h"
#include "virtualkeyboardselection.h"
#include "virtualkeyboardanthy.h"
#include <fcitx/addonfactory.h>
#include <fcitx/addonloader.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx-utils/standardpath.h>
#include <algorithm>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;
namespace filesystem = std::filesystem;

namespace {
struct Observations {
    std::vector<std::string> activated;
    std::function<void(const std::string &)> hook;
};
class TestEngine : public InputMethodEngine {
public:
    explicit TestEngine(Observations &observations) : observations_(observations) {}
    void keyEvent(const InputMethodEntry &, KeyEvent &) override {}
    void activate(const InputMethodEntry &entry, InputContextEvent &) override {
        observations_.activated.push_back(entry.uniqueName());
        if (observations_.hook) observations_.hook(entry.uniqueName());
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
    explicit TestContext(InputContextManager &manager) : InputContext(manager) { created(); }
    ~TestContext() override { destroy(); }
    const char *frontend() const override { return "keyboard-connection-test"; }
    void commitStringImpl(const std::string &) override {}
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &) override {}
    void updatePreeditImpl() override {}
};

class Fixture {
public:
    Fixture() : factory(observations), registry{{"connection-test", &factory}} {
        const auto &paths = StandardPath::global();
        FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) == environment.data());
        paths.scanDirectories(StandardPath::Type::PkgData, [&](const std::string &path, bool) {
            FCITX_ASSERT(path.compare(0, environment.root.size() + 1, environment.root + "/") == 0);
            return true;
        });
        write(environment.data() + "/addon/connection-test.conf",
              "[Addon]\nName=Connection test\nType=StaticLibrary\nLibrary=connection-test\n"
              "Category=InputMethod\nOnDemand=True\n");
        for (const auto *name : {"keyboard-us", "vk-a", "vk-b", "pinyin", "anthy"}) {
            write(environment.data() + "/inputmethod/" + name + ".conf",
                  std::string("[InputMethod]\nName=") + name + "\nLangCode=en\nAddon=connection-test\n");
        }
        char program[] = "testkeyboardconnection";
        char disable[] = "--disable=all";
        char enable[] = "--enable=connection-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        FCITX_ASSERT(instance->inputMethodManager().entry("vk-a"));
        context = std::make_unique<TestContext>(instance->inputContextManager());
        pango.reset(pango_context_new());
        group("Group", {"keyboard-us", "vk-a", "vk-b"});
        group("Other", {"keyboard-us", "vk-a", "vk-b"});
        group("Unknown", {"vk-a", "vk-b"});
        group("Pinyin", {"keyboard-us", "pinyin"});
        group("Anthy", {"keyboard-us", "anthy"});
        select("Group");
        context->focusIn();
        instance->setCurrentInputMethod("keyboard-us");
        observations.activated.clear();
    }
    void write(const std::string &path, const std::string &text) {
        FCITX_ASSERT(path.compare(0, environment.root.size() + 1, environment.root + "/") == 0);
        filesystem::create_directories(filesystem::path(path).parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream.write(text.data(), text.size());
        stream.close();
        FCITX_ASSERT(stream.good());
    }
    std::string layout(const std::string &name = "one.json") {
        std::ifstream file(VIRTUALKEYBOARDUI_TEST_DIR "custom-minimal.json", std::ios::binary);
        FCITX_ASSERT(file.good());
        std::string contents{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        const auto path = environment.data() + "/virtualkeyboardui/" + name;
        write(path, contents);
        return path;
    }
    void config(const std::string &name, const std::string &path, const std::string &groupName = "Group") {
        write(configPath(), "[" + groupName + "]\nName=" + name + "\nLayout=" + path + "\n");
    }
    std::string configPath() const { return environment.data() + "/virtualkeyboardui/layouts.conf"; }
    void clearConfig() { filesystem::remove(configPath()); }
    void select(const std::string &name) { instance->inputMethodManager().setCurrentGroup(name); }
    void group(const std::string &name, std::initializer_list<const char *> names) {
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup(name);
        InputMethodGroup value(name);
        value.setDefaultLayout("us");
        for (const auto *item : names) value.inputMethodList().emplace_back(item);
        if (value.inputMethodList().size() > 1) value.setDefaultInputMethod(value.inputMethodList()[1].name());
        manager.setGroup(std::move(value));
    }
    std::unique_ptr<VirtualKeyboard> keyboard() {
        auto result = std::make_unique<VirtualKeyboard>(instance.get(), pango.get());
        result->setInputContext(context.get());
        return result;
    }
    void reset(const std::string &name = "Group") {
        observations.hook = {};
        clearConfig();
        select(name);
        instance->setCurrentInputMethod("keyboard-us");
        observations.activated.clear();
    }
    void drain() {
        auto exit = instance->eventLoop().addTimeEvent(CLOCK_MONOTONIC,
            now(CLOCK_MONOTONIC) + 20000, 0, [&](EventSourceTime *, uint64_t) {
                instance->eventLoop().exit();
                return false;
            });
        instance->eventLoop().exec();
    }
    KeyboardTestEnvironment environment; // Outlives Core and its cached paths.
    Observations observations;
    TestFactory factory;
    StaticAddonRegistry registry;
    std::unique_ptr<Instance> instance;
    std::unique_ptr<TestContext> context;
    GObjectUniquePtr<PangoContext> pango;
};
} // namespace

int main() {
    Fixture fixture;
    int cases = 0;
    const auto test = [&](auto body) {
        fixture.reset();
        body();
        fixture.observations.hook = {};
        ++cases;
    };
    const auto adopt = [&](VirtualKeyboard &keyboard, const std::string &name = "vk-a",
                           const std::string &group = "Group") {
        fixture.config(name, fixture.layout(), group);
        FCITX_ASSERT(keyboard.syncState());
        FCITX_ASSERT(keyboard.i18nKeyboard()->type() == KeyboardType::Custom);
    };
    test([&] {
        auto &manager = fixture.instance->inputMethodManager();
        RawConfig config;
        const auto path = fixture.layout();
        config.setValueByPath("Group/Name", "vk-a");
        config.setValueByPath("Group/Layout", path);
        auto evaluation = evaluateCurrentKeyboardSelection(config, StandardPath::global(), manager);
        auto *address = std::get<SelectionReplace>(evaluation.result.value()).keyboard.get();
        auto life = dynamic_cast<CustomKeyboard *>(address)->watch();
        KeyboardSelectionResult moved(std::move(evaluation.result));
        FCITX_ASSERT(std::holds_alternative<SelectionUnavailable>(evaluation.result.value()));
        auto replacement = moved.takeReplacement();
        FCITX_ASSERT(replacement && replacement->keyboard.get() == address);
        FCITX_ASSERT(std::get<LayoutCandidate>(replacement->identity).inputMethodName == "vk-a");
        FCITX_ASSERT(!moved.takeReplacement());
        FCITX_ASSERT(std::holds_alternative<SelectionUnavailable>(moved.value()));
        replacement.reset();
        FCITX_ASSERT(!life.get());
        auto reuse = evaluateCurrentKeyboardSelection(RawConfig(), StandardPath::global(), manager,
            KeyboardSelectionIdentity(BuiltinKeyboardIdentity{KeyboardType::Us}));
        FCITX_ASSERT(std::holds_alternative<SelectionReuse>(reuse.result.value()));
        FCITX_ASSERT(!reuse.result.takeReplacement());
        FCITX_ASSERT(std::holds_alternative<SelectionReuse>(reuse.result.value()));
    });
    test([&] {
        // With no addon metadata registered in this separate public manager,
        // Core's default fallback group contains keyboard-us but has no entry.
        AddonManager addons;
        InputMethodManager manager(&addons);
        manager.load();
        const auto &group = manager.currentGroup();
        FCITX_ASSERT(!manager.entry("keyboard-us"));
        FCITX_ASSERT(std::any_of(group.inputMethodList().begin(), group.inputMethodList().end(),
            [](const InputMethodGroupItem &item) { return item.name() == "keyboard-us"; }));
        RawConfig config;
        const auto path = fixture.layout();
        config.setValueByPath(group.name() + "/Name", "keyboard-us");
        config.setValueByPath(group.name() + "/Layout", path);
        auto evaluation = evaluateCurrentKeyboardSelection(config, StandardPath::global(), manager,
            KeyboardSelectionIdentity(LayoutCandidate{group.name(), "keyboard-us", path}));
        FCITX_ASSERT(std::holds_alternative<SelectionReplace>(evaluation.result.value()));
        FCITX_ASSERT(std::get<SelectionReplace>(evaluation.result.value()).keyboard->type() == KeyboardType::Us);
        FCITX_ASSERT(std::any_of(evaluation.diagnostics.begin(), evaluation.diagnostics.end(),
            [](const LayoutDiagnostic &item) { return item.issue == LayoutIssue::CandidateImeUnregistered; }));
    });
    test([&] {
        auto &manager = fixture.instance->inputMethodManager();
        const auto path = fixture.layout();
        FCITX_ASSERT(isCurrentCustomInputMethod(manager, {"Group", "vk-a", path}));
        FCITX_ASSERT(!isCurrentCustomInputMethod(manager, {"Other", "vk-a", path}));
        FCITX_ASSERT(!isCurrentCustomInputMethod(manager, {"Group", "", path}));
        FCITX_ASSERT(!isCurrentCustomInputMethod(manager, {"Group", std::string("vk-a\0x", 6), path}));
        LayoutCandidates candidates;
        candidates.groupSettings = {{"Group", "missing", path}, {"Group", "vk-a", path}};
        auto evaluation = evaluateLayoutCandidates(candidates, "Group", manager.currentGroup().inputMethodList(),
            std::nullopt, KeyboardSelectionFactories(), [&](const LayoutCandidate &candidate) {
                return isCurrentCustomInputMethod(manager, candidate);
            });
        FCITX_ASSERT(std::get<LayoutCandidate>(std::get<SelectionReplace>(evaluation.result.value()).identity).inputMethodName == "vk-a");
    });
    test([&] {
        auto keyboard = fixture.keyboard();
        FCITX_ASSERT(keyboard->i18nKeyboard()->type() == KeyboardType::Us);
        auto oldKey = keyboard->keys()[0]->watch();
        adopt(*keyboard);
        FCITX_ASSERT(!oldKey.get());
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "vk-a");
        FCITX_ASSERT((fixture.observations.activated == std::vector<std::string>{"vk-a"}));
    });
    test([&] {
        auto keyboard = fixture.keyboard();
        const auto current = fixture.instance->currentInputMethod();
        keyboard->setCurrentInputMethod("");
        keyboard->setCurrentInputMethod(std::string("vk-a\0suffix", 11));
        FCITX_ASSERT(fixture.instance->currentInputMethod() == current);
        FCITX_ASSERT(fixture.observations.activated.empty());
        auto unbound = CustomKeyboard::create(fixture.layout());
        FCITX_ASSERT(unbound);
        unbound->syncState(nullptr, "arbitrary");
    });
    test([&] {
        auto keyboard = fixture.keyboard();
        adopt(*keyboard);
        auto *custom = keyboard->i18nKeyboard<CustomKeyboard>();
        FCITX_ASSERT(custom->switchMode() && custom->mode() == 1);
        auto key = custom->keys()[0]->watch();
        fixture.observations.activated.clear();
        FCITX_ASSERT(!keyboard->syncState());
        FCITX_ASSERT(custom == keyboard->i18nKeyboard() && key.get() && custom->mode() == 1);
        FCITX_ASSERT(fixture.observations.activated.empty());
        custom->syncState(nullptr, "vk-a"); // Bound same-IM path must make NO request.
        fixture.instance->setCurrentInputMethod("keyboard-us");
        fixture.observations.activated.clear();
        FCITX_ASSERT(!keyboard->syncState());
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "vk-a");
        FCITX_ASSERT(key.get() && custom->mode() == 1);
        FCITX_ASSERT((fixture.observations.activated == std::vector<std::string>{"vk-a"}));
    });
    for (int component = 0; component < 3; ++component) test([&] {
        auto keyboard = fixture.keyboard();
        adopt(*keyboard);
        auto key = keyboard->keys()[0]->watch();
        const auto path = fixture.layout(component == 0 ? "two.json" : "one.json");
        const std::string group = component == 2 ? "Other" : "Group";
        const std::string ime = component == 1 ? "vk-b" : "vk-a";
        fixture.config(ime, path, group);
        if (component == 2) fixture.select(group);
        FCITX_ASSERT(keyboard->syncState());
        FCITX_ASSERT(!key.get() && keyboard->i18nKeyboard()->type() == KeyboardType::Custom);
        FCITX_ASSERT(fixture.instance->currentInputMethod() == ime);
    });
    for (bool deleted : {false, true}) test([&] {
        auto keyboard = fixture.keyboard();
        adopt(*keyboard);
        auto key = keyboard->keys()[0]->watch();
        if (deleted) fixture.clearConfig();
        else fixture.config("vk-a", fixture.environment.data() + "/virtualkeyboardui/bad.json");
        if (!deleted) fixture.write(fixture.environment.data() + "/virtualkeyboardui/bad.json", "[]");
        FCITX_ASSERT(keyboard->syncState());
        FCITX_ASSERT(!key.get() && keyboard->i18nKeyboard()->type() == KeyboardType::Us);
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "keyboard-us");
    });
    for (bool recover : {false, true}) test([&] {
        fixture.select("Unknown");
        auto keyboard = fixture.keyboard();
        adopt(*keyboard, "vk-b", "Unknown");
        auto key = keyboard->keys()[0]->watch();
        fixture.clearConfig();
        fixture.observations.activated.clear();
        const auto ime = fixture.instance->currentInputMethod();
        FCITX_ASSERT(!keyboard->syncState());
        FCITX_ASSERT(!key.get() && keyboard->keys().empty());
        FCITX_ASSERT((keyboard->size() == std::make_pair(0U, 0U)));
        FCITX_ASSERT(fixture.instance->currentInputMethod() == ime);
        FCITX_ASSERT(!keyboard->syncState() && fixture.observations.activated.empty());
        keyboard->i18nKeyboard()->syncState(nullptr, "arbitrary"); // Retreat synchronization is no-op.
        if (recover) {
            adopt(*keyboard, "vk-b", "Unknown");
            FCITX_ASSERT(!keyboard->keys().empty() && fixture.instance->currentInputMethod() == "vk-b");
        }
    });
    test([&] {
        auto keyboard = fixture.keyboard();
        auto *old = keyboard->i18nKeyboard();
        auto key = keyboard->keys()[0]->watch();
        fixture.select("Unknown");
        FCITX_ASSERT(!keyboard->syncState());
        FCITX_ASSERT(keyboard->i18nKeyboard() == old && key.get());
    });
    test([&] {
        auto keyboard = fixture.keyboard();
        adopt(*keyboard);
        auto *custom = keyboard->i18nKeyboard<CustomKeyboard>();
        FCITX_ASSERT(custom->switchMode());
        auto key = custom->keys()[0]->watch();
        fixture.write(fixture.environment.data() + "/virtualkeyboardui/one.json", "now invalid JSON");
        FCITX_ASSERT(!keyboard->syncState());
        FCITX_ASSERT(keyboard->i18nKeyboard() == custom && custom->mode() == 1 && key.get());
    });
    test([&] {
        fixture.select("Pinyin");
        auto keyboard = fixture.keyboard();
        FCITX_ASSERT(keyboard->i18nKeyboard()->type() == KeyboardType::Pinyin);
        fixture.instance->setCurrentInputMethod("keyboard-us");
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "keyboard-us");
        FCITX_ASSERT(!keyboard->syncState());
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "pinyin"); // 0647956 retained.
    });
    test([&] {
        fixture.select("Anthy");
        auto keyboard = fixture.keyboard();
        FCITX_ASSERT(keyboard->i18nKeyboard()->type() == KeyboardType::Anthy);
        fixture.instance->setCurrentInputMethod("keyboard-us");
        FCITX_ASSERT(!keyboard->syncState());
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "keyboard-us"); // Anthy override retained.
    });
    test([&] {
        auto keyboard = fixture.keyboard();
        fixture.observations.hook = [&](const std::string &ime) {
            if (ime == "vk-a") FCITX_ASSERT(!keyboard->syncState());
        };
        adopt(*keyboard);
        fixture.observations.hook = {};
        keyboard.reset(); // Pending one-shot must be cancelled with its owner.
        // Drain only in the final case: sd-event exit is terminal. That final
        // drain also checks that this destroyed owner's callback never runs.
        FCITX_ASSERT((fixture.observations.activated == std::vector<std::string>{"vk-a"}));
    });
    test([&] {
        auto keyboard = fixture.keyboard();
        int nested = 0, refreshes = 0;
        auto watch = fixture.instance->watchEvent(EventType::InputContextUpdateUI,
            EventWatcherPhase::PreInputMethod, [&](Event &) { ++refreshes; });
        fixture.observations.hook = [&](const std::string &ime) {
            if (ime != "vk-a" && ime != "vk-b") return;
            FCITX_ASSERT(keyboard->i18nKeyboard()->type() == KeyboardType::Custom);
            FCITX_ASSERT(!keyboard->keys().empty());
            keyboard->i18nKeyboard<CustomKeyboard>()->syncState(nullptr, ime);
            FCITX_ASSERT(!keyboard->syncState()); // Actual IM activation reenters actual adopter.
            ++nested;
            if (ime == "vk-a") {
                fixture.config("vk-b", fixture.layout());
                FCITX_ASSERT(!keyboard->syncState());
            }
        };
        adopt(*keyboard);
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "vk-a");
        fixture.drain();
        FCITX_ASSERT(fixture.instance->currentInputMethod() == "vk-b");
        FCITX_ASSERT(nested == 2 && refreshes > 0);
        FCITX_ASSERT((fixture.observations.activated == std::vector<std::string>{"vk-a", "vk-b"}));
        fixture.observations.hook = {};
    });
    std::cout << "Keyboard connection: " << cases << " cases passed\n";
    return 0;
}
