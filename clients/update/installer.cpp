// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#include "dot/update/installer.h"

#include <algorithm>
#include <cstdlib>

namespace dot::update {

Installer::Installer() = default;

Installer::~Installer() = default;

void Installer::install(const std::string& name)
{
    if (isBusy())
        return;
    m_name = name;
    m_error.clear();
    m_progress = -1;
    m_installing = false;
    setState(State::Looking);

    auto status = std::make_shared<std::string>();
    auto errorText = std::make_shared<std::string>();
    m_task = std::make_unique<Task>();
    m_task->onRecord = [status, errorText](const Task::Fields& fields) {
        if (fields.size() >= 2 && fields[0] == "status")
            *status = fields[1];
        else if (fields.size() >= 2 && fields[0] == "error")
            *errorText = fields[1];
    };
    m_task->onFinished = [this, status, errorText](int exitCode, bool crashed) {
        const std::unique_ptr<Task> finished = std::move(m_task);
        if (crashed || exitCode != 0)
            fail(*errorText);
        else if (*status == "installed")
            setState(State::Installed);
        else if (*status == "available")
            installPackage();
        else if (*status == "unavailable")
            setState(State::Unavailable);
        else
            fail(*errorText);
    };
    if (!m_task->start({"lookup", name}, false)) {
        m_task.reset();
        fail("dot-update cannot be started");
    }
}

void Installer::cancel()
{
    if (!canCancel() || !m_task)
        return;
    if (!m_installing) {
        m_task.reset();
        setState(State::Idle);
        return;
    }
    m_task->stop();
}

void Installer::installPackage()
{
    auto errorText = std::make_shared<std::string>();
    m_task = std::make_unique<Task>();
    // The two steps each count their own percentages, and the state only
    // moves forward: the download is the first half of the progress, the
    // installation the second.
    m_task->onRecord = [this, errorText](const Task::Fields& fields) {
        if (fields.size() < 2)
            return;
        if (fields[0] == "phase") {
            if (fields[1] == "installing")
                m_state = State::Installing;
            else if (m_state == State::Looking)
                m_state = State::Downloading;
            changed.emit();
        } else if (fields[0] == "progress") {
            const int percentage = std::atoi(fields[1].c_str());
            if (m_state == State::Installing)
                m_progress = std::max(m_progress, 50 + percentage / 2);
            else if (m_state == State::Downloading)
                m_progress = std::max(m_progress, percentage / 2);
            changed.emit();
        } else if (fields[0] == "error") {
            *errorText = fields[1];
        }
    };
    m_task->onFinished = [this, errorText](int exitCode, bool crashed) {
        const std::unique_ptr<Task> finished = std::move(m_task);
        m_installing = false;
        if (!crashed && exitCode == 0)
            setState(State::Installed);
        else if (!crashed && (exitCode == Task::kCancelled || Task::isNotAuthorized(exitCode)))
            setState(State::Idle);
        else
            fail(*errorText);
    };
    m_installing = true;
    if (!m_task->start({"install", "--cancel-on-eof", m_name}, true)) {
        m_task.reset();
        m_installing = false;
        fail("dot-update cannot be started");
        return;
    }
    changed.emit();
}

void Installer::setState(State state)
{
    m_state = state;
    changed.emit();
}

void Installer::fail(const std::string& error)
{
    m_error = error;
    setState(State::Error);
}

} // namespace dot::update
