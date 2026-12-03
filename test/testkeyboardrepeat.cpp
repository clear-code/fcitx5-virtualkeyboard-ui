/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Key-repeat: the pure policy layer (capability, settings, context gates), the
 * timer session in VirtualKeyboard, and the press-half delivery shared by the
 * real key classes.
 *
 * The policy cases need no Core. The session cases need a focused input
 * context, and the delivery cases need the event loop, so every case that
 * touches Core runs in its own bounded child process with its own Instance.
 * Each of those cases enters the loop exactly once: the Core's sd-event
 * implementation finishes its loop at exit(), and a later addTimeEvent() then
 * throws ESTALE.
 */
#include "testkeyboardenvironment.h"
#include "keyrepeat.h"
#include "touchdispatcher.h"
#include "touchsequence.h"
#include "virtualkeyboard.h"
#include "virtualkeygeneral.h"
#include <fcitx-config/configuration.h>
#include <fcitx-config/iniparser.h>
#include <fcitx-config/option.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonloader.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx-utils/standardpath.h>
#include <algorithm>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;
namespace filesystem = std::filesystem;

namespace {

FCITX_CONFIGURATION(RepeatListConfig,
                    Option<std::vector<std::string>> groups{
                        this, "RepeatGroups", "Key Repeat Groups", {}};);

// ---------------------------------------------------------------- policy ---

void testPolicy() {
    {
        const auto deletion = repeatGroupBit(RepeatGroup::Delete);
        const auto text = repeatGroupBit(RepeatGroup::Text);
        const auto cursor = repeatGroupBit(RepeatGroup::Cursor);
        FCITX_ASSERT(repeatGroupsFromNames({}) == 0);
        FCITX_ASSERT(repeatGroupsFromNames({"", " \t"}) == 0);
        FCITX_ASSERT(repeatGroupsFromNames({"Text", " Delete ", "Text"}) ==
                     (text | deletion));
        FCITX_ASSERT(repeatGroupsFromNames({"Cursor", "Text", "Delete"}) ==
                     (cursor | text | deletion));
        FCITX_ASSERT(repeatGroupsFromNames({"Composition"}) ==
                     repeatGroupBit(RepeatGroup::Composition));
        FCITX_ASSERT(repeatGroupsFromNames({"All", "14", "delete", "Future"}) == 0);
        FCITX_ASSERT(repeatGroupsFromNames({"Delete", "Future"}) == deletion);

        // Exercise Fcitx's actual list-option INI format, including save/load.
        const std::string ini =
            "[RepeatGroups]\n0=Delete\n1=Cursor\n2=Text\n";
        std::unique_ptr<FILE, decltype(&fclose)> file(tmpfile(), fclose);
        FCITX_ASSERT(file);
        FCITX_ASSERT(fwrite(ini.data(), 1, ini.size(), file.get()) == ini.size());
        FCITX_ASSERT(fflush(file.get()) == 0);
        rewind(file.get());
        RawConfig raw;
        readFromIni(raw, fileno(file.get()));
        RepeatListConfig config;
        FCITX_ASSERT(config.groups->empty());
        config.load(raw, true);
        FCITX_ASSERT(repeatGroupsFromNames(*config.groups) ==
                     (deletion | cursor | text));
        RawConfig saved;
        config.save(saved);
        FCITX_ASSERT(*saved.valueByPath("RepeatGroups/0") == "Delete");
        FCITX_ASSERT(*saved.valueByPath("RepeatGroups/1") == "Cursor");
        FCITX_ASSERT(*saved.valueByPath("RepeatGroups/2") == "Text");
        std::unique_ptr<FILE, decltype(&fclose)> output(tmpfile(), fclose);
        FCITX_ASSERT(output);
        FCITX_ASSERT(writeAsIni(saved, fileno(output.get())));
        rewind(output.get());
        RawConfig reloaded;
        readFromIni(reloaded, fileno(output.get()));
        RepeatListConfig roundTrip;
        roundTrip.load(reloaded, true);
        FCITX_ASSERT(*roundTrip.groups == *config.groups);

        // A legacy scalar is not interpreted as an implicit group selection.
        RawConfig legacy;
        legacy.setValueByPath("RepeatGroups", "14");
        config.load(legacy, true);
        FCITX_ASSERT(config.groups->empty());
        config.groups.setValue(std::vector<std::string>{});
        RawConfig empty;
        config.save(empty);
        roundTrip.load(empty, true);
        FCITX_ASSERT(roundTrip.groups->empty());
    }

    // 1. Settings are validated here, never in the configuration system.
    {
        const auto zero = sanitizeRepeatSettings(0, 0);
        FCITX_ASSERT(zero.rate == 0 && zero.groups == 0);
        const auto negative = sanitizeRepeatSettings(-7, 0);
        FCITX_ASSERT(negative.rate == 0);
        const auto clamped = sanitizeRepeatSettings(1000, -1);
        FCITX_ASSERT(clamped.rate == RepeatRateMax);
        // Only the defined group bits survive.
        FCITX_ASSERT(clamped.groups ==
                     (repeatGroupBit(RepeatGroup::Delete) |
                      repeatGroupBit(RepeatGroup::Cursor) |
                      repeatGroupBit(RepeatGroup::Text) |
                      repeatGroupBit(RepeatGroup::Composition)));
        const auto oneGroup = sanitizeRepeatSettings(40, 2);
        FCITX_ASSERT(oneGroup.rate == 40 &&
                    oneGroup.groups == repeatGroupBit(RepeatGroup::Delete));
        FCITX_ASSERT(zero != oneGroup);
        FCITX_ASSERT(oneGroup == sanitizeRepeatSettings(40, 2));
    }

    // 2. Rate to period, with the lower bound on the period.
    {
        FCITX_ASSERT(repeatPeriodUs(0) == 0);
        FCITX_ASSERT(repeatPeriodUs(-1) == 0);
        FCITX_ASSERT(repeatPeriodUs(1) == 1000000);
        FCITX_ASSERT(repeatPeriodUs(40) == 25000);
        FCITX_ASSERT(repeatPeriodUs(RepeatRateMax) == RepeatPeriodUsMin);
        FCITX_ASSERT(repeatPeriodUs(1000) >= RepeatPeriodUsMin);
    }

    // 3. Groups come from the keysym only.
    {
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_BackSpace)) ==
                     RepeatGroup::Delete);
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_Delete)) ==
                     RepeatGroup::Delete);
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_Left)) ==
                     RepeatGroup::Cursor);
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_Page_Down)) ==
                     RepeatGroup::Cursor);
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_space)) ==
                     RepeatGroup::Composition);
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_Return)) ==
                     RepeatGroup::Composition);
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_a)) == RepeatGroup::Text);
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_5)) == RepeatGroup::Text);
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_plus)) ==
                     RepeatGroup::Text);
        // No text, no group: function keys and an empty key are not text.
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_F1)) == RepeatGroup::None);
        FCITX_ASSERT(repeatGroupOfKey(Key(FcitxKey_None)) ==
                     RepeatGroup::None);
        FCITX_ASSERT(repeatGroupBit(RepeatGroup::None) == 0);
    }

    // 4. The three gates are serial: a later one never widens an earlier one.
    {
        const auto enabled =
            sanitizeRepeatSettings(40, static_cast<int>(
                                          repeatGroupBit(RepeatGroup::Delete)));
        const RepeatContext off;
        const RepeatContext shiftOn{true};

        FCITX_ASSERT(mayStartRepeat(RepeatCapability::Repeatable,
                                    RepeatGroup::Delete, enabled, off));
        // Capability gate.
        FCITX_ASSERT(!mayStartRepeat(RepeatCapability::Unknown,
                                     RepeatGroup::Delete, enabled, off));
        FCITX_ASSERT(!mayStartRepeat(RepeatCapability::NotRepeatable,
                                     RepeatGroup::Delete, enabled, off));
        // Settings gate: rate 0, a group that is not enabled, and the
        // undefined group never pass.
        FCITX_ASSERT(!mayStartRepeat(RepeatCapability::Repeatable,
                                     RepeatGroup::Delete,
                                     sanitizeRepeatSettings(0, 2), off));
        FCITX_ASSERT(!mayStartRepeat(RepeatCapability::Repeatable,
                                     RepeatGroup::Text, enabled, off));
        FCITX_ASSERT(!mayStartRepeat(RepeatCapability::Repeatable,
                                     RepeatGroup::None,
                                     sanitizeRepeatSettings(40, -1), off));
        // Context gate.
        FCITX_ASSERT(!mayStartRepeat(RepeatCapability::Repeatable,
                                     RepeatGroup::Delete, enabled, shiftOn));
    }
}

// ------------------------------------------------------------- fixture ----

// Counts the entries ending with suffix. Used for the observation lists the
// repeat must keep in step with each other.
size_t countSuffix(const std::vector<std::string> &items,
                   const std::string &suffix) {
    size_t n = 0;
    for (const auto &item : items) {
        if (item.size() >= suffix.size() &&
            item.compare(item.size() - suffix.size(), suffix.size(), suffix) ==
                0) {
            ++n;
        }
    }
    return n;
}

struct Observations {
    std::vector<std::string> engine; // key events that reached the IM
    std::vector<std::string> forwards; // forwardKey and scripted repeats
    std::vector<std::string> commits;
    std::vector<std::string> virtualEvents; // dedicated text key events

    // The other half of the delivery contract: when true the IM consumes the
    // key, so the caller's fallback path never runs. The repeat must not
    // depend on which of the two paths a press took.
    bool consumeKeys = false;

    size_t count(const std::string &suffix) const {
        return countSuffix(forwards, suffix);
    }
};

class TestEngine : public InputMethodEngine {
public:
    explicit TestEngine(Observations &observations) : observations_(observations) {}
    // Deliberately does not consume the key unless consumeKeys is set: the
    // caller's fallback path is what the repeat re-delivers. Only the keysym
    // is recorded, because a real key class also carries a keycode that is not
    // part of its meaning.
    void keyEvent(const InputMethodEntry &, KeyEvent &event) override {
        observations_.engine.push_back(
            Key::keySymToString(event.key().sym()) +
            (event.isRelease() ? ":release" : ":press"));
        if (observations_.consumeKeys) {
            // A consuming engine accepts the key: that is what makes the
            // caller's keyEvent() return true and skip its fallback path.
            event.filterAndAccept();
        }
    }
    void activate(const InputMethodEntry &, InputContextEvent &) override {}

private:
    Observations &observations_;
};

class TestFactory : public AddonFactory {
public:
    explicit TestFactory(Observations &observations)
        : observations_(observations) {}
    AddonInstance *create(AddonManager *) override {
        return new TestEngine(observations_);
    }

private:
    Observations &observations_;
};

