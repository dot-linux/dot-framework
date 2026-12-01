// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <memory>
#include <string>

#include "base/signal.h"
#include "dot/update/task.h"

namespace dot::update {

// One package, found by name and installed with what it depends on through
// dot-update. The getters never block.
class Installer
{
public:
    enum class State {
        Idle,
        // Looking the package up in the package lists.
        Looking,
        Downloading,
        Installing,
        Installed,
        // No package source of this system has it.
        Unavailable,
        Error,
    };

    Installer();
    ~Installer();

    Installer(const Installer&) = delete;
    Installer& operator=(const Installer&) = delete;

    State state() const { return m_state; }
    bool isBusy() const
    {
        return m_state == State::Looking || m_state == State::Downloading || m_state == State::Installing;
    }
    // Of the download and the installation as one, never going back: from 0
    // to 100, -1 before the download starts.
    int progress() const { return m_progress; }
    // Whether cancel() can still stop it: until packages are being installed.
    bool canCancel() const { return m_state == State::Looking || m_state == State::Downloading; }
    // In the Error state: the package manager's own text, which may be empty.
    const std::string& error() const { return m_error; }

    // Installs the package, after the user authorized it; one already
    // installed is Installed at once. Ignored while busy.
    void install(const std::string& name);
    // Stops it while canCancel(); the state is Idle again, as it is when the
    // user turns the authorization down.
    void cancel();

    base::Signal<> changed;

private:
    void installPackage();
    void setState(State state);
    void fail(const std::string& error);

    std::unique_ptr<Task> m_task;
    std::string m_name;
    State m_state = State::Idle;
    int m_progress = -1;
    // The task installing is privileged: it is told to stop, not terminated.
    bool m_installing = false;
    std::string m_error;
};

} // namespace dot::update
