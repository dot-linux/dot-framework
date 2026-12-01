// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#include "dot/update/updates.h"

#include <algorithm>
#include <cstdlib>

namespace dot::update {

Updates::Updates() = default;

Updates::~Updates() = default;

void Updates::load()
{
    list(false, false);
}

void Updates::check()
{
    list(true, false);
}

void Updates::checkInBackground()
{
    list(true, true);
}

void Updates::update()
{
    if (m_state != State::Available)
        return;
    stopBackgroundCheck();
    m_phase = Phase::Downloading;
    m_progress = -1;
    m_error.clear();

    auto task = std::make_unique<Task>();
    auto errorText = std::make_shared<std::string>();
    task->onRecord = [this, errorText](const Task::Fields& fields) {
        if (fields.size() < 2)
            return;
        if (fields[0] == "phase") {
            m_phase = fields[1] == "installing" ? Phase::Installing : Phase::Downloading;
            m_progress = -1;
            changed.emit();
        } else if (fields[0] == "progress") {
            m_progress = std::atoi(fields[1].c_str());
            changed.emit();
        } else if (fields[0] == "error") {
            *errorText = fields[1];
        }
    };
    task->onFinished = [this, errorText](int exitCode, bool crashed) {
        // Not inside the task's own callback: it goes after it.
        const std::unique_ptr<Task> finished = std::move(m_task);
        if (!crashed && exitCode == 0) {
            installed.emit();
            fetch(false);
        } else if (!crashed && (exitCode == Task::kCancelled || Task::isNotAuthorized(exitCode))) {
            setState(State::Available);
        } else {
            fail(*errorText, false);
        }
    };
    m_task = std::move(task);
    setState(State::Updating);
    if (!m_task->start({"apply", "--cancel-on-eof"}, true)) {
        m_task.reset();
        fail("dot-update cannot be started", false);
    }
}

void Updates::cancel()
{
    if (canCancel() && m_task)
        m_task->stop();
}

void Updates::list(bool refresh, bool background)
{
    if (isBusy() || (background && m_background))
        return;
    if (background) {
        m_background = true;
    } else {
        stopBackgroundCheck();
        setState(State::Checking);
    }
    fetch(refresh);
}

void Updates::fetch(bool refresh)
{
    if (!m_background && m_state != State::Checking)
        setState(State::Checking);

    auto packages = std::make_shared<std::vector<Package>>();
    auto errorText = std::make_shared<std::string>();
    m_task = std::make_unique<Task>();
    m_task->onRecord = [packages, errorText](const Task::Fields& fields) {
        if (fields.size() >= 3 && fields[0] == "package")
            packages->push_back({fields[1], fields[2], fields.size() > 3 ? fields[3] : std::string()});
        else if (fields.size() >= 2 && fields[0] == "error")
            *errorText = fields[1];
    };
    m_task->onFinished = [this, packages, errorText, refresh](int exitCode, bool crashed) {
        const std::unique_ptr<Task> finished = std::move(m_task);
        if (!crashed && exitCode == 0)
            setPackages(std::move(*packages), refresh);
        else
            fail(*errorText, refresh);
    };
    std::vector<std::string> arguments{"list"};
    if (refresh)
        arguments.push_back("--refresh");
    if (!m_task->start(std::move(arguments), false)) {
        m_task.reset();
        fail("dot-update cannot be started", refresh);
    }
}

void Updates::stopBackgroundCheck()
{
    if (!m_background)
        return;
    m_background = false;
    m_task.reset();
}

void Updates::setPackages(std::vector<Package> packages, bool checked)
{
    std::sort(packages.begin(), packages.end(),
              [](const Package& a, const Package& b) { return a.name < b.name; });
    m_background = false;
    m_packages = std::move(packages);
    m_error.clear();
    setState(m_packages.empty() ? State::UpToDate : State::Available);
    if (checked)
        checkFinished.emit(true);
}

void Updates::setState(State state)
{
    m_state = state;
    changed.emit();
}

void Updates::fail(const std::string& error, bool checked)
{
    if (m_background) {
        m_background = false;
    } else {
        m_error = error;
        setState(State::Error);
    }
    if (checked)
        checkFinished.emit(false);
}

} // namespace dot::update