class TestContext : public InputContext {
public:
    TestContext(InputContextManager &manager, Observations &observations)
        : InputContext(manager), observations_(observations) {
        created();
    }
    ~TestContext() override { destroy(); }
    const char *frontend() const override { return "key-repeat-test"; }
    void commitStringImpl(const std::string &text) override {
        observations_.commits.push_back(text);
    }
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &event) override {
        observations_.forwards.push_back(
            Key::keySymToString(event.rawKey().sym()) +
            (event.isRelease() ? ":release" : ":press"));
    }
    void updatePreeditImpl() override {}

private:
    Observations &observations_;
};

// A key whose whole delivery is a counter, so the session behaviour can be
// observed without any key-class semantics.
class ScriptKey : public VirtualKey {
public:
    ScriptKey(Observations &observations, std::string name, int x,
              RepeatCapability capability, std::optional<Key> delivered)
        : observations_(observations), name_(std::move(name)),
          capability_(capability), delivered_(std::move(delivered)) {
        setRegion(x, 0);
    }
    const char *label(VirtualKeyboard *) const override { return "s"; }
    void click(VirtualKeyboard *, InputContext *, bool isRelease) override {
        observations_.engine.push_back(name_ + (isRelease ? ":release"
                                                          : ":press"));
        run(onPress);
    }
    RepeatCapability repeatCapability() const override { return capability_; }
    std::optional<Key> repeatDeliveredKey(VirtualKeyboard *) const override {
        return delivered_;
    }
    void deliverRepeatedPress(VirtualKeyboard *, InputContext *,
                              const Key &key) override {
        FCITX_ASSERT(delivered_ && key == *delivered_);
        observations_.forwards.push_back(name_ + ":repeat");
        run(onRepeat);
    }

    /// Runs inside the press delivery, i.e. while VirtualKeyboard::click is
    /// delivering the first press. A real key can cause a stop request or a
    /// new press at this point: a layout rebuild, a focus change, a Shift key.
    std::function<void()> onPress;
    /// Runs inside one repeat delivery, i.e. while the repeat callback is
    /// delivering a tick. The session being delivered is the object a stop
    /// request here destroys.
    std::function<void()> onRepeat;

private:
    // Last in the delivery, and through a copy: the hook may delete this key
    // or the keyboard that owns it, so nothing may read a member afterwards.
    void run(const std::function<void()> &hook) {
        if (!hook) {
            return;
        }
        auto copy = hook;
        copy();
    }

    Observations &observations_;
    std::string name_;
    RepeatCapability capability_;
    std::optional<Key> delivered_;
};

KeyboardTestEnvironment environment; // One path environment per process.

class Fixture {
public:
    Fixture() : factory(observations), registry{{"repeat-test", &factory}} {
        const auto &paths = StandardPath::global();
        FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) ==
                     environment.data());
        write(environment.data() + "/addon/repeat-test.conf",
              "[Addon]\nName=Repeat test\nType=StaticLibrary\n"
              "Library=repeat-test\nCategory=InputMethod\nOnDemand=True\n");
        for (const auto *name : {"keyboard-us", "vk"}) {
            write(environment.data() + "/inputmethod/" + name + ".conf",
                  std::string("[InputMethod]\nName=") + name +
                      "\nLangCode=en\nAddon=repeat-test\n");
        }
        char program[] = "testkeyboardrepeat";
        char disable[] = "--disable=all";
        char enable[] = "--enable=repeat-test";
        char *argv[] = {program, disable, enable};
        instance = std::make_unique<Instance>(3, argv);
        instance->addonManager().registerDefaultLoader(&registry);
        instance->initialize();
        FCITX_ASSERT(instance->inputMethodManager().entry("keyboard-us"));
        context = std::make_unique<TestContext>(
            instance->inputContextManager(), observations);
        pango.reset(pango_context_new());
        group("Group", {"keyboard-us", "vk"});
        group("Other", {"keyboard-us", "vk"});
        select("Group");
        context->focusIn();
        instance->setCurrentInputMethod("keyboard-us");
        // Dedicated text key events are observed as they pass through.
        handlers_.emplace_back(instance->watchEvent(
            EventType::InputContextVirtualKeyboardEvent,
            EventWatcherPhase::PreInputMethod, [this](Event &event) {
                auto &virtualEvent =
                    static_cast<VirtualKeyboardEvent &>(event);
                const auto converted = virtualEvent.toKeyEvent();
                FCITX_ASSERT(converted);
                observations.virtualEvents.push_back(
                    Key::keySymToString(virtualEvent.key().sym()) +
                    (converted->isRelease() ? ":release" : ":press"));
            }));
    }

    void write(const std::string &path, const std::string &text) {
        FCITX_ASSERT(path.compare(0, environment.root.size() + 1,
                                  environment.root + "/") == 0);
        filesystem::create_directories(filesystem::path(path).parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream.write(text.data(), text.size());
        stream.close();
        FCITX_ASSERT(stream.good());
    }
    void group(const std::string &name,
               std::initializer_list<const char *> names) {
        auto &manager = instance->inputMethodManager();
        manager.addEmptyGroup(name);
        InputMethodGroup value(name);
        value.setDefaultLayout("us");
        for (const auto *item : names) value.inputMethodList().emplace_back(item);
        manager.setGroup(std::move(value));
    }
    void select(const std::string &name) {
        instance->inputMethodManager().setCurrentGroup(name);
    }
    std::unique_ptr<VirtualKeyboard> keyboard() {
        auto result = std::make_unique<VirtualKeyboard>(instance.get(),
                                                        pango.get());
        result->setInputContext(context.get());
        return result;
    }
    ScriptKey *addScriptKey(VirtualKeyboard &keyboard, const std::string &name,
                            int x, RepeatCapability capability,
                            std::optional<Key> delivered) {
        auto *key = new ScriptKey(observations, name, x, capability,
                                  std::move(delivered));
        keyboard.keys().emplace_back(key);
        return key;
    }
    // A second focused input context. Neither of these contexts belongs to a
    // focus group, so both can be focused at the same time: making this one
    // the context the keyboard shows is then only an identity change, which is
    // what the input-context stop rule looks at.
    TestContext *other() {
        if (!other_) {
            other_ = std::make_unique<TestContext>(
                instance->inputContextManager(), observations);
            other_->focusIn();
        }
        return other_.get();
    }
    // Repeats at 100/s: the shortest period the settings layer allows.
    void enableRepeat(VirtualKeyboard &keyboard, RepeatGroup group) {
        keyboard.setRepeatSettings(sanitizeRepeatSettings(
            RepeatRateMax, static_cast<int>(repeatGroupBit(group))));
    }
    // Every group at the shortest period: only a class' own capability or a
    // context gate can stop a repeat then.
    void enableAllGroups(VirtualKeyboard &keyboard) {
        keyboard.setRepeatSettings(
            sanitizeRepeatSettings(RepeatRateMax, -1));
    }
    // The input context the keyboard was showing is destroyed, as a frontend
    // closing its window does.
    void destroyContext() { context.reset(); }
    // Runs the loop exactly once. The Core's sd-event implementation finishes
    // its loop at exit(), and a later addTimeEvent() then throws ESTALE, so a
    // case gets one run with its steps scheduled at fixed offsets from now.
    void runOnce(uint64_t endUs,
                 std::vector<std::pair<uint64_t, std::function<void()>>> steps) {
        auto &loop = instance->eventLoop();
        const auto start = now(CLOCK_MONOTONIC);
        std::vector<std::unique_ptr<EventSourceTime>> timers;
        // Accuracy 1, not 0: the sd-event backend coalesces a time source with
        // accuracy 0 into its default 250 ms window, which would move these
        // observation points off the offsets the cases are written against.
        for (auto &step : steps) {
            timers.emplace_back(loop.addTimeEvent(
                CLOCK_MONOTONIC, start + step.first, 1,
                [action = std::move(step.second)](EventSourceTime *, uint64_t) {
                    action();
                    return false;
                }));
        }
        timers.emplace_back(loop.addTimeEvent(
            CLOCK_MONOTONIC, start + endUs, 1,
            [&](EventSourceTime *, uint64_t) {
                loop.exit();
                return false;
            }));
        loop.exec();
    }

    Observations observations;
    TestFactory factory;
    StaticAddonRegistry registry;
    std::unique_ptr<Instance> instance;
    std::unique_ptr<TestContext> context;
    std::unique_ptr<TestContext> other_;
    GObjectUniquePtr<PangoContext> pango;
    std::vector<std::unique_ptr<HandlerTableEntry<EventHandler>>> handlers_;
};

// One Instance and one event loop per case; alarm(5) bounds the loop.
void runCase(const char *name, std::function<void()> body) {
    std::cout << "case: " << name << std::endl;
    const pid_t pid = fork();
    FCITX_ASSERT(pid >= 0);
    if (pid == 0) {
        alarm(5);
        body();
        // _exit(): the inherited Core allocations are not reported as leaks.
        _exit(0);
    }
    int status = 0;
    FCITX_ASSERT(waitpid(pid, &status, 0) == pid);
    FCITX_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

// -------------------------------------------------- gates without a loop ---

void testRateZeroStartsNothing() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.addScriptKey(*keyboard, "bk", 0, RepeatCapability::Repeatable,
                        Key(FcitxKey_BackSpace));
    // The shipping default: no settings call at all.
    FCITX_ASSERT(keyboard->repeatSettings().rate == 0);
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(!keyboard->repeatActive());
}

void testCapabilityGate() {
    for (auto capability : {RepeatCapability::Unknown,
                            RepeatCapability::NotRepeatable}) {
        Fixture fixture;
        auto keyboard = fixture.keyboard();
        fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
        fixture.addScriptKey(*keyboard, "k", 0, capability,
                             Key(FcitxKey_BackSpace));
        FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false,
                                     true));
        FCITX_ASSERT(!keyboard->repeatActive());
    }
    // A Repeatable class with no key to re-deliver cannot repeat either.
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    fixture.addScriptKey(*keyboard, "k", 0, RepeatCapability::Repeatable,
                         std::nullopt);
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(!keyboard->repeatActive());
}

void testGroupGate() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    fixture.addScriptKey(*keyboard, "text", 0, RepeatCapability::Repeatable,
                         Key(FcitxKey_a));
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(!keyboard->repeatActive());
}

