// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "base/event_loop.h"
#include "dot/update/installer.h"
#include "dot/update/updates.h"

using namespace dot;
using namespace dot::base;
using namespace dot::update;
using namespace std::chrono_literals;

namespace {

class UpdateClientTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        setenv("DOT_UPDATE", FAKE_DOT_UPDATE, 1);
        for (const char* name : {"FAKE_LIST", "FAKE_RUN", "FAKE_LIST_RC", "FAKE_RUN_RC", "FAKE_STATUS", "FAKE_WAIT",
                                 "FAKE_LOOKUP_RC", "FAKE_LOG"})
            unsetenv(name);
        // Two updates, listed out of order.
        setenv("FAKE_LIST", "package\ttzdata\t2026f-1\ttime zone data\npackage\topenssl\t3.5.4-2\tSecure Sockets Layer toolkit\n", 1);
    }

    void TearDown() override { unsetenv("DOT_UPDATE"); }

    bool waitFor(const std::function<bool()>& condition)
    {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!condition()) {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            runFor(5ms);
        }
        return true;
    }

    void runFor(std::chrono::milliseconds time)
    {
        const int timer = m_loop.startTimer(time, false, [this] { m_loop.quit(); });
        m_loop.run();
        m_loop.stopTimer(timer);
    }

    bool settlesIn(Updates& updates, Updates::State state)
    {
        return waitFor([&] { return updates.state() == state; });
    }

    bool settlesIn(Installer& installer, Installer::State state)
    {
        return waitFor([&] { return installer.state() == state; });
    }

    EventLoop m_loop;
};

} // namespace

TEST_F(UpdateClientTest, ListsTheUpdatesSortedByName)
{
    Updates updates;
    EXPECT_EQ(updates.state(), Updates::State::Unknown);
    updates.load();
    EXPECT_EQ(updates.state(), Updates::State::Checking);
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));
    ASSERT_EQ(updates.packages().size(), 2u);
    EXPECT_EQ(updates.packages()[0].name, "openssl");
    EXPECT_EQ(updates.packages()[0].version, "3.5.4-2");
    EXPECT_EQ(updates.packages()[0].summary, "Secure Sockets Layer toolkit");
    EXPECT_EQ(updates.packages()[1].name, "tzdata");
}

TEST_F(UpdateClientTest, LoadsWithoutRefreshingAndChecksWithIt)
{
    char log[] = "/tmp/update-client-test-XXXXXX";
    const int fd = mkstemp(log);
    ASSERT_GE(fd, 0);
    close(fd);
    setenv("FAKE_LOG", log, 1);

    Updates updates;
    updates.load();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));
    updates.check();
    EXPECT_EQ(updates.state(), Updates::State::Checking);
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));

    std::string calls;
    if (FILE* file = fopen(log, "r")) {
        char line[256];
        while (fgets(line, sizeof line, file))
            calls += line;
        fclose(file);
    }
    remove(log);
    EXPECT_EQ(calls, "list\nlist --refresh\n");
}

TEST_F(UpdateClientTest, NothingPendingIsUpToDate)
{
    setenv("FAKE_LIST", "", 1);
    Updates updates;
    bool finished = false;
    bool succeeded = false;
    auto subscription = updates.checkFinished.connect([&](bool ok) { finished = true; succeeded = ok; });
    updates.check();
    ASSERT_TRUE(settlesIn(updates, Updates::State::UpToDate));
    EXPECT_TRUE(finished);
    EXPECT_TRUE(succeeded);
    EXPECT_TRUE(updates.packages().empty());
}

TEST_F(UpdateClientTest, AFailedCheckIsAnErrorWithTheMessage)
{
    setenv("FAKE_LIST", "error\tCannot download the package lists\n", 1);
    setenv("FAKE_LIST_RC", "1", 1);
    Updates updates;
    updates.check();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Error));
    EXPECT_EQ(updates.error(), "Cannot download the package lists");

    // A later check starts over.
    setenv("FAKE_LIST", "package\ta\t1\tx\n", 1);
    setenv("FAKE_LIST_RC", "0", 1);
    updates.check();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));
    EXPECT_EQ(updates.error(), "");
}

