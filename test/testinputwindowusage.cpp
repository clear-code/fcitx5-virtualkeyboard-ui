/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
// Reuse the isolated mock Mozc engine and contexts, not its test entry point.
#define main mozcKeyboardUnitTests
#include "testkeyboardmozc.cpp"
#undef main
#include "classicui.h"
#include "inputwindow.h"

namespace fcitx::virtualkeyboardui {
FCITX_DEFINE_LOG_CATEGORY(classicui_logcategory, "classicui");

// Headless host: no backend, config IO, addon discovery or display connection.
// InputWindow, VirtualKeyboard and key-event dispatch are production code.
ClassicUI::ClassicUI(Instance *instance) : instance_(instance) {
    suspended_ = false;
}
ClassicUI::~ClassicUI() = default;
const Configuration *ClassicUI::getConfig() const { return &config_; }
const Configuration *ClassicUI::getSubConfig(const std::string &) const { return nullptr; }
void ClassicUI::setSubConfig(const std::string &, const RawConfig &) {}
void ClassicUI::suspend() { suspended_ = true; }
void ClassicUI::resume() { suspended_ = false; }
void ClassicUI::update(UserInterfaceComponent, InputContext *) {}
void ClassicUI::reloadConfig() {}
void ClassicUI::reloadTheme() {}
void ClassicUI::updateRepeatSettings() {}
std::vector<unsigned char> ClassicUI::labelIcon(const std::string &, unsigned int) { return {}; }
bool ClassicUI::preferTextIcon() const { return false; }
bool ClassicUI::showLayoutNameInIcon() const { return false; }
} // namespace fcitx::virtualkeyboardui

namespace {
class CountingCandidate : public CandidateWord {
public:
    explicit CountingCandidate(int &count) : CandidateWord(Text("日本")), count_(count) {}
    void select(InputContext *) const override { ++count_; }
private:
    int &count_;
};

class Window : public InputWindow {
public:
    Window(ClassicUI *parent, bool paired) : InputWindow(parent), paired_(paired) {}
    bool repeatInputAllowed() const override { return paired_; }
    bool pending() const { return usageBackRequested_; }
    void attach(InputContext *context) {
        update(context);
        candidateRegions_.clear();
        Rect region;
        region.setPosition(0, 0).setSize(60, 50);
        candidateRegions_.push_back(region);
        for (auto &key : keyboard_->keys()) key->setRegion(-1000, -1000);
    }
    void moveKeyUnderTap(const std::string &label = "q") {
        for (auto &key : keyboard_->keys()) {
            if (std::string(key->label(keyboard_.get())) == label) {
                key->setRegion(0, 0);
                return;
            }
        }
        FCITX_ASSERT(false);
    }
    VirtualKeyboard &keyboard() { return *keyboard_; }
private:
    bool paired_;
};
} // namespace