void testDisplaySideGate() {
    // The X11 display side never passes allowRepeat.
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    fixture.addScriptKey(*keyboard, "bk", 0, RepeatCapability::Repeatable,
                         Key(FcitxKey_BackSpace));
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, false));
    FCITX_ASSERT(!keyboard->repeatActive());
    // The default argument is the same: an older caller cannot start a repeat.
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false));
    FCITX_ASSERT(!keyboard->repeatActive());
}

void testShiftLatchGate() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    fixture.addScriptKey(*keyboard, "bk", 0, RepeatCapability::Repeatable,
                         Key(FcitxKey_BackSpace));
    keyboard->toggleShift();
    FCITX_ASSERT(keyboard->isShiftOn());
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(!keyboard->repeatActive());
}

void testReleaseAndStopApis() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    fixture.addScriptKey(*keyboard, "bk", 0, RepeatCapability::Repeatable,
                         Key(FcitxKey_BackSpace));
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(keyboard->repeatActive());

    // A release of the pressed key stops it.
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, true, true));
    FCITX_ASSERT(!keyboard->repeatActive());

    // Pressing another key stops the previous press's repeat.
    fixture.addScriptKey(*keyboard, "other", 100, RepeatCapability::Unknown,
                         Key(FcitxKey_BackSpace));
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(keyboard->repeatActive());
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 110, 10, false, true));
    FCITX_ASSERT(!keyboard->repeatActive());

    // A settings change stops it, and an identical change is not a change.
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(keyboard->repeatActive());
    keyboard->setRepeatSettings(keyboard->repeatSettings());
    FCITX_ASSERT(keyboard->repeatActive());
    keyboard->setRepeatSettings(sanitizeRepeatSettings(0, 0));
    FCITX_ASSERT(!keyboard->repeatActive());

    // Shift toggled while repeating stops it, and the same press does not
    // restart it even when Shift goes back off.
    keyboard->setRepeatSettings(sanitizeRepeatSettings(
        RepeatRateMax, static_cast<int>(repeatGroupBit(RepeatGroup::Delete))));
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(keyboard->repeatActive());
    keyboard->toggleShift();
    FCITX_ASSERT(!keyboard->repeatActive());
    keyboard->toggleShift();
    FCITX_ASSERT(!keyboard->repeatActive());

    // Language switching and an explicit cancel stop it as well.
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(keyboard->repeatActive());
    keyboard->switchLanguage();
    FCITX_ASSERT(!keyboard->repeatActive());
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(keyboard->repeatActive());
    keyboard->cancelRepeat();
    FCITX_ASSERT(!keyboard->repeatActive());
}

void testRealKeyCapabilities() {
    // The class defaults are part of the policy: check them through the
    // objects the layouts actually build.
    FCITX_ASSERT(BackSpaceKey().repeatCapability() ==
                 RepeatCapability::Repeatable);
    FCITX_ASSERT(SpaceKey().repeatCapability() ==
                 RepeatCapability::Repeatable);
    FCITX_ASSERT(UpKey().repeatCapability() == RepeatCapability::Repeatable);
    FCITX_ASSERT(NumberKey("5").repeatCapability() ==
                 RepeatCapability::Repeatable);
    FCITX_ASSERT(MarkKey(".", "period").repeatCapability() ==
                 RepeatCapability::Repeatable);
    // A label-only mark key has no key to re-deliver.
    FCITX_ASSERT(MarkKey(".").repeatCapability() ==
                 RepeatCapability::NotRepeatable);
    FCITX_ASSERT(MarkKey("!", "exclam", 0, true).repeatCapability() ==
                 RepeatCapability::NotRepeatable);
    FCITX_ASSERT(DummyKey().repeatCapability() ==
                 RepeatCapability::NotRepeatable);
    FCITX_ASSERT(EmptyKey().repeatCapability() ==
                 RepeatCapability::NotRepeatable);

    // The delivered key of a real key is the key its press delivers.
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    // check() compares the keysym and the states, not the keycode the layout
    // happens to carry.
    FCITX_ASSERT(BackSpaceKey().repeatDeliveredKey(keyboard.get())
                    .value_or(Key())
                    .check(Key(FcitxKey_BackSpace)));
    FCITX_ASSERT(repeatGroupOfKey(*BackSpaceKey().repeatDeliveredKey(
                     keyboard.get())) == RepeatGroup::Delete);
    FCITX_ASSERT(repeatGroupOfKey(*NumberKey("5").repeatDeliveredKey(
                     keyboard.get())) == RepeatGroup::Text);
    FCITX_ASSERT(!MarkKey(".").repeatDeliveredKey(keyboard.get()));
}

// --------------------------------------------------- touch input state ----

// Which contact of a touch sequence holds the press, and what the window side
// may do about the next event, is pure input state: no window, no compositor.
// Every ordering of a sequence is decided here, so the window side only has to
// turn the decisions into notifications.
//
// A wl_touch id does not identify a contact: the protocol releases an id at its
// up and lets a later down reuse it. Every contact therefore carries the
// registration number it was given, and that pair is what says "still the same
// contact of the same sequence". The cases below check that identity rule,
// because the window side relies on it instead of remembering the rule itself.
void testTouchSequence() {
    using Op = TouchDecision::Operation;
    TouchSequence sequence;
    const auto check = [](TouchDecision decision, Op operation,
                          bool allowRepeat, bool stopRepeat) {
        FCITX_ASSERT(decision.operation == operation);
        FCITX_ASSERT(decision.allowRepeat == allowRepeat);
        FCITX_ASSERT(decision.stopRepeat == stopRepeat);
    };
    const auto heldBy = [](const TouchSequence &state, int id) {
        const auto press = state.pressContact();
        return press && press->id == id;
    };

    // The first contact of a sequence holds the press, and its repeat is
    // allowed.
    FCITX_ASSERT(sequence.idle());
    const auto first = sequence.down(1, 10, 20);
    check(first, Op::Down, true, false);
    FCITX_ASSERT(first.contact.isValid() && first.contact.id == 1);
    FCITX_ASSERT(!sequence.idle() && heldBy(sequence, 1));
    FCITX_ASSERT(sequence.holds(first.contact) &&
                 sequence.holdsPress(first.contact));
    check(sequence.motion(1, 15, 25), Op::Motion, false, false);
    // An id that never came down cannot change the state: a compositor may
    // still send events for a contact it stopped tracking. Its decision names
    // no contact at all.
    const auto unknown = sequence.up(7);
    check(unknown, Op::None, false, false);
    FCITX_ASSERT(!unknown.contact.isValid());
    check(sequence.motion(7, 0, 0), Op::None, false, false);
    // A down for a live id is not a second press: the press is not ended and
    // started again.
    check(sequence.down(1, 99, 99), Op::None, false, false);

    // A second contact presses as usual, but it never repeats, and all it does
    // to a running repeat is stop it. It takes the press over: the keyboard has
    // one pressed key, and it ended the first press when it took this one.
    const auto second = sequence.down(2, 30, 40);
    check(second, Op::ExtraDown, false, true);
    FCITX_ASSERT(second.contact.id == 2 &&
                 second.contact.registration != first.contact.registration);
    FCITX_ASSERT(heldBy(sequence, 2));
    FCITX_ASSERT(sequence.holds(first.contact) &&
                 !sequence.holdsPress(first.contact));
    // The position of the press is the one of the contact that holds it, so a
    // release can be delivered without the window side remembering positions.
    FCITX_ASSERT(sequence.positionOf(2) == std::make_pair(30, 40));
    // A motion of the contact that no longer holds the press is not a motion
    // over the pressed key, and it changes neither the repeat nor the sequence.
    check(sequence.motion(1, 11, 21), Op::None, false, false);
    FCITX_ASSERT(heldBy(sequence, 2) &&
                 sequence.positionOf(2) == std::make_pair(30, 40));
    // The same for its up: only this contact ends, and the press of the other
    // one is not ended here. The ended contact is still named, so that the
    // window side can drop what it kept for that contact and only for it.
    const auto endedFirst = sequence.up(1);
    check(endedFirst, Op::None, false, false);
    FCITX_ASSERT(endedFirst.contact.sameAs(first.contact));
    FCITX_ASSERT(!sequence.tracked(1) && sequence.tracked(2));
    FCITX_ASSERT(!sequence.holds(first.contact));
    FCITX_ASSERT(heldBy(sequence, 2));
    // The contact that holds the press is released by its own up, at the
    // position where it pressed.
    const auto upSecond = sequence.up(2);
    check(upSecond, Op::Up, false, false);
    FCITX_ASSERT(upSecond.contact.sameAs(second.contact));
    FCITX_ASSERT(sequence.idle() && !sequence.pressContact());
    // A press of a finished sequence is a new sequence, and it may repeat. The
    // id is the same as the first contact's, and that alone says nothing: the
    // registration differs, so nothing about the old contact applies to it.
    const auto third = sequence.down(1, 5, 6);
    check(third, Op::Down, true, false);
    FCITX_ASSERT(third.contact.id == 1 && !third.contact.sameAs(first.contact));
    FCITX_ASSERT(!sequence.holds(first.contact) &&
                 sequence.holds(third.contact));
    // A third contact of a live sequence behaves like the second one.
    check(sequence.down(4, 7, 8), Op::ExtraDown, false, true);
    // The first contact's up does not end the press the second one holds, and
    // the sequence is still live, so a further contact of it gets no repeat
    // either: it belongs to the same gesture that already stopped one.
    check(sequence.up(1), Op::None, false, false);
    check(sequence.down(5, 9, 9), Op::ExtraDown, false, true);
    check(sequence.up(4), Op::None, false, false);
    // The press of the last contact is the one that is still held, so its own
    // up ends it.
    check(sequence.up(5), Op::Up, false, false);
    FCITX_ASSERT(sequence.idle());
    // Only after every contact of the sequence has ended may a press repeat
    // again.
    check(sequence.down(6, 1, 2), Op::Down, true, false);
    check(sequence.up(6), Op::Up, false, false);
    FCITX_ASSERT(sequence.idle());

    // wl_touch.cancel has no up events: the sequence is forgotten as a whole,
    // and the next contact starts a new one where a repeat is allowed again.
    const auto beforeReset = sequence.down(1, 0, 0);
    check(beforeReset, Op::Down, true, false);
    check(sequence.down(2, 0, 0), Op::ExtraDown, false, true);
    sequence.reset();
    FCITX_ASSERT(sequence.idle() && !sequence.pressContact());
    // A ref of the cancelled sequence never becomes true again, not even when
    // the same id comes down: the registration keeps moving forward.
    FCITX_ASSERT(!sequence.holds(beforeReset.contact));
    const auto afterReset = sequence.down(1, 0, 0);
    check(afterReset, Op::Down, true, false);
    FCITX_ASSERT(afterReset.contact.id == beforeReset.contact.id &&
                 !afterReset.contact.sameAs(beforeReset.contact));
    FCITX_ASSERT(!sequence.holds(beforeReset.contact) &&
                 sequence.holds(afterReset.contact));

    // The window of the press being gone is not the end of the sequence: the
    // press is no longer there, but the contact is still tracked, so a later
    // contact of the same gesture is not a new sequence that may repeat.
    sequence.reset();
    const auto dropped = sequence.down(1, 0, 0);
    check(dropped, Op::Down, true, false);
    sequence.invalidatePress(dropped.contact);
    FCITX_ASSERT(!sequence.pressContact() && sequence.tracked(1));
    // A request about another contact cannot take the press away, and a late
    // one cannot take it away from the contact that holds it now.
    sequence.invalidatePress(ContactRef{7, 1});
    check(sequence.down(2, 0, 0), Op::ExtraDown, false, true);
    sequence.invalidatePress(dropped.contact);
    FCITX_ASSERT(heldBy(sequence, 2));
    // A contact whose press was invalidated has no release to deliver: its up
    // only ends it.
    check(sequence.up(1), Op::None, false, false);
    check(sequence.up(2), Op::Up, false, false);
    FCITX_ASSERT(sequence.idle());
    check(sequence.down(3, 0, 0), Op::Down, true, false);
    check(sequence.up(3), Op::Up, false, false);
}

