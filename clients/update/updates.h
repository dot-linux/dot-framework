// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "base/signal.h"
#include "dot/update/task.h"

namespace dot::update {

struct Package
{
    std::string name;
    // The version the update brings.
    std::string version;
    std::string summary;
};

// The system's pending updates, listed and installed through dot-update while
// the session runs. The getters never block.
class Updates
{
public:
    enum class State {
        // Nothing asked yet.
        Unknown,
        Checking,
        UpToDate,
        Available,
        Updating,
        Error,
    };

    enum class Phase {
        Downloading,
        Installing,
    };

    Updates();
    ~Updates();

    Updates(const Updates&) = delete;
    Updates& operator=(const Updates&) = delete;

    State state() const { return m_state; }
    bool isBusy() const { return m_state == State::Checking || m_state == State::Updating; }
    bool isCheckingInBackground() const { return m_background; }
    // Sorted by name.
    const std::vector<Package>& packages() const { return m_packages; }
    // While updating.
    Phase phase() const { return m_phase; }
    // While updating: from 0 to 100 within the phase, -1 while unknown.
    int progress() const { return m_progress; }
    // While updating: whether cancel() can still stop it, which it can until
    // packages are being installed.
    bool canCancel() const { return m_state == State::Updating && m_phase == Phase::Downloading; }
    // In the Error state: the package manager's own text, which may be empty.
    const std::string& error() const { return m_error; }

    // Lists the updates the package lists already know, without fetching
    // them again. Ignored while busy.
    void load();
    // Fetches the package lists, then lists the updates. Ignored while busy.
    void check();
    // Checks without showing it: the state stays as it is until the check
    // went through, and a failed one changes nothing. Ignored while busy;
    // check() and update() take over from it.
    void checkInBackground();
    // Downloads and installs every listed update, after the user authorized
    // it. Ignored unless updates are available.
    void update();
    // Stops an update while canCancel(); the updates are available again.
    void cancel();

    base::Signal<> changed;
    // After check() or checkInBackground(), whether the lists were fetched
    // and the updates listed.
    base::Signal<bool> checkFinished;
    // An update went through, before the updates are listed again.
    base::Signal<> installed;

private:
    void list(bool refresh, bool background);
    void fetch(bool refresh);
    void stopBackgroundCheck();
    void setPackages(std::vector<Package> packages, bool checked);
    void setState(State state);
    void fail(const std::string& error, bool checked);

    std::unique_ptr<Task> m_task;
    State m_state = State::Unknown;
    std::vector<Package> m_packages;
    Phase m_phase = Phase::Downloading;
    int m_progress = -1;
    std::string m_error;
    bool m_background = false;
};

} // namespace dot::update
