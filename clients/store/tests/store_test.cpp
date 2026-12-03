// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "base/event_loop.h"
#include "base/file.h"
#include "dot/store/apps.h"
#include "dot/store/catalog.h"

using namespace dot;
using namespace dot::base;
using namespace dot::store;
using namespace std::chrono_literals;

namespace {

std::string fixture()
{
    std::ifstream in(CATALOG_FIXTURE);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

class StoreTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        setenv("DOT_UPDATE", FAKE_DOT_UPDATE, 1);
        for (const char* name : {"FAKE_INSTALLED", "FAKE_STORE_LIST", "FAKE_RUN", "FAKE_RUN_RC", "FAKE_WAIT",
                                 "FAKE_INSTALLED_RC", "FAKE_STORE_LIST_RC", "FAKE_LOG", "FAKE_PRESENT"})
            unsetenv(name);
        m_dir = std::filesystem::temp_directory_path() / ("store-test-" + std::to_string(::getpid()));
        std::filesystem::remove_all(m_dir);
        std::filesystem::create_directories(m_dir / "release");
        setenv("DOT_STORE_CACHE", (m_dir / "cache").c_str(), 1);
        setenv("DOT_STORE_CATALOG_URL", ("file://" + (m_dir / "release").string()).c_str(), 1);
        setenv("FAKE_LOG", (m_dir / "log").c_str(), 1);
    }

    void TearDown() override
    {
        unsetenv("DOT_UPDATE");
        unsetenv("DOT_STORE_CACHE");
        unsetenv("DOT_STORE_CATALOG_URL");
        std::filesystem::remove_all(m_dir);
    }

    bool waitFor(const std::function<bool()>& condition)
    {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!condition()) {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            const int timer = m_loop.startTimer(5ms, false, [this] { m_loop.quit(); });
            m_loop.run();
            m_loop.stopTimer(timer);
        }
        return true;
    }

    void put(const std::string& name, const std::string& text)
    {
        std::ofstream(m_dir / "release" / name) << text;
    }

    std::string log()
    {
        return file::read((m_dir / "log").string()).value_or("");
    }

    EventLoop m_loop;
    std::filesystem::path m_dir;
};

TEST(Catalog, ParsesTheFixtureAndDropsWhatItCannotUse)
{
    const std::optional<Catalog> catalog = Catalog::parse(fixture());
    ASSERT_TRUE(catalog);
    // The duplicate category, the app of an unknown category, the duplicate id and the
    // entry without an id are left out.
    ASSERT_EQ(catalog->categories().size(), 2u);
    ASSERT_EQ(catalog->apps().size(), 2u);
    const App* photo = catalog->find("photocraft");
    ASSERT_TRUE(photo);
    EXPECT_EQ(photo->package, "ai.storyteller.photocraft");
    EXPECT_EQ(photo->repo, "dot-apps");
    EXPECT_EQ(photo->summary.in("id_ID"), "Mengedit foto");
    EXPECT_EQ(photo->summary.in("en"), "Edit photos and layered PSD documents");
    EXPECT_EQ(photo->name.in("id"), "PhotoCraft");
    ASSERT_EQ(photo->description("en").size(), 2u);
    EXPECT_EQ(photo->description("en")[1].items, (std::vector<std::string>{"Layers", "Masks"}));
    // No Indonesian description: English.
    EXPECT_EQ(&photo->description("id"), &photo->description("en"));
    ASSERT_EQ(photo->screenshots.size(), 1u);
    EXPECT_EQ(photo->screenshots[0].width, 1600);
    EXPECT_EQ(photo->desktopId, "ai.storyteller.photocraft.desktop");
    EXPECT_FALSE(photo->proprietary);
    // An icon name that is not a plain file name is dropped.
    EXPECT_EQ(catalog->find("gridcraft")->icon, "");
    EXPECT_EQ(catalog->findPackage("ai.storyteller.gridcraft"), catalog->find("gridcraft"));
    EXPECT_EQ(catalog->find("steam"), nullptr);
}