// -------------------------------------------------- touch window adapter ---

/// A window the touch dispatcher can notify. It records what it was told, and
/// it can do what a real window's callback may do: destroy another window, or
/// enter the dispatcher again.
class TestTouchWindow : public TrackableObject<TestTouchWindow> {
public:
    TestTouchWindow(std::vector<std::string> &log, std::string name)
        : log_(log), name_(std::move(name)) {}

    void notify(TouchNotify notification, int x, int y) {
        log_.push_back(name_ + ":" + nameOf(notification) + "(" +
                       std::to_string(x) + "," + std::to_string(y) + ")");
        // The callback may destroy this window, so it runs from a copy that
        // outlives the call: nothing here touches this object, or the callback
        // itself, after the callback may have destroyed it.
        if (onNotify_) {
            auto action = onNotify_;
            action(notification, x, y);
        }
    }

    /// What a real window's signal handler may do: anything, including
    /// destroying a window or entering the dispatcher again.
    std::function<void(TouchNotify, int, int)> onNotify_;

private:
    static const char *nameOf(TouchNotify notification) {
        switch (notification) {
        case TouchNotify::Down:
            return "down";
        case TouchNotify::ExtraDown:
            return "extra";
        case TouchNotify::Motion:
            return "motion";
        case TouchNotify::Up:
            return "up";
        case TouchNotify::Cancel:
            return "cancel";
        case TouchNotify::Leave:
            return "leave";
        }
        return "?"; // not reached
    }

    std::vector<std::string> &log_;
    std::string name_;
};

