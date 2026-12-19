/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#include <initializer_list>
#include <utility>
#include <fcitx-utils/log.h>
#include "../src/preedittext.h"

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;

namespace {
// An ordinary candidate word: selecting it is what the caller must keep doing.
class TestCandidateWord : public CandidateWord {
public:
    explicit TestCandidateWord(Text text) : CandidateWord(std::move(text)) {}
    void select(InputContext *) const override {}
};
} // namespace

int main() {
    InputPanel panel(nullptr);
    FCITX_ASSERT(keyboardPreedit(panel, true).empty());

    Text client;
    client.append("にほんご", TextFormatFlag::Underline);
    client.setCursor(3);
    panel.setClientPreedit(client);
    auto text = keyboardPreedit(panel, true);
    FCITX_ASSERT(text.toString() == client.toString());
    FCITX_ASSERT(text.cursor() == client.cursor());
    FCITX_ASSERT(text.formatAt(0) == client.formatAt(0));
    FCITX_ASSERT(keyboardPreedit(panel, false).empty());
    FCITX_ASSERT(panel.clientPreedit().toString() == client.toString());

    panel.setPreedit(Text("UI preedit"));
    FCITX_ASSERT(keyboardPreedit(panel, true).toString() == "UI preedit");
    FCITX_ASSERT(keyboardPreedit(panel, false).empty());
    panel.reset();
    FCITX_ASSERT(keyboardPreedit(panel, true).empty());

    // The Tab hint is hidden for Mozc only, and only while the setting is off.
    for (const auto *hint : {"[Tabキーで選択]", "Tabキーで選択"}) {
        panel.setAuxUp(Text(hint));
        FCITX_ASSERT(keyboardAuxUp(panel, "mozc", false).empty());
        FCITX_ASSERT(keyboardAuxUp(panel, "mozc", true).toString() == hint);
        FCITX_ASSERT(keyboardAuxUp(panel, "anthy", false).toString() == hint);
        FCITX_ASSERT(keyboardAuxUp(panel, "", false).toString() == hint);
        FCITX_ASSERT(panel.auxUp().toString() == hint);
    }

    // A candidate index that follows the label is kept, with its format. The
    // three spellings are the ones Mozc and this UI produce.
    for (const auto &case_ : std::initializer_list<std::pair<const char *, const char *>>{
             {"[Tabキーで選択 1/3]", "[1/3]"},
             {"Tabキーで選択 1/3", "1/3"},
             {"[Tabキーで選択] 1/3", "1/3"},
             {"エラー Tabキーで選択", "エラー Tabキーで選択"},
         }) {
        const char *auxString = case_.first;
        const char *expected = case_.second;
        Text indexed(auxString, TextFormatFlag::Underline);
        indexed.setCursor(static_cast<int>(indexed.textLength()));
        panel.setAuxUp(indexed);
        const auto stripped = keyboardAuxUp(panel, "mozc", false);
        FCITX_ASSERT(stripped.toString() == expected);
        FCITX_ASSERT(stripped.formatAt(0) == indexed.formatAt(0));
        FCITX_ASSERT(stripped.cursor() == static_cast<int>(stripped.textLength()));
        FCITX_ASSERT(keyboardAuxUp(panel, "mozc", true).toString() == auxString);
        FCITX_ASSERT(keyboardAuxUp(panel, "anthy", false).toString() == auxString);
        FCITX_ASSERT(panel.auxUp().toString() == auxString);
    }

    Text auxiliary("1/10", TextFormatFlag::Underline);
    auxiliary.setCursor(1);
    panel.setAuxUp(auxiliary);
    auto aux = keyboardAuxUp(panel, "mozc", false);
    FCITX_ASSERT(aux.toString() == "1/10");
    FCITX_ASSERT(aux.formatAt(0) == auxiliary.formatAt(0));
    FCITX_ASSERT(aux.cursor() == auxiliary.cursor());

    // Mozc's usage view: the title and the description stay, only the Escape
    // hint is dropped.
    auto usage = std::make_unique<DisplayOnlyCandidateList>();
    usage->setLayoutHint(CandidateLayoutHint::Vertical);
    usage->setContent(std::vector<std::string>{"用例の説明", "2行目"});
    const auto *usageList = usage.get();
    panel.setCandidateList(std::move(usage));
    FCITX_ASSERT(isUsageDescription(panel));
    FCITX_ASSERT(isUsageDescriptionEntry(usageList->candidate(0)));

    const Text usageAux("用例 [Esc キーを押して戻る]");
    panel.setAuxUp(usageAux);
    FCITX_ASSERT(keyboardAuxUp(panel, "mozc", false).toString() == "用例");
    FCITX_ASSERT(keyboardAuxUp(panel, "mozc", true).toString() ==
                 usageAux.toString());
    FCITX_ASSERT(keyboardAuxUp(panel, "anthy", false).toString() ==
                 usageAux.toString());
    FCITX_ASSERT(panel.auxUp().toString() == usageAux.toString());
    FCITX_ASSERT(panel.candidateList()->size() == 2);
    FCITX_ASSERT(panel.candidateList()->candidate(0).text().toString() ==
                 "用例の説明");
    // Another input method keeps selecting its own display-only entries.
    FCITX_ASSERT(!leaveUsageView("anthy", usageList->candidate(0), nullptr));

    // Without the usage view a bracketed text is left alone, and a usage view
    // without a bracketed hint keeps its title.
    panel.reset();
    panel.setAuxUp(Text("エラー [注釈]"));
    FCITX_ASSERT(keyboardAuxUp(panel, "mozc", false).toString() == "エラー [注釈]");
    panel.setCandidateList(std::make_unique<DisplayOnlyCandidateList>());
    panel.setAuxUp(Text("用例"));
    FCITX_ASSERT(keyboardAuxUp(panel, "mozc", false).toString() == "用例");

    // An ordinary candidate list is never the usage view.
    auto candidates = std::make_unique<CommonCandidateList>();
    candidates->append<TestCandidateWord>(Text("日本"));
    const auto *candidateList = candidates.get();
    panel.setCandidateList(std::move(candidates));
    FCITX_ASSERT(!isUsageDescription(panel));
    FCITX_ASSERT(!isUsageDescriptionEntry(candidateList->candidate(0)));
    FCITX_ASSERT(!leaveUsageView("mozc", candidateList->candidate(0), nullptr));
    panel.setAuxUp(Text("用例 [Esc キーを押して戻る]"));
    FCITX_ASSERT(keyboardAuxUp(panel, "mozc", false).toString() ==
                 "用例 [Esc キーを押して戻る]");

    panel.reset();
    panel.setClientPreedit(client);
    panel.setAuxUp(Text("[Tabキーで選択]"));
    FCITX_ASSERT(keyboardAuxUp(panel, "mozc", false).empty());
    FCITX_ASSERT(keyboardPreedit(panel, true).toString() == client.toString());
    FCITX_ASSERT(keyboardPreedit(panel, true).cursor() == client.cursor());
    panel.reset();
    FCITX_ASSERT(keyboardAuxUp(panel, "mozc", false).empty());
}
