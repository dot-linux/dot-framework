// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#include "dot/store/apps.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <utility>

namespace dot::store {

using update::Task;

// dot-update's exit status for a store transaction that would change the system.
static constexpr int kWaitsForSystem = 3;

Apps::Apps() = default;

Apps::~Apps() = default;

bool Apps::isInstalled(const std::string& package) const
{
    return std::any_of(m_installed.begin(), m_installed.end(),
                       [&](const InstalledApp& app) { return app.package == package; });
}

const AppUpdate* Apps::updateOf(const std::string& package) const
{
    for (const AppUpdate& update : m_updates)
        if (update.package == package)
            return &update;
    return nullptr;
}

void Apps::setWatched(std::vector<std::string> packages)
{
    m_watched = std::move(packages);
}

const Presence* Apps::presenceOf(const std::string& package) const
{
    const auto it = m_presence.find(package);
    return it == m_presence.end() ? nullptr : &it->second;
}

void Apps::load(bool refresh)
{
    if (m_loading || isBusy())
        return;
    m_loading = true;
    changed.emit();

    auto installed = std::make_shared<std::vector<InstalledApp>>();
    auto errorText = std::make_shared<std::string>();
    m_task = std::make_unique<Task>();
    m_task->onRecord = [installed, errorText](const Task::Fields& fields) {
        if (fields.size() >= 2 && fields[0] == "app")
            installed->push_back({fields[1], fields.size() > 2 ? fields[2] : std::string()});
        else if (fields.size() >= 2 && fields[0] == "error")
            *errorText = fields[1];
    };
    m_task->onFinished = [this, installed, errorText, refresh](int exitCode, bool crashed) {
        const std::unique_ptr<Task> done = std::move(m_task);
        if (crashed || exitCode != 0) {
            endLoad(false, *errorText);
            return;
        }
        std::sort(installed->begin(), installed->end(),
                  [](const InstalledApp& a, const InstalledApp& b) { return a.package < b.package; });
        m_installed = std::move(*installed);
        listUpdates(refresh);
    };
    if (!m_task->start({"store-installed"}, false)) {
        m_task.reset();
        endLoad(false, "dot-update cannot be started");
    }
}

void Apps::listUpdates(bool refresh)
{
    auto updates = std::make_shared<std::vector<AppUpdate>>();
    auto states = std::make_shared<std::map<std::string, bool>>();
    auto errorText = std::make_shared<std::string>();
    m_task = std::make_unique<Task>();
    m_task->onRecord = [updates, states, errorText](const Task::Fields& fields) {
        if (fields.size() >= 3 && fields[0] == "package")
            updates->push_back({fields[1], fields[2], fields.size() > 3 ? fields[3] : std::string(), true});
        else if (fields.size() >= 3 && fields[0] == "state")
            (*states)[fields[1]] = fields[2] == "ready";
        else if (fields.size() >= 2 && fields[0] == "error")
            *errorText = fields[1];
    };
    m_task->onFinished = [this, updates, states, errorText](int exitCode, bool crashed) {
        const std::unique_ptr<Task> done = std::move(m_task);
        if (crashed || exitCode != 0) {
            endLoad(false, *errorText);
            return;
        }
        for (AppUpdate& update : *updates) {
            const auto state = states->find(update.package);
            update.ready = state == states->end() || state->second;
        }
        std::sort(updates->begin(), updates->end(),
                  [](const AppUpdate& a, const AppUpdate& b) { return a.package < b.package; });
        m_updates = std::move(*updates);
        listPresence();
    };
    std::vector<std::string> arguments{"store-list"};
    if (refresh)
        arguments.push_back("--refresh");
    if (!m_task->start(std::move(arguments), false)) {
        m_task.reset();
        endLoad(false, "dot-update cannot be started");
    }
}

void Apps::listPresence()
{
    if (m_watched.empty()) {
        m_presence.clear();
        endLoad(true, {});
        return;
    }
    auto presence = std::make_shared<std::map<std::string, Presence>>();
    auto errorText = std::make_shared<std::string>();
    m_task = std::make_unique<Task>();
    m_task->onRecord = [presence, errorText](const Task::Fields& fields) {
        if (fields.size() >= 4 && fields[0] == "installed") {
            Presence::Origin origin = Presence::Origin::System;
            if (fields[3] == "store")
                origin = Presence::Origin::Store;
            else if (fields[3] == "user")
                origin = Presence::Origin::User;
            (*presence)[fields[1]] = {fields[2], origin};
        } else if (fields.size() >= 2 && fields[0] == "error") {
            *errorText = fields[1];
        }
    };
    m_task->onFinished = [this, presence, errorText](int exitCode, bool crashed) {
        const std::unique_ptr<Task> done = std::move(m_task);
        if (crashed || exitCode != 0) {
            endLoad(false, *errorText);
            return;
        }
        m_presence = std::move(*presence);
        endLoad(true, {});
    };
    std::vector<std::string> arguments{"installed"};
    arguments.insert(arguments.end(), m_watched.begin(), m_watched.end());
    if (!m_task->start(std::move(arguments), false)) {
        m_task.reset();
        endLoad(false, "dot-update cannot be started");
    }
}

void Apps::endLoad(bool ok, const std::string& error)
{
    m_loading = false;
    if (ok) {
        m_loaded = true;
        m_error.clear();
    } else {
        m_error = error;
    }
    changed.emit();
    loadFinished.emit(ok);
}

void Apps::install(const std::string& package)
{
    run(Action::Installing, "store-install", package);
}

void Apps::update(const std::string& package)
{
    run(Action::Updating, "store-update", package);
}

void Apps::remove(const std::string& package)
{
    run(Action::Removing, "store-remove", package);
}

void Apps::cancel()
{
    if (canCancel() && m_task)
        m_task->stop();
}

void Apps::run(Action action, const char* command, const std::string& package)
{
    if (isBusy() || m_loading || package.empty())
        return;
    m_action = action;
    m_busyPackage = package;
    m_phase = action == Action::Removing ? Phase::Installing : Phase::Downloading;
    m_progress = -1;
    m_error.clear();
    m_blockedBy.clear();

    auto errorText = std::make_shared<std::string>();
    auto blocked = std::make_shared<std::string>();
    m_task = std::make_unique<Task>();
    m_task->onRecord = [this, errorText, blocked](const Task::Fields& fields) {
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
        } else if (fields[0] == "blocked") {
            *blocked = fields[1];
        }
    };
    m_task->onFinished = [this, errorText, blocked](int exitCode, bool crashed) {
        const std::unique_ptr<Task> done = std::move(m_task);
        const std::string package = std::exchange(m_busyPackage, {});
        m_action = Action::None;
        Result result;
        if (crashed) {
            result = Result::Failed;
            m_error = *errorText;
        } else if (exitCode == 0) {
            result = Result::Done;
        } else if (exitCode == kWaitsForSystem) {
            result = Result::WaitsForSystem;
            m_blockedBy = *blocked;
        } else if (exitCode == Task::kCancelled) {
            result = Result::Cancelled;
        } else if (Task::isNotAuthorized(exitCode)) {
            result = Result::NotAuthorized;
        } else {
            result = Result::Failed;
            m_error = *errorText;
        }
        changed.emit();
        finished.emit(package, result);
        if (result == Result::Done)
            load(false);
    };
    changed.emit();
    if (!m_task->start({command, "--cancel-on-eof", package}, true)) {
        m_task.reset();
        m_action = Action::None;
        m_busyPackage.clear();
        m_error = "dot-update cannot be started";
        changed.emit();
        finished.emit(package, Result::Failed);
    }
}

} // namespace dot::store