TEST(Catalog, HomeKeepsOnlyKnownApps)
{
    const std::optional<Catalog> catalog = Catalog::parse(fixture());
    ASSERT_TRUE(catalog);
    ASSERT_EQ(catalog->featured().size(), 1u);
    EXPECT_EQ(catalog->featured()[0].title.in("id"), "Foto");
    ASSERT_EQ(catalog->rows().size(), 1u);
    EXPECT_EQ(catalog->rows()[0].apps, (std::vector<std::string>{"gridcraft", "photocraft"}));
    EXPECT_EQ(catalog->inCategory("work").size(), 1u);
}

TEST(Catalog, SearchesNamesFirstInEitherLanguage)
{
    const std::optional<Catalog> catalog = Catalog::parse(fixture());
    ASSERT_TRUE(catalog);
    auto ids = [&](std::string_view q) {
        std::vector<std::string> out;
        for (const App* app : catalog->search(q))
            out.push_back(app->id);
        return out;
    };
    EXPECT_EQ(ids("photo"), (std::vector<std::string>{"photocraft"}));
    EXPECT_EQ(ids("  MENGEDIT  "), (std::vector<std::string>{"photocraft"}));
    EXPECT_EQ(ids("craft"), (std::vector<std::string>{"photocraft", "gridcraft"}));
    // "data" is in GridCraft's summary only; "edit" in PhotoCraft's summary only.
    EXPECT_EQ(ids("data"), (std::vector<std::string>{"gridcraft"}));
    EXPECT_TRUE(ids("craft nothing").empty());
    EXPECT_TRUE(ids("").empty());
}

TEST(Catalog, RefusesOtherFormats)
{
    EXPECT_FALSE(Catalog::parse("not json"));
    EXPECT_FALSE(Catalog::parse(R"({"format":2,"apps":[]})"));
    EXPECT_FALSE(Catalog::parse(R"({"format":1})"));
}

TEST_F(StoreTest, RefreshDownloadsAndCaches)
{
    put("catalog.json", fixture());
    CatalogSource source;
    EXPECT_FALSE(source.loadCached());
    bool done = false, ok = false;
    auto sub = source.refreshFinished.connect([&](bool result) { done = true; ok = result; });
    source.refresh();
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_TRUE(ok) << source.error();
    ASSERT_TRUE(source.catalog());
    EXPECT_EQ(source.catalog()->apps().size(), 2u);

    CatalogSource again;
    EXPECT_TRUE(again.loadCached());
    EXPECT_EQ(again.catalog()->generated(), "2026-12-03T00:47:55Z");
}

TEST_F(StoreTest, ABrokenDownloadKeepsTheCachedCatalogue)
{
    put("catalog.json", fixture());
    CatalogSource source;
    bool done = false, ok = true;
    auto sub = source.refreshFinished.connect([&](bool result) { done = true; ok = result; });
    source.refresh();
    ASSERT_TRUE(waitFor([&] { return done; }));
    put("catalog.json", "{broken");
    done = false;
    source.refresh();
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_FALSE(ok);
    EXPECT_EQ(source.error(), "the catalogue cannot be read");
    CatalogSource cached;
    EXPECT_TRUE(cached.loadCached());

    std::filesystem::remove(m_dir / "release" / "catalog.json");
    done = false;
    source.refresh();
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_FALSE(ok);
    EXPECT_EQ(source.error(), "the catalogue cannot be downloaded");
    EXPECT_TRUE(source.catalog());
}

TEST_F(StoreTest, IconsAreFetchedOnce)
{
    put("catalog.json", fixture());
    put("icon-photocraft.png", "png");
    CatalogSource source;
    bool done = false;
    auto sub = source.refreshFinished.connect([&](bool) { done = true; });
    source.refresh();
    ASSERT_TRUE(waitFor([&] { return done; }));
    const App& photo = *source.catalog()->find("photocraft");
    EXPECT_EQ(source.iconPath(photo), "");
    std::string ready;
    auto icon = source.iconReady.connect([&](std::string id) { ready = id; });
    source.fetchIcon(photo);
    ASSERT_TRUE(waitFor([&] { return !ready.empty(); }));
    EXPECT_EQ(ready, "photocraft");
    EXPECT_EQ(file::read(source.iconPath(photo)).value_or(""), "png");
}