int main() {
    Fixture fixture;
    fixture.observations.consume = true;
    ClassicUI parent(fixture.instance.get());
    Window paired(&parent, true);
    Window pressOnly(&parent, false);
    int selections = 0;
    const auto ordinary = [&](InputContext *context) {
        auto list = std::make_unique<CommonCandidateList>();
        list->append<CountingCandidate>(selections);
        context->inputPanel().setCandidateList(std::move(list));
    };
    const auto usage = [&](Window &window, InputContext *context) {
        auto list = std::make_unique<DisplayOnlyCandidateList>();
        list->setContent(std::vector<std::string>{"用例の説明"});
        context->inputPanel().setCandidateList(std::move(list));
        window.attach(context);
        fixture.observations.clear();
    };
    Window *active = &paired;
    bool reflowTyping = false;
    // Reflow synchronously in the mock IM pipeline; its engine records Escape.
    auto reflow = fixture.instance->watchEvent(
        EventType::InputContextKeyEvent, EventWatcherPhase::PreInputMethod,
        [&](Event &event) {
            auto &key = static_cast<KeyEvent &>(event);
            if (key.key().sym() == FcitxKey_Escape && !key.isRelease()) {
                ordinary(key.inputContext());
                active->attach(key.inputContext());
                active->moveKeyUnderTap();
            }
            if (reflowTyping && key.key().sym() == FcitxKey_w &&
                !key.isRelease()) {
                ordinary(key.inputContext());
                active->attach(key.inputContext());
            }
        });

    usage(paired, fixture.context.get());
    paired.click(10, 10, false);
    FCITX_ASSERT(fixture.observations.engineKeys ==
                 std::vector<std::string>{"Escape:press"});
    FCITX_ASSERT(paired.pending());
    paired.click(10, 10, true);
    FCITX_ASSERT(fixture.observations.engineKeys.size() == 1);
    FCITX_ASSERT(selections == 0 && !paired.pending());
    // Move keys away: the next normal candidate tap must still select.
    paired.attach(fixture.context.get());
    paired.click(10, 10, false);
    FCITX_ASSERT(selections == 1);

    active = &pressOnly;
    usage(pressOnly, fixture.context.get());
    pressOnly.click(10, 10);
    FCITX_ASSERT(!pressOnly.pending());
    pressOnly.attach(fixture.context.get());
    pressOnly.click(10, 10);
    FCITX_ASSERT(selections == 2);

    active = &paired;
    // Focus/suspend stop paths call cancelKeyRepeat; stale state must clear.
    usage(paired, fixture.context.get());
    paired.click(10, 10);
    FCITX_ASSERT(paired.pending());
    fixture.context->focusOut();
    paired.cancelKeyRepeat();
    FCITX_ASSERT(!paired.pending());
    fixture.context->focusIn();
    paired.attach(fixture.context.get());
    paired.click(10, 10);
    FCITX_ASSERT(selections == 3);

    usage(paired, fixture.context.get());
    paired.click(10, 10);
    fixture.context->focusOut();
    fixture.second->focusIn();
    ordinary(fixture.second.get());
    paired.attach(fixture.second.get());
    FCITX_ASSERT(!paired.pending());
    paired.click(10, 10);
    FCITX_ASSERT(selections == 4);

    usage(paired, fixture.second.get());
    paired.click(10, 10);
    paired.update(nullptr);
    FCITX_ASSERT(!paired.pending() && !paired.visible());
    paired.attach(fixture.second.get());
    paired.click(10, 10);
    FCITX_ASSERT(selections == 5);

    usage(paired, fixture.second.get());
    paired.click(10, 10);
    parent.suspend();
    paired.update(fixture.second.get());
    FCITX_ASSERT(!paired.pending() && !paired.visible());
    parent.resume();
    paired.attach(fixture.second.get());
    paired.click(10, 10);
    FCITX_ASSERT(selections == 6);

    fixture.second->inputPanel().setCandidateList(nullptr);
    paired.attach(fixture.second.get());
    paired.moveKeyUnderTap();
    fixture.observations.clear();
    paired.click(10, 10, false);
    paired.click(10, 10, true);
    FCITX_ASSERT(fixture.observations.engineKeys ==
                 std::vector<std::string>{"q:press", "q:release"});

    // A key press may expose candidates at the same coordinates before it
    // returns. That press and its release still belong to the keyboard.
    for (auto *window : {&paired, &pressOnly}) {
        active = window;
        reflowTyping = true;
        fixture.second->inputPanel().setCandidateList(nullptr);
        window->attach(fixture.second.get());
        window->moveKeyUnderTap("w");
        fixture.observations.clear();
        const int before = selections;
        window->click(10, 10, false);
        FCITX_ASSERT(selections == before) << "key press selected a candidate";
        if (window->repeatInputAllowed()) {
            window->click(10, 10, true);
            FCITX_ASSERT(selections == before) << "key release selected a candidate";
        }
        reflowTyping = false;
        window->moveKeyUnderTap("a");
        window->click(10, 10, false);
        FCITX_ASSERT(selections == before);
        if (window->repeatInputAllowed()) window->click(10, 10, true);
        // A subsequent deliberate candidate press remains selectable.
        window->attach(fixture.second.get());
        window->click(10, 10, false);
        FCITX_ASSERT(selections == before + 1);
    }
    std::cout << "InputWindow usage press/release and lifecycle checks passed\n";
}
