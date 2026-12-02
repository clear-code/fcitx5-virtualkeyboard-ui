/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include "virtualkeyboardselection.h"
#include "virtualkeyboardcustom.h"
#include "virtualkeyboardus.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <type_traits>
#include <unistd.h>

using fcitx::InputMethodGroupItem;
using fcitx::RawConfig;
using fcitx::StandardPath;
using namespace fcitx::virtualkeyboardui;
namespace filesystem = std::filesystem;

namespace {

class Environment {
public:
    void set(const std::string &name, const std::string &value) {
        const char *old = std::getenv(name.c_str());
        saved_.push_back({name, old ? std::optional<std::string>(old) : std::nullopt});
        FCITX_ASSERT(::setenv(name.c_str(), value.c_str(), 1) == 0);
    }
    ~Environment() {
        for (auto it = saved_.rbegin(); it != saved_.rend(); ++it) {
            if (it->second) ::setenv(it->first.c_str(), it->second->c_str(), 1);
            else ::unsetenv(it->first.c_str());
        }
    }
private:
    std::vector<std::pair<std::string, std::optional<std::string>>> saved_;
};

class Tree {
public:
    Tree() {
        char pattern[] = "/tmp/opencode/keyboard-evaluation.XXXXXX";
        const auto *directory = ::mkdtemp(pattern);
        FCITX_ASSERT(directory);
        root = directory;
        user = root + "/user";
        system = root + "/system";
        for (const auto *name : {"HOME", "XDG_DATA_HOME", "XDG_DATA_DIRS", "XDG_CONFIG_HOME",
                 "XDG_CONFIG_DIRS", "FCITX_CONFIG_HOME", "FCITX_CONFIG_DIRS",
                 "XDG_CACHE_HOME", "XDG_RUNTIME_DIR", "FCITX_ADDON_DIRS", "TMPDIR"}) {
            const auto path = root + "/" + name;
            filesystem::create_directories(path);
            environment_.set(name, path);
        }
        filesystem::create_directories(user + "/virtualkeyboardui");
        filesystem::create_directories(system);
        environment_.set("FCITX_DATA_HOME", user);
        environment_.set("FCITX_DATA_DIRS", system);
    }
    ~Tree() {
        std::error_code error;
        filesystem::remove_all(root, error);
        FCITX_ASSERT(!error);
    }
    std::string write(const std::string &name, const std::string &text) {
        const auto path = user + "/virtualkeyboardui/" + name;
        std::ofstream file(path, std::ios::binary);
        file.write(text.data(), text.size());
        file.close();
        FCITX_ASSERT(file.good());
        return path;
    }
    std::string good(const std::string &name = "good.json") {
        std::ifstream file(VIRTUALKEYBOARDUI_TEST_DIR "custom-minimal.json", std::ios::binary);
        FCITX_ASSERT(file.good());
        const std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        return write(name, data);
    }
    std::string root, user, system;
private:
    Environment environment_;
};

InputMethodGroupItem im(const std::string &name, const std::string &layout = {}) {
    InputMethodGroupItem item(name);
    item.setLayout(layout);
    return item;
}

RawConfig binding(const std::string &name = "custom-a", const std::string &layout = "good.json",
                  const std::string &group = "Group") {
    RawConfig config;
    config.setValueByPath(group + "/Name", name);
    config.setValueByPath(group + "/Layout", layout);
    return config;
}

struct Counts {
    int customCalls = 0, builtinCalls = 0;
    int customCreated = 0, customDestroyed = 0;
    int builtinCreated = 0, builtinDestroyed = 0, builtinPrepared = 0;
    std::vector<std::string> customPaths;
    std::vector<fcitx::TrackableObjectReference<CustomKeyboard>> customLives;
};

class DestructionKey : public VirtualKey {
public:
    explicit DestructionKey(int &destroyed) : destroyed_(destroyed) {}
    ~DestructionKey() override { ++destroyed_; }
    const char *label(VirtualKeyboard *) const override { return "tracked"; }
    void click(VirtualKeyboard *, fcitx::InputContext *, bool) override {}
private:
    int &destroyed_;
};

// Decorate the REAL selector's returned object, not its selection algorithm.
// This counts discarded hasFound=false Nulls as well as successful built-ins.
class TrackedBuiltin : public I18nKeyboard {
public:
    TrackedBuiltin(std::unique_ptr<I18nKeyboard> original, Counts &counts)
        : original_(std::move(original)), counts_(counts) { ++counts_.builtinCreated; }
    ~TrackedBuiltin() override {
        keys_.clear(); // Before the delegate that may own borrowed strings.
        ++counts_.builtinDestroyed;
    }
    KeyboardType type() const override { return original_->type(); }
    const char *label() const override { return original_->label(); }
    const std::string languageCode() const override { return original_->languageCode(); }
    void updateKeys() override {
        ++counts_.builtinPrepared;
        original_->updateKeys();
        keys_ = std::move(original_->keys());
        original_->keys().clear();
    }
private:
    std::unique_ptr<I18nKeyboard> original_;
    Counts &counts_;
};

KeyboardSelectionFactories observed(Counts &counts) {
    KeyboardSelectionFactories factories;
    auto realCustom = factories.custom;
    auto realBuiltin = factories.builtin;
    factories.custom = [&, realCustom](const std::string &path) {
        ++counts.customCalls;
        counts.customPaths.push_back(path);
        auto keyboard = realCustom(path);
        if (keyboard) {
            ++counts.customCreated;
            auto *custom = dynamic_cast<CustomKeyboard *>(keyboard.get());
            FCITX_ASSERT(custom);
            counts.customLives.push_back(custom->watch());
            keyboard->keys().emplace_back(new DestructionKey(counts.customDestroyed));
        }
        return keyboard;
    };
    factories.builtin = [&, realBuiltin](std::vector<InputMethodGroupItem> &items) {
        ++counts.builtinCalls;
        auto candidate = realBuiltin(items); // Owns even hasFound=false's Null.
        if (candidate.keyboard) {
            candidate.keyboard = std::make_unique<TrackedBuiltin>(std::move(candidate.keyboard), counts);
        }
        return candidate;
    };
    return factories;
}

const SelectionReplace &replace(const KeyboardSelectionEvaluation &evaluation) {
    FCITX_ASSERT(std::holds_alternative<SelectionReplace>(evaluation.result.value()));
    const auto &result = std::get<SelectionReplace>(evaluation.result.value());
    FCITX_ASSERT(result.keyboard && !result.keyboard->keys().empty());
    return result;
}

void unavailable(const KeyboardSelectionEvaluation &evaluation) {
    FCITX_ASSERT(std::holds_alternative<SelectionUnavailable>(evaluation.result.value()));
}

void reuse(const KeyboardSelectionEvaluation &evaluation, const KeyboardSelectionIdentity &identity) {
    FCITX_ASSERT(std::holds_alternative<SelectionReuse>(evaluation.result.value()));
    FCITX_ASSERT(std::get<SelectionReuse>(evaluation.result.value()).identity == identity);
}

bool issue(const KeyboardSelectionEvaluation &evaluation, LayoutIssue value) {
    return std::any_of(evaluation.diagnostics.begin(), evaluation.diagnostics.end(),
        [=](const LayoutDiagnostic &diagnostic) { return diagnostic.issue == value; });
}

int cases = 0;
template <typename Test>
void test(Test body) {
    Tree tree;
    StandardPath paths(true, false);
    FCITX_ASSERT(paths.userDirectory(StandardPath::Type::PkgData) == tree.user);
    FCITX_ASSERT((paths.directories(StandardPath::Type::PkgData) == std::vector<std::string>{tree.system}));
    Counts counts;
    auto factories = observed(counts);
    body(tree, paths, counts, factories);
    FCITX_ASSERT(counts.customCreated == counts.customDestroyed);
    FCITX_ASSERT(counts.builtinCreated == counts.builtinDestroyed);
    for (const auto &life : counts.customLives) FCITX_ASSERT(!life.get());
    ++cases;
}

} // namespace