TEST_F(UpdateClientTest, AFailedBackgroundCheckChangesNothing)
{
    Updates updates;
    updates.load();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));

    setenv("FAKE_LIST", "", 1);
    setenv("FAKE_LIST_RC", "1", 1);
    bool ok = true;
    bool finished = false;
    auto subscription = updates.checkFinished.connect([&](bool success) { finished = true; ok = success; });
    updates.checkInBackground();
    EXPECT_TRUE(updates.isCheckingInBackground());
    EXPECT_EQ(updates.state(), Updates::State::Available);
    ASSERT_TRUE(waitFor([&] { return finished; }));
    EXPECT_FALSE(ok);
    EXPECT_EQ(updates.state(), Updates::State::Available);
    EXPECT_EQ(updates.packages().size(), 2u);
    EXPECT_FALSE(updates.isCheckingInBackground());
}

TEST_F(UpdateClientTest, UpdatesDownloadingThenInstalling)
{
    Updates updates;
    updates.load();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));

    setenv("FAKE_RUN", "phase\tdownloading\nprogress\t0\nprogress\t50\nphase\tinstalling\nprogress\t25\nprogress\t100\n", 1);
    // After the update the list is empty.
    std::vector<std::pair<Updates::Phase, int>> steps;
    bool installed = false;
    auto changed = updates.changed.connect([&] {
        if (updates.state() == Updates::State::Updating)
            steps.emplace_back(updates.phase(), updates.progress());
    });
    auto done = updates.installed.connect([&] { installed = true; });
    setenv("FAKE_LIST", "", 1);
    updates.update();
    EXPECT_EQ(updates.state(), Updates::State::Updating);
    ASSERT_TRUE(settlesIn(updates, Updates::State::UpToDate));
    EXPECT_TRUE(installed);
    ASSERT_GE(steps.size(), 5u);
    EXPECT_EQ(steps.front().first, Updates::Phase::Downloading);
    bool sawInstallingAt25 = false;
    for (const auto& [phase, progress] : steps)
        sawInstallingAt25 = sawInstallingAt25 || (phase == Updates::Phase::Installing && progress == 25);
    EXPECT_TRUE(sawInstallingAt25);
}

TEST_F(UpdateClientTest, ADismissedAuthorizationLeavesTheUpdatesAvailable)
{
    Updates updates;
    updates.load();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));
    setenv("FAKE_RUN_RC", "126", 1);
    updates.update();
    ASSERT_TRUE(waitFor([&] { return updates.state() == Updates::State::Available && !updates.isBusy(); }));
    EXPECT_EQ(updates.packages().size(), 2u);
    EXPECT_EQ(updates.error(), "");
}

TEST_F(UpdateClientTest, AFailedUpdateIsAnError)
{
    Updates updates;
    updates.load();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));
    setenv("FAKE_RUN", "phase\tdownloading\nerror\tfailed to commit transaction\n", 1);
    setenv("FAKE_RUN_RC", "1", 1);
    updates.update();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Error));
    EXPECT_EQ(updates.error(), "failed to commit transaction");
}

TEST_F(UpdateClientTest, AStoppedUpdateIsAvailableAgain)
{
    Updates updates;
    updates.load();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));
    setenv("FAKE_RUN", "phase\tdownloading\nprogress\t10\n", 1);
    setenv("FAKE_WAIT", "1", 1);
    updates.update();
    ASSERT_TRUE(waitFor([&] { return updates.progress() == 10; }));
    EXPECT_TRUE(updates.canCancel());
    updates.cancel();
    ASSERT_TRUE(waitFor([&] { return updates.state() == Updates::State::Available; }));
    EXPECT_EQ(updates.packages().size(), 2u);
}