// The adapter is the code the UI runs: it is what turns a compositor's touch
// events into window notifications, and it is where the window of every live
// contact is kept as a weak reference. The cases below drive it directly, with
// tracked objects in place of windows, so no compositor is involved. What stays
// unverified is only the Wayland event source and the signals of WaylandWindow.
//
// The numbered cases are the ones the review asked for: what a second contact
// does to a running repeat when it reaches no window, what a notification may do
// to the state its own decision was taken from, what a cancel leaves behind, and
// which window every up and every leave belongs to.
void testTouchDispatcher() {
    std::vector<std::string> log;
    TouchDispatcher<TestTouchWindow> dispatch;
    auto first = std::make_unique<TestTouchWindow>(log, "first");
    auto second = std::make_unique<TestTouchWindow>(log, "second");
    const auto clear = [&log]() { log.clear(); };
    const auto repeatsStarted = [&log]() {
        return std::count_if(log.begin(), log.end(),
                             [](const std::string &entry) {
                                 return entry.find(":down(") !=
                                        std::string::npos;
                             });
    };
    const auto expect = [](const std::vector<std::string> &actual,
                           std::vector<std::string> wanted) {
        if (actual != wanted) {
            for (const auto &entry : actual) {
                std::cout << "  got: " << entry << std::endl;
            }
            for (const auto &entry : wanted) {
                std::cout << "  wanted: " << entry << std::endl;
            }
        }
        FCITX_ASSERT(actual == wanted);
    };
    // A callback that reacts to one kind of notification, exactly once. It says
    // nothing about the dispatcher's own state, so it cannot be what makes a
    // case pass.
    const auto onceOn = [](TestTouchWindow *window, TouchNotify wanted,
                           std::function<void(int, int)> action) {
        auto fired = std::make_shared<bool>(false);
        window->onNotify_ = [window, wanted, action, fired](
                                TouchNotify notification, int x, int y) {
            if (notification != wanted || *fired) {
                return;
            }
            *fired = true;
            action(x, y);
        };
    };
    const auto heldById = [](const TouchSequence &state, int id) {
        const auto press = state.pressContact();
        return press && press->id == id;
    };

    // A whole sequence with three contacts, in the order a real gesture
    // arrives. The first press may repeat; nothing else of this sequence may.
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(first.get(), 2, 30, 40);
    // The second contact stops the repeat of the first one, and that stop is a
    // separate notification from the press of the second contact.
    expect(log,
           {"first:down(10,20)", "first:cancel(0,0)", "first:extra(30,40)"});
    clear();
    // The first contact's up does not end the press the second one holds, so
    // nothing is delivered and no release is left orphaned.
    dispatch.up(1);
    // The second contact still holds the press, so its motion is a motion over
    // the pressed key.
    dispatch.motion(2, 35, 45);
    dispatch.down(first.get(), 3, 50, 60);
    expect(log,
           {"first:motion(35,45)", "first:cancel(0,0)", "first:extra(50,60)"});
    // No repeat may start before every contact of the sequence has ended.
    FCITX_ASSERT(repeatsStarted() == 0);
    FCITX_ASSERT(dispatch.sequence().tracked(2) &&
                 dispatch.sequence().tracked(3));
    clear();
    // The second contact's up delivers nothing: its press was ended by the
    // keyboard when the third contact took it over, and only the contact that
    // holds the press has a release to deliver. Once every contact is up, the
    // next press is a new sequence and may repeat again.
    dispatch.up(2);
    dispatch.up(3);
    FCITX_ASSERT(dispatch.sequence().idle());
    dispatch.down(first.get(), 4, 1, 2);
    expect(log, {"first:up(50,60)", "first:leave(0,0)", "first:down(1,2)"});
    clear();
    dispatch.up(4);
    expect(log, {"first:up(1,2)", "first:leave(0,0)"});
    clear();

    // The release belongs to the contact that came up, and so does its
    // position: the second contact's up releases the second press, and the
    // first contact's up then ends nothing at all.
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(second.get(), 2, 30, 40);
    dispatch.up(2);
    dispatch.up(1);
    expect(log,
           {"first:down(10,20)", "first:cancel(0,0)", "second:extra(30,40)",
            "second:up(30,40)", "second:leave(0,0)"});
    clear();

    // A motion or an up of a contact that does not hold the press changes
    // neither the press nor its position, and it is not delivered.
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(second.get(), 2, 30, 40);
    dispatch.motion(1, 11, 21);
    dispatch.up(1);
    expect(log,
           {"first:down(10,20)", "first:cancel(0,0)", "second:extra(30,40)"});
    FCITX_ASSERT(heldById(dispatch.sequence(), 2));
    FCITX_ASSERT(dispatch.sequence().positionOf(2) ==
                 std::make_pair(30, 40));
    clear();
    // The press of the second contact is still there, and its own up ends it.
    dispatch.up(2);
    expect(log, {"second:up(30,40)", "second:leave(0,0)"});
    clear();

    // 1. A second contact that reaches no window still stops the repeat of the
    // first one: stopping a repeat does not depend on the new contact having a
    // window to be delivered to. The new contact stays tracked, so the rest of
    // this gesture is not a new sequence, and it has no release to deliver.
    dispatch.down(first.get(), 1, 10, 20);
    clear();
    dispatch.down(nullptr, 2, 30, 40);
    expect(log, {"first:cancel(0,0)"});
    FCITX_ASSERT(repeatsStarted() == 0);
    FCITX_ASSERT(dispatch.sequence().tracked(2) &&
                 !dispatch.sequence().pressContact());
    clear();
    // 11. An up of a contact that was never delivered has no window entry of
    // its own, so there is nothing to erase and nothing to deliver.
    dispatch.motion(2, 35, 45);
    dispatch.up(2);
    expect(log, {});
    FCITX_ASSERT(!dispatch.sequence().tracked(2));
    clear();
    // 16. 17. The first contact's up is not a release either - its press was
    // taken over and then dropped - and only now, with every contact of the
    // gesture ended, may the next press repeat.
    dispatch.up(1);
    expect(log, {});
    FCITX_ASSERT(dispatch.sequence().idle());
    dispatch.down(first.get(), 3, 1, 2);
    expect(log, {"first:down(1,2)"});
    clear();
    dispatch.up(3);
    expect(log, {"first:up(1,2)", "first:leave(0,0)"});
    clear();

    // 2. A stop notification may destroy the window of the contact whose press
    // was running. The stop is still what ends that press, and the new press
    // reaches its own window: both windows are resolved from their own
    // reference, after the notification rather than through the pointer the
    // compositor passed.
    onceOn(first.get(), TouchNotify::Cancel,
           [&first](int, int) {
               if (first) {
                   first.reset();
               }
           });
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(second.get(), 2, 30, 40);
    expect(log,
           {"first:down(10,20)", "first:cancel(0,0)", "second:extra(30,40)"});
    FCITX_ASSERT(!first);
    clear();
    // The contact whose window is gone is still tracked, so its up is not
    // delivered, and the press the second contact holds is released by its own
    // up.
    dispatch.up(1);
    expect(log, {});
    dispatch.up(2);
    expect(log, {"second:up(30,40)", "second:leave(0,0)"});
    first = std::make_unique<TestTouchWindow>(log, "first");
    clear();

    // A stop notification may destroy the window the new press would go to.
    // That press is not delivered, and the sequence stays suppressed: a later
    // contact of the same gesture is not a new sequence that may repeat.
    onceOn(first.get(), TouchNotify::Cancel,
           [&second](int, int) {
               if (second) {
                   second.reset();
               }
           });
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(second.get(), 2, 30, 40);
    expect(log, {"first:down(10,20)", "first:cancel(0,0)"});
    FCITX_ASSERT(!second);
    FCITX_ASSERT(dispatch.sequence().tracked(2));
    clear();
    dispatch.down(first.get(), 3, 50, 60);
    // No repeat for a contact of this gesture.
    expect(log, {"first:extra(50,60)"});
    FCITX_ASSERT(repeatsStarted() == 0);
    clear();
    // The contacts whose window is gone have no release, and the press of the
    // third contact is delivered, so its own up ends it.
    dispatch.up(1);
    dispatch.up(2);
    expect(log, {});
    dispatch.up(3);
    expect(log, {"first:up(50,60)", "first:leave(0,0)"});
    FCITX_ASSERT(dispatch.sequence().idle());
    clear();
    // The gesture has ended, so the next press is a new sequence again.
    dispatch.down(first.get(), 4, 1, 2);
    expect(log, {"first:down(1,2)"});
    second = std::make_unique<TestTouchWindow>(log, "second");
    clear();
    dispatch.up(4);
    expect(log, {"first:up(1,2)", "first:leave(0,0)"});
    clear();

    // 3. A stop notification may cancel the whole sequence. The press of the
    // contact that caused it was decided before the notification, so it is not
    // delivered afterwards, and nothing of that contact is left behind.
    onceOn(first.get(), TouchNotify::Cancel,
           [&dispatch](int, int) { dispatch.cancel(); });
    dispatch.down(first.get(), 1, 10, 20);
    clear();
    dispatch.down(first.get(), 2, 30, 40);
    // The stop, then the cancel the notification asked for. No press for the
    // second contact.
    expect(log, {"first:cancel(0,0)", "first:cancel(0,0)"});
    FCITX_ASSERT(repeatsStarted() == 0);
    FCITX_ASSERT(dispatch.sequence().idle());
    clear();
    // The cancelled sequence leaves nothing: the up of its contact delivers
    // nothing, and the next press is a new sequence that may repeat.
    dispatch.up(2);
    expect(log, {});
    dispatch.down(first.get(), 3, 1, 2);
    expect(log, {"first:down(1,2)"});
    clear();
    dispatch.up(3);
    expect(log, {"first:up(1,2)", "first:leave(0,0)"});
    clear();

    // 4. A stop notification may end the contact whose press was decided before
    // it. That press is not delivered. The up is an event of its own, and it
    // releases the key the window still has pressed, so the window never gets
    // two releases for one press: the later up of the other contact, whose
    // press was taken over, delivers nothing.
    onceOn(first.get(), TouchNotify::Cancel,
           [&dispatch](int, int) { dispatch.up(2); });
    dispatch.down(first.get(), 1, 10, 20);
    clear();
    dispatch.down(first.get(), 2, 30, 40);
    expect(log, {"first:cancel(0,0)", "first:up(30,40)"});
    FCITX_ASSERT(repeatsStarted() == 0);
    clear();
    dispatch.up(2);
    dispatch.up(1);
    expect(log, {});
    FCITX_ASSERT(dispatch.sequence().idle());
    // Nothing is left of that sequence, so the next press may repeat again.
    dispatch.down(first.get(), 3, 1, 2);
    expect(log, {"first:down(1,2)"});
    clear();
    dispatch.up(3);
    expect(log, {"first:up(1,2)", "first:leave(0,0)"});
    clear();

    // A stop notification may end the contact that was asked to stop. That one
    // has no release, and the new press is still live, so it is delivered.
    onceOn(first.get(), TouchNotify::Cancel,
           [&dispatch](int, int) { dispatch.up(1); });
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(first.get(), 2, 30, 40);
    expect(log,
           {"first:down(10,20)", "first:cancel(0,0)", "first:extra(30,40)"});
    clear();
    dispatch.up(1);
    expect(log, {});
    dispatch.up(2);
    expect(log, {"first:up(30,40)", "first:leave(0,0)"});
    clear();

    // 5. A stop notification may take the press over with another contact. The
    // outer press must not overwrite that one, and both contacts are left with
    // nothing: neither a press nor a release.
    onceOn(first.get(), TouchNotify::Cancel,
           [&dispatch](int, int) { dispatch.down(nullptr, 3, 50, 60); });
    dispatch.down(first.get(), 1, 10, 20);
    clear();
    dispatch.down(first.get(), 2, 30, 40);
    // The reentrant contact reaches no window, so it stops the repeat of the
    // second contact and is not delivered itself.
    expect(log, {"first:cancel(0,0)", "first:cancel(0,0)"});
    FCITX_ASSERT(repeatsStarted() == 0);
    // The press belongs to nobody now: the reentrant contact got no window, and
    // the outer contact's press was dropped rather than delivered.
    FCITX_ASSERT(!dispatch.sequence().pressContact());
    FCITX_ASSERT(dispatch.sequence().tracked(1) &&
                 dispatch.sequence().tracked(2) &&
                 dispatch.sequence().tracked(3));
    clear();
    dispatch.up(1);
    dispatch.up(2);
    dispatch.up(3);
    expect(log, {});
    FCITX_ASSERT(dispatch.sequence().idle());
    clear();

    // 6. A stop notification may cancel the sequence and bring the same id down
    // again. The old processing must not remove that contact's window, and it
    // must not deliver its own press.
    onceOn(first.get(), TouchNotify::Cancel, [&dispatch, &first](int, int) {
        dispatch.cancel();
        dispatch.down(first.get(), 2, 60, 70);
    });
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(first.get(), 2, 30, 40);
    expect(log, {"first:down(10,20)", "first:cancel(0,0)", "first:cancel(0,0)",
                 "first:down(60,70)"});
    clear();
    // The new sequence's contact keeps its window: the events of that id go to
    // the window the new sequence registered, at the position that contact is
    // at - a motion moves the press, and the release belongs to where the
    // contact ended, as the compositor reports it.
    dispatch.motion(2, 65, 75);
    dispatch.up(2);
    expect(log, {"first:motion(65,75)", "first:up(65,75)", "first:leave(0,0)"});
    FCITX_ASSERT(dispatch.sequence().idle());
    clear();

    // 7. 8. 10. A cancel takes the state and the windows of its own sequence
    // out of the dispatcher before it notifies anyone, so a notification cannot
    // change what a new sequence is doing, and a window that one of the
    // notifications destroys is simply not notified.
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(first.get(), 2, 30, 40);
    dispatch.down(second.get(), 3, 50, 60);
    clear();
    onceOn(first.get(), TouchNotify::Cancel, [&dispatch, &first,
                                              &second](int, int) {
        // The same id comes down again in a new sequence, and another window of
        // the old sequence is destroyed.
        dispatch.cancel();
        dispatch.down(first.get(), 1, 70, 80);
        if (second) {
            second.reset();
        }
    });
    dispatch.cancel();
    // One cancel per window for one sequence, and the new sequence's press is
    // delivered while the old sequence's windows are being notified.
    expect(log, {"first:cancel(0,0)", "first:down(70,80)"});
    clear();
    // The new sequence is not touched by the old cancel: its contact keeps its
    // window and its press.
    dispatch.motion(1, 75, 85);
    dispatch.up(1);
    expect(log, {"first:motion(75,85)", "first:up(75,85)", "first:leave(0,0)"});
    FCITX_ASSERT(dispatch.sequence().idle());
    first->onNotify_ = nullptr;
    second = std::make_unique<TestTouchWindow>(log, "second");
    clear();

    // A cancel notification may destroy another window of the same sequence.
    // Every window is resolved from its own reference, so the destroyed one is
    // not notified.
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(second.get(), 2, 30, 40);
    clear();
    onceOn(first.get(), TouchNotify::Cancel,
           [&second](int, int) {
               if (second) {
                   second.reset();
               }
           });
    dispatch.cancel();
    expect(log, {"first:cancel(0,0)"});
    FCITX_ASSERT(dispatch.sequence().idle());
    second = std::make_unique<TestTouchWindow>(log, "second");
    clear();

    // 9. Several contacts of one sequence on one window are one cancel for that
    // window: the sequence is one thing to cancel, not one per contact, and the
    // window side stops its repeat once.
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(first.get(), 2, 30, 40);
    dispatch.down(first.get(), 3, 50, 60);
    clear();
    dispatch.cancel();
    expect(log, {"first:cancel(0,0)"});
    FCITX_ASSERT(dispatch.sequence().idle());
    clear();

    // 12. An up of an id that was never down, and a repeated up, have no entry
    // of their own: nothing is delivered and nothing is erased. These are the
    // calls that would erase an end() iterator, and std::map::erase(end()) is
    // undefined behaviour, so only an entry that exists is erased.
    dispatch.up(42);
    dispatch.up(42);
    dispatch.motion(42, 1, 1);
    expect(log, {});
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.up(1);
    dispatch.up(1);
    expect(log, {"first:down(10,20)", "first:up(10,20)", "first:leave(0,0)"});
    clear();
    // The same for a contact that is down but was never delivered: it is ended
    // in the state machine, and its up still finds no entry.
    dispatch.down(nullptr, 5, 10, 20);
    dispatch.up(5);
    expect(log, {});
    clear();

    // 13. A release may bring a new contact down on the same window. The leave
    // that normally follows the release would stop the repeat of that new
    // press, so it is not sent while a contact of the sequence is on it.
    onceOn(first.get(), TouchNotify::Up, [&dispatch, &first](int, int) {
        dispatch.down(first.get(), 9, 70, 80);
    });
    dispatch.down(first.get(), 1, 10, 20);
    clear();
    dispatch.up(1);
    expect(log, {"first:up(10,20)", "first:down(70,80)"});
    clear();
    // The new press is a live press of its own, and its release ends it.
    dispatch.up(9);
    expect(log, {"first:up(70,80)", "first:leave(0,0)"});
    clear();

    // A release with no contact left on the window is still followed by the
    // leave, which is what stops a repeat for a pointer that is gone.
    onceOn(first.get(), TouchNotify::Up, [&dispatch](int, int) {
        dispatch.down(nullptr, 9, 70, 80);
    });
    dispatch.down(first.get(), 1, 10, 20);
    clear();
    dispatch.up(1);
    expect(log, {"first:up(10,20)", "first:leave(0,0)"});
    clear();
    dispatch.up(9);
    expect(log, {});
    clear();

    // 14. A window may be destroyed by the release notification it is given.
    // The leave that normally follows is then not sent, because the reference
    // the dispatcher holds says the window is gone.
    onceOn(first.get(), TouchNotify::Up, [&first, &log](int, int) {
        if (first) {
            log.push_back("first:destroyed");
            first.reset();
        }
    });
    dispatch.down(first.get(), 1, 10, 20);
    clear();
    dispatch.up(1);
    expect(log, {"first:up(10,20)", "first:destroyed"});
    first = std::make_unique<TestTouchWindow>(log, "first");
    clear();

    // 15. Contacts of one sequence on two windows: every notification goes to
    // the window of its own contact, and the up of a contact that does not hold
    // the press ends nothing anywhere - not even a leave, which would stop the
    // repeat of the press another window holds.
    dispatch.down(first.get(), 1, 10, 20);
    dispatch.down(second.get(), 2, 30, 40);
    dispatch.down(first.get(), 3, 50, 60);
    expect(log,
           {"first:down(10,20)", "first:cancel(0,0)", "second:extra(30,40)",
            "second:cancel(0,0)", "first:extra(50,60)"});
    clear();
    dispatch.up(1);
    dispatch.up(2);
    // Neither contact holds the press, so neither window is told anything about
    // a release, and the press the third contact holds goes on.
    expect(log, {});
    FCITX_ASSERT(heldById(dispatch.sequence(), 3));
    // The press the third contact holds is released on its own window.
    dispatch.up(3);
    expect(log, {"first:up(50,60)", "first:leave(0,0)"});
    FCITX_ASSERT(dispatch.sequence().idle());
    clear();
    // 17. Only now, with every contact of the sequence ended on every window,
    // may a press on either window repeat again.
    dispatch.down(second.get(), 4, 1, 2);
    expect(log, {"second:down(1,2)"});
    clear();
    dispatch.up(4);
    expect(log, {"second:up(1,2)", "second:leave(0,0)"});
    clear();
}

