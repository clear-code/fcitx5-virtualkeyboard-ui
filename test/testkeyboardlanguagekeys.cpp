/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Contract test for the constructor preconditions that the strict language
 * loader (loadLayerStrict -> validateLanguageKeyRows -> languageKeyMembers)
 * checks before generating Pinyin and Chewing specific keys. Headless: a
 * temporary
 * JSON file and the loader only. No language keyboard is connected yet, so
 * the probe calls loadLayerStrict() directly with a test-side allowed-class
 * set, the same derivation pattern as FetchProbe in testkeyboardfetch.cpp.
 *
 * Only generation is checked here. click()/label() behaviour that needs a
 * PinyinKeyboard or ChewingKeyboard state (candidate selection, preedit,
 * mode and toggle switching) is checked when those languages are connected.
 * The rejection of these classes by the US and Custom allowed-class sets is
 * production behaviour and stays covered by testkeyboardus.cpp and
 * testkeyboardcustom.cpp; case "class gate" below only re-checks that the
 * gate itself still runs before any member check.
 *
 * The empty-string decisions asserted here follow the constructors:
 * ChewingNumberKey needs a non-empty label and keyName (NULL would reach
 * std::string, and an empty name_ dispatches "None" instead of the number
 * that candidate selection relies on), ChewingNumPadKey needs a non-empty
 * label (it is the commit text and the key name), and the argument-free
 * switch/space/enter/toggle keys require no members at all because their
 * constructors take nothing and override label().
 */
#include "virtualkeygeneral.h"
#include "virtualkeyboardchewing.h"
#include "virtualkeyboardlayout.h"
#include "virtualkeyboardpinyin.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>

using namespace fcitx;
using namespace fcitx::classicui;

namespace {

int cases = 0;

// Reaches the strict entry point by derivation; the language keyboards
// themselves keep using their friend declarations.
class StrictLayerProbe : public KeyboardLayout {
public:
    explicit StrictLayerProbe(const std::string &path)
        : KeyboardLayout(path.c_str()) {}
    bool loadLayer(size_t layer, const std::set<std::string> &allowed,
                   int expectedStates) {
        return loadLayerStrict(layer, allowed, expectedStates);
    }
};

// One temporary document per case, removed when the case ends.
class TempJson {
public:
    explicit TempJson(const std::string &text) {
        char tmpl[] = "/tmp/opencode/vkl-languagekeys-XXXXXX";
        const int fd = mkstemp(tmpl);
        FCITX_ASSERT(fd >= 0);
        path_ = tmpl;
        std::ofstream stream(path_, std::ios::binary);
        stream << text;
        stream.close();
        FCITX_ASSERT(stream.good());
    }
    ~TempJson() { std::remove(path_.c_str()); }
    TempJson(const TempJson &) = delete;
    TempJson &operator=(const TempJson &) = delete;
    const std::string &path() const { return path_; }

private:
    std::string path_;
};

// A one-layer document whose metadata matches expectedStates = 2, the shape
// both zh metadata blocks declare. No mode array: a language keyboard picks
// its own layers.
std::string document(const std::string &row) {
    return std::string(R"JSON([
 {"Keyboard":{"label":"ZH","languageCode":"zh_CN","numberOfLayers":1,"layerOffset":[1]},
  "ModeSwitchKey":{"numberOfStates":2,"stateLabel":["A","#"]}},
 [)JSON") + row + R"JSON(]
])JSON";
}

// The classes a future zh connection would allow; used only to reach the
// member checks. The production per-language sets are unchanged and stay
// covered by the US/RU/KO/Custom tests.
const std::set<std::string> &zhProbeClasses() {
    static const std::set<std::string> classes = {
        "DummyKey",
        "ChewingNumberKey",   "ChewingNumPadKey",    "ChewingEnterKey",
        "ChewingModeSwitchKey", "ChewingSpaceKey",   "ChewingMarkToggleKey",
        "PinyinModeSwitchKey", "PinyinSpaceKey",     "PinyinEnterKey",
        "PinyinMarkToggleKey",
    };
    return classes;
}

// Loads the row strictly and requires the given result.
std::unique_ptr<StrictLayerProbe> checkRow(const std::string &row,
                                          bool expected) {
    TempJson json(document(row));
    auto probe = std::make_unique<StrictLayerProbe>(json.path());
    const bool result = probe->loadLayer(0, zhProbeClasses(), 2);
    FCITX_ASSERT(result == expected);
    ++cases;
    return probe;
}

