// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#include "dot/update/task.h"

#include <cstdlib>

namespace dot::update {

static constexpr const char* kProgram = "/usr/bin/dot-update";

Task::Task() = default;

// A privileged program cannot be killed from here; telling it to stop lets the
// wait of the process's destructor end as soon as it can.
Task::~Task()
{
    if (m_privileged && m_process.isRunning())
        m_process.closeStandardInput();
}

bool Task::start(std::vector<std::string> arguments, bool privileged)
{
    m_pending.clear();
    m_privileged = privileged;
    const char* override = std::getenv("DOT_UPDATE");
    std::string program;
    if (override && *override) {
        program = override;
    } else if (privileged) {
        program = "pkexec";
        arguments.insert(arguments.begin(), kProgram);
    } else {
        program = "dot-update";
    }
    m_process.setStandardInputOpen(privileged);
    m_process.onStandardOutput = [this](std::string_view chunk) { read(chunk); };
    m_process.onFinished = [this](int exitCode, bool crashed) {
        flush();
        // A copy: the callback may destroy this task.
        if (auto finished = onFinished)
            finished(exitCode, crashed);
    };
    return m_process.start(program, arguments);
}

void Task::stop()
{
    if (!m_process.isRunning())
        return;
    if (m_privileged)
        m_process.closeStandardInput();
    else
        m_process.terminate();
}

void Task::read(std::string_view chunk)
{
    m_pending.append(chunk);
    size_t newline;
    while ((newline = m_pending.find('\n')) != std::string::npos) {
        const std::string line = m_pending.substr(0, newline);
        m_pending.erase(0, newline + 1);
        if (line.empty() || !onRecord)
            continue;
        Fields fields;
        size_t start = 0;
        for (;;) {
            const size_t tab = line.find('\t', start);
            fields.push_back(line.substr(start, tab == std::string::npos ? tab : tab - start));
            if (tab == std::string::npos)
                break;
            start = tab + 1;
        }
        onRecord(fields);
    }
}

// A last line without a newline still counts.
void Task::flush()
{
    if (!m_pending.empty())
        read("\n");
}

} // namespace dot::update