// ---------------------------------------------------- stop paths, no loop ---

// The motion rule is one call from hover() and from touchMotion(), so the
// position test is checked against the function those two call.
void testMotionOutsidePressedKey() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    auto *key = fixture.addScriptKey(*keyboard, "bk", 0,
                                     RepeatCapability::Repeatable,
                                     Key(FcitxKey_BackSpace));
    // The default region of a key is 60x50 at the position it was added at.
    FCITX_ASSERT(key->contains(10, 10) && key->contains(50, 40));
    FCITX_ASSERT(!key->contains(70, 10));

    // Nothing is pressed: a motion is not a stop request for a press that
    // does not exist.
    keyboard->stopRepeatOutsidePressedKey(100, 100);
    FCITX_ASSERT(!keyboard->repeatActive());

    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(keyboard->repeatActive());
    // Still inside the pressed key: the repeat continues.
    keyboard->stopRepeatOutsidePressedKey(50, 40);
    FCITX_ASSERT(keyboard->repeatActive());
    // Outside it: the repeat stops and the pressed state is left alone, so
    // the same press still ends normally later.
    keyboard->stopRepeatOutsidePressedKey(70, 10);
    FCITX_ASSERT(!keyboard->repeatActive());
    FCITX_ASSERT(keyboard->pushingKey() == key);
    // A leave is the same call with a position outside every key.
    keyboard->stopRepeatOutsidePressedKey(-1, -1);
    FCITX_ASSERT(!keyboard->repeatActive());
    // The press ends as usual, and it never starts a repeat again.
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, true, true));
    FCITX_ASSERT(!keyboard->pushingKey());
    FCITX_ASSERT(!keyboard->repeatActive());
}

// A state or layout switch is not a key delivery, so no setting can make a
// switch key repeat: its own capability stops it.
void testStateSwitchKeysNeverRepeat() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    // Every group is enabled, so only the class can say no here.
    fixture.enableAllGroups(*keyboard);
    const auto check = [&](VirtualKey *key) {
        FCITX_ASSERT(key->repeatCapability() ==
                     RepeatCapability::NotRepeatable);
        keyboard->keys().clear();
        keyboard->keys().emplace_back(key);
        key->setRegion(0, 0);
        FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false,
                                     true));
        FCITX_ASSERT(!keyboard->repeatActive());
    };
    check(new ShiftToggleKey);
    check(new LanguageSwitchKey);
}

// A stop request that arrives while the first press is still being delivered
// belongs to that press: it must not be lost, and nothing that happens after
// the delivery returns may start a repeat for the same press. Each request
// below runs inside the key's own click(), i.e. inside VirtualKeyboard::click,
// so what is checked is the state that call returns with. No event loop is
// needed: a session would already exist at that point.
void testStopDuringFirstPress() {
    struct Request {
        const char *what;
        std::function<void(Fixture &, VirtualKeyboard &)> request;
        // Undoes what the request changed, for the cases where that is
        // possible. Empty when there is nothing to undo.
        std::function<void(Fixture &, VirtualKeyboard &)> restore;
        // False when the request ends this press as the current one: the key
        // is gone, or the input context it was delivered to is gone. Then the
        // pressed state is left empty rather than left with this key.
        bool pressRemainsCurrent = true;
        // False when the request also took away what a new press would need,
        // i.e. the input context. Then a new press is expected to start
        // nothing, which is a different rule from the one under test here.
        bool newPressRepeats = true;
    };
    const Request requests[] = {
        // The stop request itself: the focus-out, focus-group and input-panel
        // handlers of the UI call exactly this.
        {"cancel",
         [](Fixture &, VirtualKeyboard &keyboard) { keyboard.cancelRepeat(); },
         nullptr,
         true},
        // The configuration layer changes the settings while a press is in
        // flight.
        {"settings",
         [](Fixture &, VirtualKeyboard &keyboard) {
             keyboard.setRepeatSettings(sanitizeRepeatSettings(0, 0));
         },
         [](Fixture &, VirtualKeyboard &keyboard) {
             keyboard.setRepeatSettings(
                 sanitizeRepeatSettings(RepeatRateMax, -1));
         },
         true},
        // Another input context becomes the one this keyboard shows. Both
        // contexts stay focused, so only the identity of the current one can
        // be the reason.
        {"input-context",
         [](Fixture &fixture, VirtualKeyboard &keyboard) {
             keyboard.setInputContext(fixture.other());
         },
         [](Fixture &fixture, VirtualKeyboard &keyboard) {
             keyboard.setInputContext(fixture.context.get());
         },
         // The press is no longer the one this keyboard shows, so it is not
         // the pressed key any more: the same guard that stops the repeat
         // leaves the pressed state empty.
         false,
         true},
        // The input context is destroyed by the press itself.
        {"destroy-context",
         [](Fixture &fixture, VirtualKeyboard &) { fixture.destroyContext(); },
         nullptr,
         false,
         false},
        // The layout is rebuilt by the press, so the pressed key is deleted
        // during its own delivery.
        {"destroy-key",
         [](Fixture &, VirtualKeyboard &keyboard) {
             keyboard.keys().clear();
         },
         nullptr,
         false,
         false},
        // A Shift key in the same press switches the latch.
        {"shift",
         [](Fixture &, VirtualKeyboard &keyboard) { keyboard.toggleShift(); },
         [](Fixture &, VirtualKeyboard &keyboard) { keyboard.toggleShift(); },
         true},
    };

    for (const auto &entry : requests) {
        Fixture fixture;
        auto keyboard = fixture.keyboard();
        fixture.enableAllGroups(*keyboard);
        auto *key = fixture.addScriptKey(*keyboard, "bk", 0,
                                         RepeatCapability::Repeatable,
                                         Key(FcitxKey_BackSpace));
        key->onPress = [&]() { entry.request(fixture, *keyboard); };
        FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false,
                                     true));
        // The press itself was delivered once, and the stop request that
        // arrived inside it is not lost: this press gets no session and no
        // timer.
        FCITX_ASSERT(fixture.observations.engine ==
                     std::vector<std::string>{"bk:press"});
        FCITX_ASSERT(!keyboard->repeatActive());
        // The pressed state is left with whoever owns it now. A key deleted
        // by its own delivery, or a press whose input context is gone, is not
        // the pressed key any more.
        if (entry.pressRemainsCurrent) {
            FCITX_ASSERT(keyboard->pushingKey() == key);
        } else {
            FCITX_ASSERT(!keyboard->pushingKey());
        }
        // Undoing what the request changed does not make this press repeat:
        // the request belongs to it.
        if (entry.restore) {
            entry.restore(fixture, *keyboard);
            FCITX_ASSERT(!keyboard->repeatActive());
        }
        // A new press is a new generation and does repeat, so the stop above
        // was not a global disable. Skipped where the request removed the key
        // or the context: a new press there is not possible at all.
        if (entry.newPressRepeats) {
            // The request itself must not run again: it belongs to the first
            // press.
            key->onPress = nullptr;
            FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false,
                                         true));
            FCITX_ASSERT(keyboard->repeatActive());
        }
    }
}

// The delivery may destroy the keyboard itself, because the window that owns
// it can be rebuilt by anything a press does. Nothing after the delivery may
// use this object, and no timer may be created for the press at all.
void testDestroyedOwnerDuringFirstPress() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableAllGroups(*keyboard);
    auto *key = fixture.addScriptKey(*keyboard, "bk", 0,
                                     RepeatCapability::Repeatable,
                                     Key(FcitxKey_BackSpace));
    VirtualKeyboard *raw = keyboard.get();
    auto self = raw->watch();
    key->onPress = [&keyboard]() { keyboard.reset(); };
    FCITX_ASSERT(raw->click(fixture.context.get(), 10, 10, false, true));
    // The object is gone, and with it the session and the timer it would have
    // created. The call still returns normally.
    FCITX_ASSERT(!self.get());
    FCITX_ASSERT(!keyboard);
    FCITX_ASSERT(fixture.observations.engine ==
                 std::vector<std::string>{"bk:press"});
}

// A press started inside another press's delivery is a new generation: the
// outer call must not overwrite the pressed state and must not add a timer for
// a press that is no longer current.
void testReentrantPressDuringFirstPress() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableAllGroups(*keyboard);
    auto *outer = fixture.addScriptKey(*keyboard, "outer", 0,
                                       RepeatCapability::Repeatable,
                                       Key(FcitxKey_BackSpace));
    auto *inner = fixture.addScriptKey(*keyboard, "inner", 100,
                                       RepeatCapability::Repeatable,
                                       Key(FcitxKey_BackSpace));
    outer->onPress = [&]() {
        FCITX_ASSERT(keyboard->click(fixture.context.get(), 110, 10, false,
                                     true));
    };
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    // The inner press owns the pressed state and the repeat; the outer press
    // left no timer of its own.
    FCITX_ASSERT(keyboard->pushingKey() == inner);
    FCITX_ASSERT(keyboard->repeatActive());
    FCITX_ASSERT(fixture.observations.engine ==
                 std::vector<std::string>{"outer:press", "inner:press"});
    // One release stops the generation that is current.
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 110, 10, true, true));
    FCITX_ASSERT(!keyboard->repeatActive());
    FCITX_ASSERT(!keyboard->pushingKey());
}