TEST_F(StoreTest, ScreenshotsComeOnlyFromTheWeb)
{
    std::string catalog = fixture();
    const std::string from = "https://example.org/1.jpg";
    catalog.replace(catalog.find(from), from.size(), "file:///etc/passwd");
    put("catalog.json", catalog);
    CatalogSource source;
    bool done = false;
    auto sub = source.refreshFinished.connect([&](bool) { done = true; });
    source.refresh();
    ASSERT_TRUE(waitFor([&] { return done; }));
    const App& photo = *source.catalog()->find("photocraft");
    bool ready = false;
    auto shot = source.screenshotReady.connect([&](std::string) { ready = true; });
    source.fetchScreenshot(photo);
    EXPECT_FALSE(ready);
    EXPECT_EQ(source.screenshotPath(photo), "");
    EXPECT_FALSE(std::filesystem::exists(m_dir / "cache" / "shots" / "photocraft.part"));
}

TEST_F(StoreTest, LoadListsInstalledAppsAndTheirUpdates)
{
    setenv("FAKE_INSTALLED", "app\tai.storyteller.photocraft\t0.23.1-1\napp\tmicro\t2.0.15-3\n", 1);
    setenv("FAKE_STORE_LIST",
           "package\tmicro\t2.0.16-1\tA text editor\npackage\tai.storyteller.photocraft\t0.24.0-1\tPhotos\n"
           "state\tmicro\tsystem\nstate\tai.storyteller.photocraft\tready\n", 1);
    Apps apps;
    bool done = false, ok = false;
    auto sub = apps.loadFinished.connect([&](bool result) { done = true; ok = result; });
    apps.load(true);
    EXPECT_TRUE(apps.isLoading());
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_TRUE(ok);
    ASSERT_EQ(apps.installed().size(), 2u);
    EXPECT_EQ(apps.installed()[0].package, "ai.storyteller.photocraft");
    EXPECT_TRUE(apps.isInstalled("micro"));
    EXPECT_FALSE(apps.isInstalled("vim"));
    ASSERT_TRUE(apps.updateOf("micro"));
    EXPECT_FALSE(apps.updateOf("micro")->ready);
    EXPECT_TRUE(apps.updateOf("ai.storyteller.photocraft")->ready);
    EXPECT_EQ(apps.updateOf("ai.storyteller.photocraft")->version, "0.24.0-1");
    EXPECT_EQ(log(), "store-installed\nstore-list --refresh\n");
}

TEST_F(StoreTest, PresenceOfTheCataloguePackages)
{
    setenv("FAKE_PRESENT", "installed\tvlc\t3.0.24-1\tuser\ninstalled\tbash\t5.3-1\tsystem\n"
                           "installed\tmicro\t2.0.15-3\tstore\n", 1);
    Apps apps;
    apps.setWatched({"vlc", "bash", "micro", "gimp"});
    bool done = false;
    auto sub = apps.loadFinished.connect([&](bool) { done = true; });
    apps.load();
    ASSERT_TRUE(waitFor([&] { return done; }));
    ASSERT_TRUE(apps.presenceOf("vlc"));
    EXPECT_EQ(apps.presenceOf("vlc")->origin, Presence::Origin::User);
    EXPECT_EQ(apps.presenceOf("vlc")->version, "3.0.24-1");
    EXPECT_EQ(apps.presenceOf("bash")->origin, Presence::Origin::System);
    EXPECT_EQ(apps.presenceOf("micro")->origin, Presence::Origin::Store);
    EXPECT_EQ(apps.presenceOf("gimp"), nullptr);
    EXPECT_EQ(log(), "store-installed\nstore-list\ninstalled vlc bash micro gimp\n");
}

