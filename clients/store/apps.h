// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "base/signal.h"
#include "dot/update/task.h"

namespace dot::store {

// An application installed from the store.
struct InstalledApp
{
    std::string package;
    std::string version;
};

// An update of a store application.
struct AppUpdate
{
    std::string package;
    std::string version;
    std::string summary;
    // False when it waits for Settings > Software Update: the system's packages must be
    // updated first (Arch does not support partial upgrades).
    bool ready = true;
};

// A package of the catalogue that is installed, however it came.
struct Presence
{
    enum class Origin {
        // Installed from the store.
        Store,
        // Installed by hand and needed by nothing else: install() takes it over.
        User,
        // Part of Dot: it updates in Settings and the store does not remove it.
        System,
    };
    std::string version;
    Origin origin = Origin::System;
};

// The store's side of dot-update (ADR 0010): what the store installed, the updates of
// those applications, and installing, updating and removing them one at a time. The
// system and Dot's own applications are not here; they update in Settings.
//
// Like dot::update::Updates it runs dot-update (DOT_UPDATE replaces it in the tests) and
// never blocks.
class Apps
{
public:
    enum class Action {
        None,
        Installing,
        Updating,
        Removing,
    };

    enum class Phase {
        Downloading,
        Installing,
    };

    enum class Result {
        Done,
        // The transaction would change a system package: blockedBy() names it, and the
        // application waits for a system update.
        WaitsForSystem,
        Cancelled,
        NotAuthorized,
        Failed,
    };

    Apps();
    ~Apps();

    Apps(const Apps&) = delete;
    Apps& operator=(const Apps&) = delete;

    // Lists the installed store applications, then their updates; with `refresh` the
    // package lists are fetched first. Ignored while loading or busy.
    void load(bool refresh = false);
    bool isLoading() const { return m_loading; }
    bool isLoaded() const { return m_loaded; }

    // Sorted by package name.
    const std::vector<InstalledApp>& installed() const { return m_installed; }
    const std::vector<AppUpdate>& updates() const { return m_updates; }
    bool isInstalled(const std::string& package) const;
    // The catalogue's packages, asked after on every load(); presenceOf() answers for them.
    void setWatched(std::vector<std::string> packages);
    const Presence* presenceOf(const std::string& package) const;
    const AppUpdate* updateOf(const std::string& package) const;

    // One transaction at a time, after the user authorized it. Each is ignored while
    // another runs or the list is loading.
    void install(const std::string& package);
    void update(const std::string& package);
    void remove(const std::string& package);
    // Stops a transaction while it is downloading.
    void cancel();

    bool isBusy() const { return m_action != Action::None; }
    Action action() const { return m_action; }
    const std::string& busyPackage() const { return m_busyPackage; }
    Phase phase() const { return m_phase; }
    // From 0 to 100 within the phase, -1 while unknown.
    int progress() const { return m_progress; }
    bool canCancel() const { return isBusy() && m_phase == Phase::Downloading; }

    // Of the last transaction.
    const std::string& error() const { return m_error; }
    const std::string& blockedBy() const { return m_blockedBy; }

    base::Signal<> changed;
    // A transaction ended: its package and how. The list is loaded again after Done.
    base::Signal<std::string, Result> finished;
    // load() ended; false when dot-update failed (error() says why).
    base::Signal<bool> loadFinished;

private:
    void run(Action action, const char* command, const std::string& package);
    void listUpdates(bool refresh);
    void listPresence();
    void endLoad(bool ok, const std::string& error);

    std::unique_ptr<update::Task> m_task;
    std::vector<InstalledApp> m_installed;
    std::vector<AppUpdate> m_updates;
    std::vector<std::string> m_watched;
    std::map<std::string, Presence> m_presence;
    bool m_loading = false;
    bool m_loaded = false;
    Action m_action = Action::None;
    std::string m_busyPackage;
    Phase m_phase = Phase::Downloading;
    int m_progress = -1;
    std::string m_error;
    std::string m_blockedBy;
};

} // namespace dot::store