// ------------------------------------------------------- with the loop -----

// Every case below runs the event loop exactly once (see Fixture::runOnce) and
// puts its observations into steps scheduled at fixed offsets. The offsets are
// chosen around the 400 ms initial delay and the 10 ms minimum period, so the
// assertions keep a wide margin and do not depend on how fast the machine is.

void testRepeatDeliversAndReleaseStops() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    fixture.addScriptKey(*keyboard, "bk", 0, RepeatCapability::Repeatable,
                         Key(FcitxKey_BackSpace));
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(keyboard->repeatActive());

    size_t started = 0;
    size_t atRelease = 0;
    fixture.runOnce(1250000, {
        // Nothing before the initial delay.
        {150000, [&]() {
             FCITX_ASSERT(fixture.observations.forwards.empty());
         }},
        // After the delay the repeats have started.
        {650000, [&]() {
             started = fixture.observations.forwards.size();
             FCITX_ASSERT(started >= 1);
         }},
        // One tick per period, not a catch-up burst: a 150 ms window at the
        // 10 ms minimum period adds at most 16 periods, and the one-shot
        // re-arm from the current time keeps it there even when the loop was
        // busy.
        {800000, [&]() {
             const size_t grew = fixture.observations.forwards.size() - started;
             FCITX_ASSERT(grew >= 1);
             FCITX_ASSERT(grew <= 25);
             // The release stops it, and the same press never restarts it.
             atRelease = fixture.observations.forwards.size();
             FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, true,
                                         true));
             FCITX_ASSERT(!keyboard->repeatActive());
         }},
        {1150000, [&]() {
             FCITX_ASSERT(fixture.observations.forwards.size() == atRelease);
         }},
    });
}

// The rate has to reach the timer. The sd-event backend coalesces a time
// source whose accuracy is 0 into its default 250 ms window, which would make
// every rate above 4/s indistinguishable; the repeat asks for an accuracy of
// one microsecond so that the period the settings layer computed is the period
// that is delivered. Measured here as a count over a known window.
void testDeliveredRateMatchesSetting() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    // 40 repeats per second correspond to a 25 ms period.
    keyboard->setRepeatSettings(sanitizeRepeatSettings(
        40, static_cast<int>(repeatGroupBit(RepeatGroup::Delete))));
    fixture.addScriptKey(*keyboard, "bk", 0, RepeatCapability::Repeatable,
                         Key(FcitxKey_BackSpace));
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));

    size_t before = 0;
    fixture.runOnce(900000, {
        // Just after the initial delay: at most a couple of periods.
        {450000, [&]() {
             before = fixture.observations.forwards.size();
             FCITX_ASSERT(before <= 3);
         }},
        {850000, [&]() {
             const size_t delivered = fixture.observations.forwards.size() - before;
             // A 400 ms window at 25 ms is 16 periods. The band is wide so
             // that a busy machine stays inside it, and it still excludes the
             // 250 ms coalescing, which would deliver 1 or 2 here.
             FCITX_ASSERT(delivered >= 8);
             FCITX_ASSERT(delivered <= 32);
         }},
    });
}

void testFocusLossStopsDelivery() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    fixture.addScriptKey(*keyboard, "bk", 0, RepeatCapability::Repeatable,
                         Key(FcitxKey_BackSpace));
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));

    size_t started = 0;
    fixture.runOnce(1150000, {
        {650000, [&]() {
             started = fixture.observations.forwards.size();
             FCITX_ASSERT(started >= 1);
             fixture.context->focusOut();
         }},
        // The next tick notices the lost focus and stops the session.
        {1050000, [&]() {
             FCITX_ASSERT(fixture.observations.forwards.size() == started);
             FCITX_ASSERT(!keyboard->repeatActive());
         }},
    });
}

void testDestroyedKeyStopsDelivery() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    fixture.addScriptKey(*keyboard, "bk", 0, RepeatCapability::Repeatable,
                         Key(FcitxKey_BackSpace));
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));

    size_t started = 0;
    fixture.runOnce(1150000, {
        {650000, [&]() {
             started = fixture.observations.forwards.size();
             FCITX_ASSERT(started >= 1);
             // A layout rebuild deletes the pressed key. The session must
             // notice that and must not touch the freed object.
             keyboard->keys().clear();
         }},
        {1050000, [&]() {
             FCITX_ASSERT(fixture.observations.forwards.size() == started);
             FCITX_ASSERT(!keyboard->repeatActive());
         }},
    });
}

void testDestroyedOwnerStopsDelivery() {
    Fixture fixture;
    {
        auto keyboard = fixture.keyboard();
        fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
        fixture.addScriptKey(*keyboard, "bk", 0, RepeatCapability::Repeatable,
                             Key(FcitxKey_BackSpace));
        FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false,
                                     true));
        FCITX_ASSERT(keyboard->repeatActive());
    }
    // The owner is gone before its first tick: the callback must never run.
    // Only the press itself was delivered; a repeat would appear in forwards.
    fixture.runOnce(700000, {});
    FCITX_ASSERT(fixture.observations.forwards.empty());
    FCITX_ASSERT(fixture.observations.engine == std::vector<std::string>{"bk:press"});
}

void testRealBackSpaceDelivery() {
    // The press half of a real NormalKey is re-delivered by the repeat: the
    // same keysym, press only, once per tick.
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    keyboard->keys().emplace_back(new BackSpaceKey());
    keyboard->keys().back()->setRegion(0, 0);
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));

    size_t atRelease = 0;
    fixture.runOnce(1150000, {
        {650000, [&]() {
             // The press itself plus at least one repeat, and no release in
             // between.
             FCITX_ASSERT(fixture.observations.count(":press") >= 2);
             FCITX_ASSERT(fixture.observations.count(":release") == 0);
             for (const auto &item : fixture.observations.forwards) {
                 FCITX_ASSERT(item == "BackSpace:press");
             }
             atRelease = fixture.observations.count(":press");
             FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, true,
                                         true));
         }},
        {1050000, [&]() {
             // Nothing was repeated after the release. The one release in the
             // list is the one this step asked for.
             FCITX_ASSERT(fixture.observations.count(":press") == atRelease);
             FCITX_ASSERT(fixture.observations.count(":release") == 1);
         }},
    });
}

void testRealTextKeyDelivery() {
    // A NumberKey whose press goes through the dedicated text-key event is
    // repeated through the same path, not through a second implementation.
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Text);
    keyboard->keys().emplace_back(new NumberKey("5"));
    keyboard->keys().back()->setRegion(0, 0);
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));

    size_t atCancel = 0;
    fixture.runOnce(1150000, {
        {650000, [&]() {
             const size_t delivered = fixture.observations.virtualEvents.size();
             FCITX_ASSERT(delivered >= 2);
             for (const auto &item : fixture.observations.virtualEvents) {
                 FCITX_ASSERT(item == "5:press");
             }
             FCITX_ASSERT(keyboard->repeatActive());
             atCancel = fixture.observations.virtualEvents.size();
             keyboard->cancelRepeat();
         }},
        {1050000, [&]() {
             FCITX_ASSERT(fixture.observations.virtualEvents.size() ==
                         atCancel);
         }},
    });
}
} // namespace

// A stop request that arrives inside a repeat delivery. The session being
// delivered is the very object such a request destroys, and this callback is
// running for it, so nothing may be read through it afterwards.
void testStopDuringRepeatTick() {
    struct Request {
        std::function<void(Fixture &, VirtualKeyboard &)> request;
    };
    const Request requests[] = {
        // The stop request itself, from any of the UI's stop points.
        {[](Fixture &, VirtualKeyboard &keyboard) { keyboard.cancelRepeat(); }},
        // The configuration layer changes while a tick is being delivered.
        {[](Fixture &, VirtualKeyboard &keyboard) {
             keyboard.setRepeatSettings(sanitizeRepeatSettings(0, -1));
         }},
        // Another input context becomes the current one.
        {[](Fixture &fixture, VirtualKeyboard &keyboard) {
             keyboard.setInputContext(fixture.other());
         }},
        // The input context goes away.
        {[](Fixture &fixture, VirtualKeyboard &) { fixture.destroyContext(); }},
        // The layout is rebuilt, so the key being delivered is deleted by its
        // own delivery.
        {[](Fixture &, VirtualKeyboard &keyboard) { keyboard.keys().clear(); }},
    };
    for (const auto &entry : requests) {
        Fixture fixture;
        auto keyboard = fixture.keyboard();
        fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
        auto *key = fixture.addScriptKey(*keyboard, "bk", 0,
                                         RepeatCapability::Repeatable,
                                         Key(FcitxKey_BackSpace));
        key->onRepeat = [&]() { entry.request(fixture, *keyboard); };
        FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false,
                                     true));
        // Long enough for many ticks at the shortest period, and exactly one
        // delivery happens: the first one stops the session it belongs to.
        fixture.runOnce(900000, {});
        FCITX_ASSERT(fixture.observations.forwards.size() == 1);
        FCITX_ASSERT(!keyboard->repeatActive());
    }
}

// The delivery of a tick may destroy the keyboard along with the session whose
// callback is running. Nothing may be touched after it and no timer may be
// re-armed.
void testDestroyedOwnerDuringRepeatTick() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    auto *key = fixture.addScriptKey(*keyboard, "bk", 0,
                                     RepeatCapability::Repeatable,
                                     Key(FcitxKey_BackSpace));
    auto self = keyboard->watch();
    key->onRepeat = [&keyboard]() { keyboard.reset(); };
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(keyboard->repeatActive());
    fixture.runOnce(700000, {});
    // One tick was delivered, the keyboard was destroyed inside it, and the
    // callback returned without touching the freed object or its timer.
    FCITX_ASSERT(!self.get());
    FCITX_ASSERT(!keyboard);
    FCITX_ASSERT(fixture.observations.forwards.size() == 1);
}