TEST_F(StoreTest, AFailedListKeepsTheError)
{
    setenv("FAKE_STORE_LIST", "error\tno network\n", 1);
    setenv("FAKE_STORE_LIST_RC", "1", 1);
    Apps apps;
    bool done = false, ok = true;
    auto sub = apps.loadFinished.connect([&](bool result) { done = true; ok = result; });
    apps.load();
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_FALSE(ok);
    EXPECT_EQ(apps.error(), "no network");
    EXPECT_FALSE(apps.isLoaded());
}

TEST_F(StoreTest, InstallReportsProgressThenLoadsAgain)
{
    setenv("FAKE_RUN", "phase\tdownloading\nprogress\t50\nphase\tinstalling\nprogress\t100\n", 1);
    setenv("FAKE_INSTALLED", "app\tmicro\t2.0.15-3\n", 1);
    Apps apps;
    std::vector<int> seen;
    auto changes = apps.changed.connect([&] {
        if (apps.isBusy())
            seen.push_back(apps.progress());
    });
    std::string package;
    Apps::Result result = Apps::Result::Failed;
    bool loaded = false;
    auto fin = apps.finished.connect([&](std::string p, Apps::Result r) { package = p; result = r; });
    auto load = apps.loadFinished.connect([&](bool) { loaded = true; });
    apps.install("micro");
    EXPECT_TRUE(apps.isBusy());
    EXPECT_EQ(apps.action(), Apps::Action::Installing);
    EXPECT_EQ(apps.busyPackage(), "micro");
    apps.remove("other");    // ignored while busy
    ASSERT_TRUE(waitFor([&] { return loaded; }));
    EXPECT_EQ(package, "micro");
    EXPECT_EQ(result, Apps::Result::Done);
    EXPECT_TRUE(apps.isInstalled("micro"));
    EXPECT_NE(std::find(seen.begin(), seen.end(), 50), seen.end());
    EXPECT_EQ(log(), "store-install --cancel-on-eof micro\nstore-installed\nstore-list\n");
}

TEST_F(StoreTest, AnUpdateThatNeedsTheSystemWaits)
{
    setenv("FAKE_RUN", "blocked\tlibfoo\n", 1);
    setenv("FAKE_RUN_RC", "3", 1);
    Apps apps;
    bool done = false;
    Apps::Result result = Apps::Result::Done;
    auto fin = apps.finished.connect([&](std::string, Apps::Result r) { done = true; result = r; });
    apps.update("micro");
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_EQ(result, Apps::Result::WaitsForSystem);
    EXPECT_EQ(apps.blockedBy(), "libfoo");
    EXPECT_FALSE(apps.isBusy());
    // Nothing changed, so nothing is loaded again.
    EXPECT_EQ(log(), "store-update --cancel-on-eof micro\n");
}

TEST_F(StoreTest, CancelAndRefusal)
{
    setenv("FAKE_WAIT", "1", 1);
    setenv("FAKE_RUN", "phase\tdownloading\n", 1);
    Apps apps;
    bool done = false;
    Apps::Result result = Apps::Result::Done;
    auto fin = apps.finished.connect([&](std::string, Apps::Result r) { done = true; result = r; });
    apps.install("micro");
    ASSERT_TRUE(waitFor([&] { return apps.phase() == Apps::Phase::Downloading && apps.canCancel(); }));
    apps.cancel();
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_EQ(result, Apps::Result::Cancelled);

    unsetenv("FAKE_WAIT");
    setenv("FAKE_RUN", "", 1);
    setenv("FAKE_RUN_RC", "126", 1);
    done = false;
    apps.remove("micro");
    EXPECT_EQ(apps.action(), Apps::Action::Removing);
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_EQ(result, Apps::Result::NotAuthorized);

    setenv("FAKE_RUN", "error\tdisk full\n", 1);
    setenv("FAKE_RUN_RC", "1", 1);
    done = false;
    apps.install("micro");
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_EQ(result, Apps::Result::Failed);
    EXPECT_EQ(apps.error(), "disk full");
}

} // namespace