template <typename T>
void requireKey(const std::unique_ptr<StrictLayerProbe> &probe, size_t index) {
    FCITX_ASSERT(index < probe->keys().size());
    FCITX_ASSERT(dynamic_cast<T *>(probe->keys()[index].get()) != nullptr);
}

} // namespace

int main() {
    std::cout << "TEST ChewingNumberKey valid form generates" << std::endl;
    {
        auto probe = checkRow(
            R"({"class":"ChewingNumberKey","code":10,"keyName":"1"},"ㄅ")",
            true);
        requireKey<ChewingNumberKey>(probe, 0);
    }

    std::cout << "TEST ChewingNumPadKey valid form generates" << std::endl;
    {
        auto probe = checkRow(R"({"class":"ChewingNumPadKey"},"7")", true);
        requireKey<ChewingNumPadKey>(probe, 0);
    }

    std::cout << "TEST argument-free Pinyin/Chewing keys generate"
              << std::endl;
    {
        // No member is required on these classes: their constructors take
        // nothing and their label() is fixed. A following label string is
        // still what makes the loader generate the key at all.
        auto probe = checkRow(
            R"({"class":"PinyinModeSwitchKey"},"A#")"
            R"(,{"class":"PinyinSpaceKey"},"空格")"
            R"(,{"class":"PinyinEnterKey"},"确认")"
            R"(,{"class":"PinyinMarkToggleKey"},"更多")"
            R"(,{"class":"ChewingModeSwitchKey"},"注#")"
            R"(,{"class":"ChewingSpaceKey"},"空格")"
            R"(,{"class":"ChewingEnterKey"},"換行")"
            R"(,{"class":"ChewingMarkToggleKey"},"更多")",
            true);
        requireKey<PinyinModeSwitchKey>(probe, 0);
        requireKey<PinyinSpaceKey>(probe, 1);
        requireKey<PinyinEnterKey>(probe, 2);
        requireKey<PinyinMarkToggleKey>(probe, 3);
        requireKey<ChewingModeSwitchKey>(probe, 4);
        requireKey<ChewingSpaceKey>(probe, 5);
        requireKey<ChewingEnterKey>(probe, 6);
        requireKey<ChewingMarkToggleKey>(probe, 7);
    }

    std::cout << "TEST argument-free key with empty label still generates"
              << std::endl;
    {
        // The label is unused by these constructors, so the general
        // empty-label allowance stays; no dummy member is demanded.
        auto probe = checkRow(R"({"class":"PinyinSpaceKey"},"")", true);
        requireKey<PinyinSpaceKey>(probe, 0);
    }

    std::cout << "TEST ChewingNumberKey code 0 follows the NormalKey contract"
              << std::endl;
    {
        // The constructor takes uint32_t and KeyByNameAndCode falls back to
        // the key name; the existing strict NormalKey check also allows a
        // present code of 0, so this stays accepted.
        auto probe = checkRow(
            R"({"class":"ChewingNumberKey","code":0,"keyName":"1"},"ㄅ")",
            true);
        requireKey<ChewingNumberKey>(probe, 0);
    }

    std::cout << "TEST ChewingNumberKey keyName defects rejected" << std::endl;
    // Missing, null, non-string, embedded NUL and empty keyName: the first
    // four would hand NULL or a truncated value to std::string, and an
    // empty name_ would dispatch "None" instead of the number.
    checkRow(R"({"class":"ChewingNumberKey","code":10},"ㄅ")", false);
    checkRow(R"({"class":"ChewingNumberKey","code":10,"keyName":null},"ㄅ")",
             false);
    checkRow(R"({"class":"ChewingNumberKey","code":10,"keyName":1},"ㄅ")",
             false);
    checkRow(
        R"({"class":"ChewingNumberKey","code":10,"keyName":"1\u0000x"},"ㄅ")",
        false);
    checkRow(R"({"class":"ChewingNumberKey","code":10,"keyName":""},"ㄅ")",
             false);

    std::cout << "TEST ChewingNumberKey code defects rejected" << std::endl;
    // pushKey() reads code unconditionally and narrows it through int, so a
    // missing, non-integer, negative or out-of-range value is rejected, the
    // same contract as the existing strict NormalKey check.
    checkRow(R"({"class":"ChewingNumberKey","keyName":"1"},"ㄅ")", false);
    checkRow(R"({"class":"ChewingNumberKey","code":"10","keyName":"1"},"ㄅ")",
             false);
    checkRow(R"({"class":"ChewingNumberKey","code":-1,"keyName":"1"},"ㄅ")",
             false);
    checkRow(R"({"class":"ChewingNumberKey","code":2147483648,"keyName":"1"},"ㄅ")",
             false);

    std::cout << "TEST empty label rejected for the two number keys"
              << std::endl;
    // The label string is the display of ChewingNumberKey and the commit
    // text plus key name of ChewingNumPadKey; the built-in arrays never
    // leave them empty.
    checkRow(R"({"class":"ChewingNumberKey","code":10,"keyName":"1"},"")",
             false);
    checkRow(R"({"class":"ChewingNumPadKey"},"")", false);

    std::cout << "TEST ChewingNumPadKey without a label string generates "
                 "nothing and fails strictly" << std::endl;
    checkRow(R"({"class":"ChewingNumPadKey"})", false);

    std::cout << "TEST a defective specific key fails the whole layer"
              << std::endl;
    {
        // A valid key before the defect must not turn the layer into a
        // partial success.
        checkRow(
            R"({"class":"ChewingNumberKey","code":10,"keyName":"1"},"ㄅ")"
            R"(,{"class":"ChewingNumberKey","code":11},"ㄉ")",
            false);
    }

    std::cout << "TEST invalid width on a trailing specific key fails the "
                 "layer" << std::endl;
    {
        // The general width/scale check applies to specific keys too, and
        // the whole layer fails instead of applying the bad geometry to an
        // earlier valid key.
        checkRow(
            R"({"class":"ChewingNumberKey","code":10,"keyName":"1"},"ㄅ")"
            R"(,{"class":"ChewingNumberKey","code":11,"keyName":"2","width":-5},"ㄉ")",
            false);
    }

    std::cout << "TEST class gate still runs before any member check"
              << std::endl;
    {
        // A set without ChewingNumberKey (the shape of the current US/RU/KO
        // and Custom sets) rejects the key before its members matter. The
        // production sets themselves are exercised by testkeyboardus.cpp
        // (PinyinSpaceKey/ChewingNumberKey fixtures) and
        // testkeyboardcustom.cpp.
        TempJson json(document(
            R"({"class":"ChewingNumberKey","code":10,"keyName":"1"},"ㄅ")"));
        StrictLayerProbe probe(json.path());
        FCITX_ASSERT(!probe.loadLayer(0, {"DummyKey"}, 2));
        ++cases;
    }

#ifdef VIRTUALKEYBOARDUI_KEYBOARDS_DIR
    std::cout << "TEST the bundled zh data passes the new preconditions"
              << std::endl;
    {
        // The adopted zh data must stay strictly loadable once a language
        // keyboard connects; this checks the data against the new member
        // checks without connecting one. The class sets below are exactly
        // the classes each file uses.
        struct RealData {
            const char *file;
            std::set<std::string> classes;
        };
        const std::vector<RealData> files = {
            {"virtualkeyboardui-zh_CN.json",
             {"NormalKey", "NumberKey", "MarkKey", "BackSpaceKey", "DummyKey",
              "ShiftToggleKey", "UpKey", "DownKey", "LeftKey", "RightKey",
              "LanguageSwitchKey", "EnterKey", "PinyinModeSwitchKey",
              "PinyinSpaceKey", "PinyinEnterKey", "PinyinMarkToggleKey"}},
            {"virtualkeyboardui-zh_TW.json",
             {"NormalKey", "MarkKey", "BackSpaceKey", "DummyKey", "UpKey",
              "DownKey", "LeftKey", "RightKey", "LanguageSwitchKey",
              "ChewingNumberKey", "ChewingNumPadKey", "ChewingEnterKey",
              "ChewingModeSwitchKey", "ChewingSpaceKey",
              "ChewingMarkToggleKey"}},
        };
        for (const auto &data : files) {
            const std::string path =
                std::string(VIRTUALKEYBOARDUI_KEYBOARDS_DIR) + data.file;
            StrictLayerProbe probe(path);
            FCITX_ASSERT(probe.hasRoot());
            // Both metadata blocks declare numberOfLayers 3 and
            // numberOfStates 2.
            for (size_t layer = 0; layer < 3; ++layer) {
                FCITX_ASSERT(probe.loadLayer(layer, data.classes, 2));
                FCITX_ASSERT(!probe.keys().empty());
            }
            ++cases;
        }
    }
#endif

    std::cout << "ALL " << cases << " CASES PASSED" << std::endl;
    return 0;
}