// A press started inside a repeat delivery is a new generation. The old
// callback must neither stop it nor re-arm it: from here on only the new
// press' own session decides what happens.
void testNewPressDuringRepeatTick() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    auto *old = fixture.addScriptKey(*keyboard, "old", 0,
                                     RepeatCapability::Repeatable,
                                     Key(FcitxKey_BackSpace));
    auto *fresh = fixture.addScriptKey(*keyboard, "new", 100,
                                       RepeatCapability::Repeatable,
                                       Key(FcitxKey_BackSpace));
    size_t started = 0;
    old->onRepeat = [&]() {
        // Another finger or a mouse press on a different key: the previous
        // press is released and a new one starts, both inside this callback.
        FCITX_ASSERT(keyboard->click(fixture.context.get(), 110, 10, false,
                                     true));
        ++started;
    };
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));
    FCITX_ASSERT(keyboard->repeatActive());
    fixture.runOnce(900000, {
        {650000, [&]() {
             // The new press owns the pressed state and the repeat.
             FCITX_ASSERT(keyboard->pushingKey() == fresh);
             FCITX_ASSERT(keyboard->repeatActive());
         }},
    });
    // The old key was delivered once and stopped by the new press; the new
    // key keeps repeating on its own.
    FCITX_ASSERT(started == 1);
    FCITX_ASSERT(countSuffix(fixture.observations.forwards, "old:repeat") == 1);
    FCITX_ASSERT(countSuffix(fixture.observations.forwards, "new:repeat") >= 1);
}

// Whether the IM consumes the key is not the repeat's business: a repeat
// re-runs the press half of the key's own delivery, and it must keep running
// when the IM takes every one of them.
void testConsumingEngineKeepsRepeating() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    fixture.observations.consumeKeys = true;
    keyboard->keys().emplace_back(new BackSpaceKey());
    keyboard->keys().back()->setRegion(0, 0);
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));

    size_t consumed = 0;
    fixture.runOnce(1150000, {
        {650000, [&]() {
             consumed = countSuffix(fixture.observations.engine,
                                   "BackSpace:press");
             FCITX_ASSERT(consumed >= 2);
             // Nothing reached the caller's fallback path, and the repeat did
             // not stop because of that.
             FCITX_ASSERT(fixture.observations.forwards.empty());
             FCITX_ASSERT(keyboard->repeatActive());
         }},
        {1050000, [&]() {
             FCITX_ASSERT(countSuffix(fixture.observations.engine,
                                      "BackSpace:press") > consumed);
             FCITX_ASSERT(fixture.observations.forwards.empty());
         }},
    });
}

// The same press changes hands in the middle. Consuming and not consuming must
// both keep the repeat going, and each delivery must follow whichever path the
// key takes at that moment.
void testConsumingTogglesMidRepeat() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Delete);
    fixture.observations.consumeKeys = true;
    keyboard->keys().emplace_back(new BackSpaceKey());
    keyboard->keys().back()->setRegion(0, 0);
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));

    size_t consumed = 0;
    size_t forwarded = 0;
    size_t forwardedAtSwitch = 0;
    size_t reachedEngine = 0;
    // The offsets are not multiples of the repeat period, so they never
    // coincide with a tick.
    fixture.runOnce(1250000, {
        {653000, [&]() {
             consumed = countSuffix(fixture.observations.engine,
                                   "BackSpace:press");
             FCITX_ASSERT(consumed >= 2);
             FCITX_ASSERT(fixture.observations.forwards.empty());
         }},
        // The IM stops taking the key: from here the caller's fallback path
        // runs, and the same session keeps going.
        {703000, [&]() { fixture.observations.consumeKeys = false; }},
        {903000, [&]() {
             FCITX_ASSERT(countSuffix(fixture.observations.engine,
                                      "BackSpace:press") > consumed);
             forwarded = fixture.observations.count(":press");
             FCITX_ASSERT(forwarded >= 1);
         }},
        // The IM takes the key again: the fallback path stops, the repeat does
        // not.
        // The IM takes the key again: the fallback path stops, the repeat does
        // not. Everything counted from here on is delivered while the IM is
        // taking the key, so the two lists must move apart.
        {953000, [&]() {
             fixture.observations.consumeKeys = true;
             forwardedAtSwitch = fixture.observations.count(":press");
             reachedEngine = countSuffix(fixture.observations.engine,
                                        "BackSpace:press");
         }},
        {1153000, [&]() {
             // No new fallback delivery while the IM takes the key, and the
             // repeat kept delivering to the IM all the same.
             FCITX_ASSERT(fixture.observations.count(":press") ==
                         forwardedAtSwitch);
             FCITX_ASSERT(countSuffix(fixture.observations.engine,
                                      "BackSpace:press") > reachedEngine);
             FCITX_ASSERT(keyboard->repeatActive());
         }},
    });
}

// A mark or number key without a keycode delivers through the dedicated text
// key event, which deliberately does not use the ordinary key-event path. The
// repeat must re-run exactly that path, including the fallback that belongs to
// it, and never a substitute of its own.
void testSymbolOnlyTextKeyDelivery() {
    struct KeyUnderTest {
        std::function<VirtualKey *()> make;
        const char *symbol;
        const char *text;
    };
    const KeyUnderTest keys[] = {
        {[]() { return static_cast<VirtualKey *>(new MarkKey("!", "exclam")); },
         "exclam", "!"},
        {[]() { return static_cast<VirtualKey *>(new NumberKey("5")); }, "5",
         "5"},
    };
    for (const auto &keyUnderTest : keys) {
        Fixture fixture;
        auto keyboard = fixture.keyboard();
        fixture.enableRepeat(*keyboard, RepeatGroup::Text);
        keyboard->keys().emplace_back(keyUnderTest.make());
        keyboard->keys().back()->setRegion(0, 0);
        FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false,
                                     true));

        size_t delivered = 0;
        const auto pressSuffix = std::string(keyUnderTest.symbol) + ":press";
        fixture.runOnce(1050000, {
            {650000, [&]() {
                 delivered = countSuffix(fixture.observations.virtualEvents,
                                        pressSuffix);
                 FCITX_ASSERT(delivered >= 2);
                 // The dedicated event is the whole delivery: neither the
                 // ordinary key-event path nor a UI-side commit or forward is
                 // used for a repeat.
                 FCITX_ASSERT(fixture.observations.forwards.empty());
                 // The engine-side default of the dedicated event commits its
                 // own text, for every repeat exactly as for the press.
                 FCITX_ASSERT(fixture.observations.commits.size() == delivered);
                 for (const auto &commit : fixture.observations.commits) {
                     FCITX_ASSERT(commit == keyUnderTest.text);
                 }
             }},
            {950000, [&]() {
                 FCITX_ASSERT(countSuffix(fixture.observations.virtualEvents,
                                          pressSuffix) > delivered);
             }},
        });
    }
}

// A cursor key is not text and has nothing to commit: its press half is an
// ordinary key event, and the repeat re-delivers that same key event through
// the same path.
void testCursorKeyDelivery() {
    Fixture fixture;
    auto keyboard = fixture.keyboard();
    fixture.enableRepeat(*keyboard, RepeatGroup::Cursor);
    keyboard->keys().emplace_back(new UpKey());
    keyboard->keys().back()->setRegion(0, 0);
    FCITX_ASSERT(keyboard->click(fixture.context.get(), 10, 10, false, true));

    size_t forwarded = 0;
    fixture.runOnce(1050000, {
        {650000, [&]() {
             forwarded = fixture.observations.count(":press");
             FCITX_ASSERT(forwarded >= 2);
             FCITX_ASSERT(countSuffix(fixture.observations.engine,
                                      "Up:press") >= 2);
             // Not text: nothing is ever committed for a cursor key.
             FCITX_ASSERT(fixture.observations.commits.empty());
             FCITX_ASSERT(fixture.observations.virtualEvents.empty());
         }},
        {950000, [&]() {
             FCITX_ASSERT(fixture.observations.count(":press") > forwarded);
         }},
    });
}

// The case list. The forked mode below is the default; --in-process runs one
// named case in this process instead of in a child. A forked case ends with
// _exit(), so the leak sanitizer never sees the destructors of the Instance,
// the keyboard and the keys; --in-process is how those destructors and the
// leak check are actually exercised.
struct TestCase {
    const char *name;
    void (*body)();
};

const TestCase testCases[] = {
    {"touch-sequence", testTouchSequence},
    {"touch-dispatcher", testTouchDispatcher},
    {"rate-zero", testRateZeroStartsNothing},
    {"capability-gate", testCapabilityGate},
    {"group-gate", testGroupGate},
    {"display-side-gate", testDisplaySideGate},
    {"shift-latch-gate", testShiftLatchGate},
    {"state-switch-keys-never-repeat", testStateSwitchKeysNeverRepeat},
    {"release-and-stop-apis", testReleaseAndStopApis},
    {"real-key-capabilities", testRealKeyCapabilities},
    {"motion-outside-pressed-key", testMotionOutsidePressedKey},
    {"stop-during-first-press", testStopDuringFirstPress},
    {"destroyed-owner-during-first-press",
     testDestroyedOwnerDuringFirstPress},
    {"reentrant-press-during-first-press",
     testReentrantPressDuringFirstPress},
    {"repeat-delivers-and-release-stops",
     testRepeatDeliversAndReleaseStops},
    {"delivered-rate-matches-setting", testDeliveredRateMatchesSetting},
    {"focus-loss-stops-delivery", testFocusLossStopsDelivery},
    {"destroyed-key-stops-delivery", testDestroyedKeyStopsDelivery},
    {"destroyed-owner-stops-delivery", testDestroyedOwnerStopsDelivery},
    {"stop-during-repeat-tick", testStopDuringRepeatTick},
    {"destroyed-owner-during-repeat-tick",
     testDestroyedOwnerDuringRepeatTick},
    {"new-press-during-repeat-tick", testNewPressDuringRepeatTick},
    {"real-backspace-delivery", testRealBackSpaceDelivery},
    {"real-text-key-delivery", testRealTextKeyDelivery},
    {"consuming-engine-keeps-repeating", testConsumingEngineKeepsRepeating},
    {"consuming-toggles-mid-repeat", testConsumingTogglesMidRepeat},
    {"symbol-only-text-key-delivery", testSymbolOnlyTextKeyDelivery},
    {"cursor-key-delivery", testCursorKeyDelivery},
};

int main(int argc, char **argv) {
    testPolicy();
    std::cout << "case: policy" << std::endl;

    const std::string inProcessOption = "--in-process";
    if (argc == 3 && inProcessOption == argv[1]) {
        for (const auto &testCase : testCases) {
            if (std::string(argv[2]) == testCase.name) {
                std::cout << "case: " << testCase.name << std::endl;
                testCase.body();
                std::cout << "key-repeat case passed: " << testCase.name
                          << std::endl;
                return 0;
            }
        }
        std::cerr << "no such case: " << argv[2] << std::endl;
        return 1;
    }
    FCITX_ASSERT(argc == 1);

    for (const auto &testCase : testCases) {
        runCase(testCase.name, testCase.body);
    }

    std::cout << "key-repeat tests passed" << std::endl;
    return 0;
}