int main() {
    static_assert(!std::is_copy_constructible_v<KeyboardSelectionResult>);
    static_assert(std::is_nothrow_move_constructible_v<KeyboardSelectionResult>);
    test([](auto &tree, const auto &paths, auto &counts, const auto &factories) {
        const auto path = tree.good();
        auto evaluation = evaluateKeyboardSelection(binding("keyboard-us"), paths, "Group",
            {im("keyboard-us")}, std::nullopt, factories);
        const auto &result = replace(evaluation);
        FCITX_ASSERT(result.keyboard->type() == KeyboardType::Custom);
        FCITX_ASSERT((std::get<LayoutCandidate>(result.identity) == LayoutCandidate{"Group", "keyboard-us", path}));
        FCITX_ASSERT(counts.customCalls == 1 && counts.builtinCalls == 0);
    });
    // Syntax and metadata failure both fall through to the real built-in selector.
    for (const std::string data : {"not json", "[]"}) {
        test([&](auto &tree, const auto &paths, auto &counts, const auto &factories) {
            tree.write("bad.json", data);
            auto evaluation = evaluateKeyboardSelection(binding("keyboard-us", "bad.json"), paths, "Group",
                {im("keyboard-us")}, std::nullopt, factories);
            FCITX_ASSERT(replace(evaluation).keyboard->type() == KeyboardType::Us);
            FCITX_ASSERT(counts.customCalls == 1 && counts.builtinCalls == 1 && counts.builtinPrepared == 1);
            FCITX_ASSERT(issue(evaluation, LayoutIssue::FactoryRejected));
        });
    }
    // Direct-list tests, NOT a new multi-binding INI format.
    test([](auto &tree, const auto &, auto &counts, const auto &factories) {
        const auto bad = tree.write("bad.json", "[]");
        const auto good = tree.good();
        LayoutCandidates candidates;
        candidates.groupSettings = {{"Group", "custom-a", bad}, {"Group", "custom-b", good}};
        auto evaluation = evaluateLayoutCandidates(candidates, "Group", {im("custom-a"), im("custom-b")},
                                                   std::nullopt, factories);
        FCITX_ASSERT(std::get<LayoutCandidate>(replace(evaluation).identity).canonicalPath == good);
        FCITX_ASSERT((counts.customPaths == std::vector<std::string>{bad, good}));
        FCITX_ASSERT(counts.builtinCalls == 0);
    });
    test([](auto &tree, const auto &, auto &counts, const auto &factories) {
        const auto bad = tree.write("bad.json", "[]");
        const auto good = tree.good();
        LayoutCandidates candidates;
        candidates.groupSettings = {{"Group", "custom-a", bad}, {"Group", "custom-a", bad},
                                    {"Group", "custom-b", bad}};
        candidates.explicitLayouts = {{"Group", "custom-a", bad}, {"Group", "custom-b", good}};
        auto evaluation = evaluateLayoutCandidates(candidates, "Group", {im("custom-a"), im("custom-b")},
                                                   std::nullopt, factories);
        FCITX_ASSERT(replace(evaluation).keyboard->type() == KeyboardType::Custom);
        FCITX_ASSERT((counts.customPaths == std::vector<std::string>{bad, good}));
        FCITX_ASSERT(counts.builtinCalls == 1 && counts.builtinDestroyed == 1);
    });
    test([](auto &tree, const auto &paths, auto &counts, const auto &factories) {
        const auto good = tree.good();
        auto evaluation = evaluateKeyboardSelection(RawConfig(), paths, "Group", {im("keyboard-us", good)},
                                                    std::nullopt, factories);
        FCITX_ASSERT(replace(evaluation).keyboard->type() == KeyboardType::Us);
        FCITX_ASSERT(counts.customCalls == 0 && counts.builtinCalls == 1);
    });
    test([](auto &tree, const auto &paths, auto &counts, const auto &factories) {
        tree.good();
        auto evaluation = evaluateKeyboardSelection(RawConfig(), paths, "Group", {im("custom-a", "good.json")},
                                                    std::nullopt, factories);
        FCITX_ASSERT(replace(evaluation).keyboard->type() == KeyboardType::Custom);
        FCITX_ASSERT(counts.customCalls == 1 && counts.builtinCalls == 1 && counts.builtinDestroyed == 1);
    });
    test([](auto &tree, const auto &paths, auto &counts, const auto &factories) {
        tree.write("bad.json", "[]");
        tree.write("other.json", "{");
        auto evaluation = evaluateKeyboardSelection(binding("custom-a", "bad.json"), paths, "Group",
            {im("custom-a"), im("custom-b", "other.json")}, std::nullopt, factories);
        unavailable(evaluation);
        FCITX_ASSERT(counts.customCalls == 2 && counts.customCreated == 0 && counts.builtinDestroyed == 1);
    });
    // Observe only caller-held current objects: the evaluator never owns them.
    for (bool changeContents : {false, true}) {
        test([=](auto &tree, const auto &paths, auto &counts, const auto &factories) {
            const auto path = tree.good();
            auto currentKeyboard = CustomKeyboard::create(path);
            FCITX_ASSERT(currentKeyboard && currentKeyboard->switchMode());
            auto *address = currentKeyboard.get();
            auto key = currentKeyboard->keys()[0]->watch();
            const KeyboardSelectionIdentity identity = LayoutCandidate{"Group", "custom-a", path};
            const std::optional<KeyboardSelectionIdentity> current = identity;
            if (changeContents) tree.write("good.json", "now invalid JSON");
            auto evaluation = evaluateKeyboardSelection(binding(), paths, "Group", {im("custom-a")}, current, factories);
            reuse(evaluation, identity);
            FCITX_ASSERT(current && *current == identity);
            FCITX_ASSERT(currentKeyboard.get() == address && currentKeyboard->mode() == 1 && key.get());
            FCITX_ASSERT(counts.customCalls == 0 && counts.builtinCalls == 0);
        });
    }
    // Each Custom identity component independently forces a new candidate.
    for (int changed = 0; changed < 3; ++changed) {
        test([=](auto &tree, const auto &paths, auto &counts, const auto &factories) {
            const auto path = tree.good();
            tree.good("other.json");
            auto old = CustomKeyboard::create(path);
            FCITX_ASSERT(old && old->switchMode());
            auto key = old->keys()[0]->watch();
            const std::optional<KeyboardSelectionIdentity> current = LayoutCandidate{"Group", "custom-a", path};
            const std::string group = changed == 0 ? "Other" : "Group";
            const std::string name = changed == 1 ? "custom-b" : "custom-a";
            const std::string layout = changed == 2 ? "other.json" : "good.json";
            auto evaluation = evaluateKeyboardSelection(binding(name, layout, group), paths, group,
                {im(name)}, current, factories);
            FCITX_ASSERT(replace(evaluation).identity == KeyboardSelectionIdentity(LayoutCandidate{
                group, name, tree.user + "/virtualkeyboardui/" + layout}));
            FCITX_ASSERT(counts.customCalls == 1 && old->mode() == 1 && key.get());
        });
    }
    for (bool direct : {false, true}) {
        test([=](auto &tree, const auto &paths, auto &counts, const auto &factories) {
            const auto path = tree.good();
            auto old = CustomKeyboard::create(path);
            FCITX_ASSERT(old);
            auto key = old->keys()[0]->watch();
            const std::optional<KeyboardSelectionIdentity> current = LayoutCandidate{"Group", "custom-a", path};
            auto candidates = collectLayoutCandidates(binding(), paths, "Group", {im("custom-a")});
            filesystem::remove(path);
            auto evaluation = direct
                ? evaluateLayoutCandidates(candidates, "Group", {im("custom-a")}, current, factories)
                : evaluateKeyboardSelection(binding(), paths, "Group", {im("custom-a")}, current, factories);
            unavailable(evaluation);
            FCITX_ASSERT(issue(evaluation, LayoutIssue::PathMissing));
            FCITX_ASSERT(counts.customCalls == 0 && key.get());
        });
    }
    test([](auto &tree, const auto &paths, auto &counts, const auto &factories) {
        const auto path = tree.good();
        tree.write("layouts.conf", "[Group]\nName=custom-a\nLayout=good.json\n");
        auto config = readLayoutConfiguration(paths);
        const auto initial = collectLayoutCandidates(config.config, paths, "Group", {im("custom-a")});
        FCITX_ASSERT(initial.groupSettings.size() == 1);
        auto old = CustomKeyboard::create(path);
        auto key = old->keys()[0]->watch();
        const std::optional<KeyboardSelectionIdentity> current = initial.groupSettings[0];
        filesystem::remove(tree.user + "/virtualkeyboardui/layouts.conf");
        auto removed = readLayoutConfiguration(paths);
        auto evaluation = evaluateKeyboardSelection(removed.config, paths, "Group", {im("custom-a")}, current, factories);
        unavailable(evaluation);
        FCITX_ASSERT(counts.customCalls == 0 && key.get());
    });
    test([](auto &, const auto &paths, auto &counts, const auto &factories) {
        UsKeyboard old;
        old.updateKeys();
        auto key = old.keys()[0]->watch();
        const KeyboardSelectionIdentity identity = BuiltinKeyboardIdentity{KeyboardType::Us};
        auto evaluation = evaluateKeyboardSelection(RawConfig(), paths, "Group", {im("keyboard-us")}, identity, factories);
        reuse(evaluation, identity);
        FCITX_ASSERT(key.get() && counts.builtinDestroyed == 1 && counts.builtinPrepared == 0);
    });
    test([](auto &, const auto &paths, auto &counts, const auto &factories) {
        auto evaluation = evaluateKeyboardSelection(RawConfig(), paths, "Group",
            {im("keyboard-us"), im("pinyin")}, std::nullopt, factories);
        FCITX_ASSERT(replace(evaluation).keyboard->type() == KeyboardType::Pinyin);
        FCITX_ASSERT(counts.builtinCalls == 1);
    });
    for (int invalid = 0; invalid < 7; ++invalid) {
        test([=](auto &tree, const auto &, auto &counts, const auto &factories) {
            const auto path = tree.good();
            LayoutCandidate candidate{"Group", "custom-a", path};
            if (invalid == 0) candidate.groupName = "Other";
            if (invalid == 1) candidate.inputMethodName.clear();
            if (invalid == 2) candidate.inputMethodName = std::string("custom-a\0suffix", 15);
            if (invalid == 3) candidate.inputMethodName = "not-in-group";
            if (invalid == 4) candidate.canonicalPath = "relative.json";
            if (invalid == 5) candidate.canonicalPath += std::string("\0suffix", 7);
            if (invalid == 6) candidate.canonicalPath = tree.user;
            LayoutCandidates candidates;
            candidates.groupSettings.push_back(candidate);
            auto evaluation = evaluateLayoutCandidates(candidates, "Group", {im("custom-a")}, std::nullopt, factories);
            unavailable(evaluation);
            FCITX_ASSERT(!evaluation.diagnostics.empty() && counts.customCalls == 0);
        });
    }
    for (const auto &group : std::initializer_list<std::string>{"", std::string("Group\0suffix", 12)}) {
        test([&](auto &, const auto &paths, auto &counts, const auto &factories) {
            auto evaluation = evaluateKeyboardSelection(RawConfig(), paths, group,
                {im("keyboard-us")}, std::nullopt, factories);
            unavailable(evaluation);
            FCITX_ASSERT(counts.customCalls == 0 && counts.builtinCalls == 0);
        });
    }
    test([](auto &tree, const auto &, auto &counts, const auto &factories) {
        const auto path = tree.good();
        LayoutCandidates candidates;
        candidates.groupSettings = {{"Group", "custom-a", path}};
        auto evaluation = evaluateLayoutCandidates(candidates, "Group",
            {im(""), im(std::string("custom-a\0suffix", 15))}, std::nullopt, factories);
        unavailable(evaluation);
        FCITX_ASSERT(counts.customCalls == 0);
    });
    test([](auto &tree, const auto &paths, auto &counts, const auto &factories) {
        tree.good();
        KeyboardSelectionIdentity builtin = BuiltinKeyboardIdentity{KeyboardType::Custom};
        KeyboardSelectionIdentity emptyCustom = LayoutCandidate{};
        FCITX_ASSERT(!(builtin == emptyCustom));
        auto evaluation = evaluateKeyboardSelection(binding(), paths, "Group", {im("custom-a")}, builtin, factories);
        FCITX_ASSERT(replace(evaluation).keyboard->type() == KeyboardType::Custom && counts.customCalls == 1);
    });
    test([](auto &tree, const auto &paths, auto &counts, const auto &factories) {
        tree.good();
        auto evaluation = evaluateKeyboardSelection(binding(), paths, "Group", {im("custom-a")}, std::nullopt, factories);
        auto *address = replace(evaluation).keyboard.get();
        auto life = counts.customLives.back();
        KeyboardSelectionResult moved(std::move(evaluation.result));
        unavailable(evaluation);
        FCITX_ASSERT(std::get<SelectionReplace>(moved.value()).keyboard.get() == address && life.get());
        KeyboardSelectionResult assigned;
        assigned = std::move(moved);
        FCITX_ASSERT(std::holds_alternative<SelectionUnavailable>(moved.value()));
        FCITX_ASSERT(std::get<SelectionReplace>(assigned.value()).keyboard.get() == address);
        assigned = KeyboardSelectionResult();
        FCITX_ASSERT(!life.get() && counts.customDestroyed == 1);
    });
    test([](auto &tree, const auto &paths, auto &counts, const auto &factories) {
        const auto target = tree.good("target"); // Canonical target has no .json suffix.
        const auto other = tree.good("other-target");
        const auto link = tree.user + "/virtualkeyboardui/alias.json";
        filesystem::create_symlink(target, link);
        auto config = binding("custom-a", "alias.json");
        auto first = evaluateKeyboardSelection(config, paths, "Group", {im("custom-a")}, std::nullopt, factories);
        const auto identity = replace(first).identity;
        auto same = evaluateKeyboardSelection(config, paths, "Group", {im("custom-a")}, identity, factories);
        reuse(same, identity);
        FCITX_ASSERT(counts.customCalls == 1 && counts.customPaths[0] == target);
        filesystem::remove(link);
        filesystem::create_symlink(other, link);
        auto changed = evaluateKeyboardSelection(config, paths, "Group", {im("custom-a")}, identity, factories);
        FCITX_ASSERT(std::get<LayoutCandidate>(replace(changed).identity).canonicalPath == other);
        FCITX_ASSERT(counts.customCalls == 2);
    });
    test([](auto &, const auto &paths, auto &counts, const auto &factories) {
        const KeyboardSelectionIdentity identity = BuiltinKeyboardIdentity{KeyboardType::Us};
        auto evaluation = evaluateKeyboardSelection(RawConfig(), paths, "Group", {im("keyboard-us")}, identity, factories);
        reuse(evaluation, identity);
        KeyboardSelectionResult moved(std::move(evaluation.result));
        unavailable(evaluation);
        FCITX_ASSERT(std::holds_alternative<SelectionReuse>(moved.value()));
        KeyboardSelectionResult empty;
        KeyboardSelectionResult emptyMoved(std::move(empty));
        FCITX_ASSERT(std::holds_alternative<SelectionUnavailable>(empty.value()));
        FCITX_ASSERT(std::holds_alternative<SelectionUnavailable>(emptyMoved.value()));
        FCITX_ASSERT(counts.builtinDestroyed == 1);
    });
    std::cout << "Keyboard candidate evaluation: " << cases << " cases passed\n";
    return 0;
}
