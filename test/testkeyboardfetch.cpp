/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Contract test for KeyboardLayout::fetchLanguageLayout(), the shared fetch
 * of a bundled standard language layout JSON file. It uses its own fixture
 * file names and no language keyboard: the US end-to-end behaviour, the
 * scan priority and the parse edge cases stay covered by
 * testkeyboardus.cpp. What is checked here is the factory's own contract:
 * the path argument rules, rejection without reading any unintended
 * location, null on failure, and the ownership of the returned snapshot.
 * Headless: a temporary PkgData environment only, no window and no
 * installed prefix.
 */
#include "testkeyboardenvironment.h"
#include "virtualkeyboardlayout.h"
#include <fcitx-utils/standardpath.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>

using namespace fcitx;
using namespace fcitx::virtualkeyboardui;
namespace stdfs = std::filesystem;

// Constructed before main, so before any StandardPath::global() use. One
// environment per process: the global path caches cannot be reset.
KeyboardTestEnvironment environment;

namespace {

int cases = 0;

// The factory is protected on purpose: only language keyboards use it.
// Deriving reaches it without making it public; this class is never
// instantiated, so the private constructors are not needed.
class FetchProbe : public KeyboardLayout {
public:
    static std::unique_ptr<KeyboardLayout> fetch(const std::string &path) {
        return KeyboardLayout::fetchLanguageLayout(path);
    }
};

void write(const std::string &path, const std::string &text) {
    FCITX_ASSERT(path.compare(0, environment.root.size() + 1,
                              environment.root + "/") == 0);
    stdfs::create_directories(stdfs::path(path).parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream.write(text.data(), text.size());
    stream.close();
    FCITX_ASSERT(stream.good());
}

// A minimal array-root document. No language key classes are used: the
// factory only requires a completed parse with an array root.
const char *minimalRoot = "[[{\"class\": \"DummyKey\"}]]";

std::string userFile(const std::string &name) {
    return environment.data() + "/virtualkeyboardui/" + name;
}

// A non-US relative file name is fetched from the user directory, and the
// returned layout owns the snapshot: keys() stays empty because no layer
// was loaded, and moving and destroying the unique_ptr is safe.
void fetchesNonUsUserFile() {
    write(userFile("fetch-test.json"), minimalRoot);
    auto snapshot =
        FetchProbe::fetch("virtualkeyboardui/fetch-test.json");
    FCITX_ASSERT(snapshot);
    FCITX_ASSERT(snapshot->hasRoot());
    FCITX_ASSERT(snapshot->keys().empty());
    // Ownership transfers cleanly and destruction releases the document.
    auto moved = std::move(snapshot);
    FCITX_ASSERT(moved && !snapshot);
    moved.reset();
    FCITX_ASSERT(!moved);
    ++cases;
}

// With no user entry, the lower-priority system directory is used.
void fetchesSystemFile() {
    write(environment.root + "/FCITX_DATA_DIRS/virtualkeyboardui/"
                                  "fetch-sys.json",
          minimalRoot);
    auto snapshot = FetchProbe::fetch("virtualkeyboardui/fetch-sys.json");
    FCITX_ASSERT(snapshot);
    ++cases;
}

// The path contract: empty, absolute, embedded NUL and any ".." path
// element are rejected. A valid target file exists under the same name in
// the user directory, so a rejected traversal proves that no unintended
// location was read. Names that merely contain ".." stay usable.
void rejectsInvalidPaths() {
    write(userFile("fetch-target.json"), minimalRoot);
    const std::string target = "virtualkeyboardui/fetch-target.json";
    const std::vector<std::string> invalid = {
        "",
        "/absolute/fetch-target.json",
        std::string("virtualkeyboardui/a\0b.json"), // embedded NUL
        "..",
        "../virtualkeyboardui/fetch-target.json",
        "virtualkeyboardui/..",
        "virtualkeyboardui/../fetch-target.json",
    };
    for (const auto &path : invalid) {
        FCITX_ASSERT(!FetchProbe::fetch(path));
    }
    // The same file is still reachable by its plain relative path, so the
    // rejections above were not caused by a broken fixture.
    FCITX_ASSERT(FetchProbe::fetch(target));
    // "a..b" is an ordinary name, not a parent traversal.
    write(userFile("a..b.json"), minimalRoot);
    FCITX_ASSERT(FetchProbe::fetch("virtualkeyboardui/a..b.json"));
    ++cases;
}

// Failure returns null: a missing file, and data that is not a completed
// array-root parse. (The detailed trailing-data and truncation cases are
// covered end-to-end by testkeyboardus.cpp.)
void failureReturnsNull() {
    FCITX_ASSERT(!FetchProbe::fetch("virtualkeyboardui/fetch-none.json"));
    write(userFile("fetch-object.json"), "{\"class\": \"DummyKey\"}");
    FCITX_ASSERT(!FetchProbe::fetch("virtualkeyboardui/fetch-object.json"));
    write(userFile("fetch-garbage.json"),
          std::string(minimalRoot) + " trailing");
    FCITX_ASSERT(!FetchProbe::fetch("virtualkeyboardui/fetch-garbage.json"));
    ++cases;
}

} // namespace

int main() {
    FCITX_ASSERT(StandardPath::global().userDirectory(
                     StandardPath::Type::PkgData) == environment.data());
    std::cout << "fetch: non-US user file" << std::endl;
    fetchesNonUsUserFile();
    std::cout << "fetch: system file fallback" << std::endl;
    fetchesSystemFile();
    std::cout << "fetch: path contract rejections" << std::endl;
    rejectsInvalidPaths();
    std::cout << "fetch: failure returns null" << std::endl;
    failureReturnsNull();
    std::cout << "keyboard fetch tests: " << cases << " cases OK"
              << std::endl;
    return 0;
}