TEST_F(UpdateClientTest, NothingStopsAnUpdateThatIsInstalling)
{
    Updates updates;
    updates.load();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));
    setenv("FAKE_RUN", "phase\tinstalling\nprogress\t10\n", 1);
    setenv("FAKE_WAIT", "1", 1);
    updates.update();
    ASSERT_TRUE(waitFor([&] { return updates.phase() == Updates::Phase::Installing && updates.progress() == 10; }));
    EXPECT_FALSE(updates.canCancel());
    updates.cancel();
    runFor(100ms);
    EXPECT_EQ(updates.state(), Updates::State::Updating);
}

TEST_F(UpdateClientTest, ACheckTakesOverFromABackgroundOne)
{
    Updates updates;
    updates.checkInBackground();
    EXPECT_TRUE(updates.isCheckingInBackground());
    updates.check();
    EXPECT_FALSE(updates.isCheckingInBackground());
    EXPECT_EQ(updates.state(), Updates::State::Checking);
    ASSERT_TRUE(settlesIn(updates, Updates::State::Available));
}

TEST_F(UpdateClientTest, AMissingProgramIsAnError)
{
    setenv("DOT_UPDATE", "/nonexistent/dot-update", 1);
    Updates updates;
    updates.check();
    ASSERT_TRUE(settlesIn(updates, Updates::State::Error));
    EXPECT_FALSE(updates.error().empty());
}

TEST_F(UpdateClientTest, InstallsAPackageThatIsAvailable)
{
    setenv("FAKE_STATUS", "available", 1);
    setenv("FAKE_RUN", "phase\tdownloading\nprogress\t50\nphase\tinstalling\nprogress\t0\nprogress\t100\n", 1);
    Installer installer;
    std::vector<int> progress;
    auto changed = installer.changed.connect([&] { progress.push_back(installer.progress()); });
    installer.install("dot-reef");
    EXPECT_EQ(installer.state(), Installer::State::Looking);
    ASSERT_TRUE(settlesIn(installer, Installer::State::Installed));
    // The download is the first half, the installation the second, never going back.
    int highest = -1;
    for (int value : progress) {
        EXPECT_GE(value, highest);
        highest = std::max(highest, value);
    }
    EXPECT_EQ(highest, 100);
}

TEST_F(UpdateClientTest, AnInstalledPackageIsInstalledAtOnce)
{
    setenv("FAKE_STATUS", "installed", 1);
    Installer installer;
    installer.install("bash");
    ASSERT_TRUE(settlesIn(installer, Installer::State::Installed));
}

TEST_F(UpdateClientTest, ANameNoSourceHasIsUnavailable)
{
    setenv("FAKE_STATUS", "unavailable", 1);
    Installer installer;
    installer.install("nothing-like-it");
    ASSERT_TRUE(settlesIn(installer, Installer::State::Unavailable));
}

TEST_F(UpdateClientTest, AFailedInstallIsAnErrorAndADismissedPromptIsIdle)
{
    setenv("FAKE_STATUS", "available", 1);
    setenv("FAKE_RUN", "error\tconflicting files\n", 1);
    setenv("FAKE_RUN_RC", "1", 1);
    Installer installer;
    installer.install("dot-reef");
    ASSERT_TRUE(settlesIn(installer, Installer::State::Error));
    EXPECT_EQ(installer.error(), "conflicting files");

    setenv("FAKE_RUN", "", 1);
    setenv("FAKE_RUN_RC", "126", 1);
    installer.install("dot-reef");
    ASSERT_TRUE(settlesIn(installer, Installer::State::Idle));
}

TEST_F(UpdateClientTest, AStopWhileDownloadingIsIdleAgain)
{
    setenv("FAKE_STATUS", "available", 1);
    setenv("FAKE_RUN", "phase\tdownloading\nprogress\t20\n", 1);
    setenv("FAKE_WAIT", "1", 1);
    Installer installer;
    installer.install("dot-reef");
    ASSERT_TRUE(settlesIn(installer, Installer::State::Downloading));
    EXPECT_TRUE(installer.canCancel());
    installer.cancel();
    ASSERT_TRUE(settlesIn(installer, Installer::State::Idle));
}
