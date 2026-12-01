// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "base/process.h"

namespace dot::update {

// One run of the dot-update program: the records it writes, one per line with
// tab-separated fields, then its end. See the program's own header for what
// each record means.
//
// DOT_UPDATE names another program to run instead, without privileges asked
// for: how the tests stand in for it.
class Task
{
public:
    using Fields = std::vector<std::string>;

    Task();
    ~Task();

    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;

    // `privileged` runs it as root through polkit's pkexec, which asks the user
    // to authorize it; the program's standard input stays open then, and
    // closeInput() is how it is told to stop (a root program cannot be
    // signalled from here). False when the program cannot be started.
    bool start(std::vector<std::string> arguments, bool privileged);
    bool isRunning() const { return m_process.isRunning(); }
    // Asks a privileged task to stop; an unprivileged one is terminated.
    void stop();

    // Before the end of the program: the exit code, and whether a signal ended it.
    std::function<void(const Fields&)> onRecord;
    std::function<void(int exitCode, bool crashed)> onFinished;

    // pkexec's exit codes for a refused or dismissed authorization.
    static bool isNotAuthorized(int exitCode) { return exitCode == 126 || exitCode == 127; }
    // The exit code of dot-update for a stop it was asked for.
    static constexpr int kCancelled = 130;

private:
    void read(std::string_view chunk);
    void flush();

    base::Process m_process;
    std::string m_pending;
    bool m_privileged = false;
};

} // namespace dot::update
