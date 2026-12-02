/*
 * SPDX-FileCopyrightText: 2017-2017 CSSlayer <wengxt@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 */
#ifndef _FCITX_WAYLAND_CORE_BORROWED_DISPLAY_H_
#define _FCITX_WAYLAND_CORE_BORROWED_DISPLAY_H_

#include <cstdint>
#include <memory>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>
#include <wayland-client.h>
#include "display.h"
#include "fcitx-utils/signals.h"
#include "outputinformation.h"
#include "wl_registry.h"

namespace fcitx::virtualkeyboardui {
namespace wayland {

class WlOutput;

// Registry and global manager for a wl_display owned by someone else
// (normally the Fcitx 5 Wayland module). It only borrows the connection:
// it never calls wl_display_disconnect(), and never reads or writes the
// wl_display user data.
//
// Unlike Display it owns no event loop: no roundtrip(), sync(), flush() or
// run(). Registry and bind requests are queued locally and flushed by the
// event loop of the connection owner, so global events are delivered
// through that owner's dispatch. All callbacks therefore run on the main
// thread of the connection owner.
//
// It owns only the registry it creates and the proxies it binds itself.
class BorrowedDisplay {
public:
    explicit BorrowedDisplay(wl_display *display);
    ~BorrowedDisplay();

    BorrowedDisplay(const BorrowedDisplay &) = delete;
    BorrowedDisplay &operator=(const BorrowedDisplay &) = delete;

    // The borrowed connection, e.g. for creating an EGL display. Do not
    // disconnect it.
    wl_display *display() const { return display_; }

    WlRegistry *registry();

    // Returns nullptr when no wl_output is bound. When several outputs are
    // bound, the one with the smallest registry global name is selected;
    // after a bound output is removed, the next call re-selects from the
    // remaining ones.
    WlOutput *output() const;

    const OutputInfomation *outputInformation(WlOutput *output) const;

    template <typename T>
    std::vector<std::shared_ptr<T>> getGlobals() {
        auto iter = requestedGlobals_.find(T::interface);
        if (iter == requestedGlobals_.end()) {
            return {};
        }
        auto &items = iter->second->globals();
        std::vector<std::shared_ptr<T>> results;
        for (uint32_t item : items) {
            auto iter = globals_.find(item);
            results.push_back(std::static_pointer_cast<T>(
                std::get<std::shared_ptr<void>>(iter->second)));
        }

        return results;
    }

    template <typename T>
    std::shared_ptr<T> getGlobal() {
        auto globals = getGlobals<T>();
        if (!globals.empty()) {
            return globals[0];
        }
        return {};
    }

    // Registers a factory for T and binds the already announced globals.
    // wl_output is requested by the constructor and managed internally
    // (OutputInfomation), so callers should not request it again.
    template <typename T>
    void requestGlobals() {
        auto result = requestedGlobals_.emplace(std::make_pair(
            T::interface, std::make_unique<GlobalsFactory<T>>()));
        if (result.second) {
            auto iter = result.first;
            for (auto &p : globals_) {
                if (std::get<std::string>(p.second) == T::interface) {
                    createGlobalHelper(iter->second.get(), p);
                }
            }
        }
    }

    // globalCreated: the bound wrapper is alive and already registered in
    // getGlobals()/output()/outputInformation() when listeners are
    // notified, so handlers may use it immediately.
    //
    // globalRemoved: the entry is excluded from getGlobals()/
    // output()/outputInformation() before the notification, so those
    // lookups never return the removed object while listeners run. The
    // wrapper itself is kept alive during the notification by the
    // shared_ptr passed to listeners, and is destroyed when the
    // notification returns unless a listener stored that shared_ptr (in
    // which case it lives until the listener releases it). output() then
    // re-selects the smallest remaining global name.
    auto &globalCreated() { return globalCreatedSignal_; }
    auto &globalRemoved() { return globalRemovedSignal_; }

private:
    void createGlobalHelper(
        GlobalsFactoryBase *factory,
        std::pair<const uint32_t, std::tuple<std::string, uint32_t, uint32_t,
                                             std::shared_ptr<void>>>
            &globalsPair);

    void addOutput(wayland::WlOutput *output);
    void removeOutput(wayland::WlOutput *output);

    // Borrowed, never owned.
    wl_display *display_;
    // Declaration order is the reverse of the destruction order:
    // outputInfo_ (its ScopedConnections) is released before the WlOutput
    // wrappers in globals_, and the wrappers before registry_.
    std::unique_ptr<WlRegistry> registry_;
    std::unordered_map<uint32_t, std::tuple<std::string, uint32_t, uint32_t,
                                            std::shared_ptr<void>>>
        globals_;
    std::unordered_map<WlOutput *, OutputInfomation> outputInfo_;
    fcitx::Signal<void(const std::string &, std::shared_ptr<void>)>
        globalCreatedSignal_;
    fcitx::Signal<void(const std::string &, std::shared_ptr<void>)>
        globalRemovedSignal_;
    std::unordered_map<std::string, std::unique_ptr<GlobalsFactoryBase>>
        requestedGlobals_;
};
} // namespace wayland
} // namespace fcitx::virtualkeyboardui

#endif // _FCITX_WAYLAND_CORE_BORROWED_DISPLAY_H_
