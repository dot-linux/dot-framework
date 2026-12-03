// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/process.h"
#include "base/signal.h"

namespace dot::store {

// A text of the catalogue in English and, when Dot wrote one, Indonesian.
struct Text
{
    std::string en;
    std::string id;
    // The text in `language` ("en", "id", or a locale such as "id_ID"), else English.
    const std::string& in(std::string_view language) const;
    bool empty() const { return en.empty() && id.empty(); }
};

// One paragraph or one list of a description.
struct Block
{
    std::string paragraph;
    // Set when the block is a list; `paragraph` is empty then.
    std::vector<std::string> items;
};

struct Screenshot
{
    std::string url;
    Text caption;
    int width = 0;
    int height = 0;
};

// An application of the catalogue (dot-linux-apps/store, catalog.json format 1).
struct App
{
    std::string id;
    // The pacman package that installs it.
    std::string package;
    // Where the package comes from: core, extra, multilib or dot-apps.
    std::string repo;
    std::string category;
    Text name;
    Text summary;
    // Dot's own note, may be empty.
    Text note;
    std::vector<Block> descriptionEn;
    std::vector<Block> descriptionId;
    std::vector<Screenshot> screenshots;
    std::string developer;
    std::string licence;
    bool proprietary = false;
    std::string homepage;
    // The desktop file of the installed application, for Open.
    std::string desktopId;
    // The icon's file name in the catalogue release; empty when it has none.
    std::string icon;

    const std::vector<Block>& description(std::string_view language) const;
};

struct Category
{
    std::string id;
    Text name;
};

struct Featured
{
    std::string app;
    Text title;
    Text text;
};

struct Row
{
    Text title;
    std::vector<std::string> apps;
};

// The parsed catalogue. Entries it cannot use (no id or package, an unknown category)
// are left out rather than failing the whole catalogue.
class Catalog
{
public:
    static std::optional<Catalog> parse(std::string_view json);

    const std::string& generated() const { return m_generated; }
    const std::vector<Category>& categories() const { return m_categories; }
    const std::vector<App>& apps() const { return m_apps; }
    const std::vector<Featured>& featured() const { return m_featured; }
    const std::vector<Row>& rows() const { return m_rows; }

    const App* find(std::string_view id) const;
    const App* findPackage(std::string_view package) const;
    // In the catalogue's order.
    std::vector<const App*> inCategory(std::string_view category) const;
    // Every word of `query` must appear, ignoring case, in the name, the summary,
    // the note or the developer, in either language; names first.
    std::vector<const App*> search(std::string_view query) const;

private:
    std::string m_generated;
    std::vector<Category> m_categories;
    std::vector<App> m_apps;
    std::vector<Featured> m_featured;
    std::vector<Row> m_rows;
};

// The catalogue as this user's store sees it: the copy in ~/.cache/dot-store, refreshed
// from the catalogue release with curl, and the icons fetched as they are needed.
//
// DOT_STORE_CATALOG_URL replaces the release's address (a file:// address in the tests);
// DOT_STORE_CACHE replaces the cache folder.
class CatalogSource
{
public:
    CatalogSource();
    ~CatalogSource();

    CatalogSource(const CatalogSource&) = delete;
    CatalogSource& operator=(const CatalogSource&) = delete;

    // Null until a catalogue was loaded or fetched.
    const Catalog* catalog() const { return m_catalog.get(); }
    bool isRefreshing() const { return m_refresh != nullptr; }
    // The text of the last failed refresh.
    const std::string& error() const { return m_error; }

    // Reads the cached copy, if any; true when it could be used.
    bool loadCached();
    // Downloads the catalogue again; the cached copy is replaced only by one that parses.
    void refresh();
    // The local file of the application's icon, or empty while it is not fetched.
    std::string iconPath(const App& app) const;
    // Fetches the icon unless it is cached; iconReady follows with the app's id.
    void fetchIcon(const App& app);

    // The application's first screenshot, saved as shots/<id>; the same as the icon's.
    std::string screenshotPath(const App& app) const;
    void fetchScreenshot(const App& app);

    base::Signal<> changed;
    base::Signal<bool> refreshFinished;
    base::Signal<std::string> iconReady;
    base::Signal<std::string> screenshotReady;

    static std::string baseUrl();
    std::string cacheDirectory() const;

private:
    bool use(const std::string& text);
    void fetch(const std::string& url, const std::string& target, const std::string& id,
               base::Signal<std::string>& ready);

    std::unique_ptr<Catalog> m_catalog;
    std::unique_ptr<base::Process> m_refresh;
    std::vector<std::unique_ptr<base::Process>> m_downloads;
    std::string m_error;
};

} // namespace dot::store
