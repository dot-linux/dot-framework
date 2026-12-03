// SPDX-FileCopyrightText: 2026 Dot
// SPDX-License-Identifier: BSD-3-Clause

#include "dot/store/catalog.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <system_error>

#include "base/file.h"
#include "base/json.h"
#include "base/paths.h"

namespace dot::store {

namespace json = base::json;

static constexpr const char* kReleaseUrl = "https://github.com/dot-linux-apps/store/releases/download/catalog";

const std::string& Text::in(std::string_view language) const
{
    if (language.substr(0, 2) == "id" && !id.empty())
        return id;
    return en.empty() ? id : en;
}

const std::vector<Block>& App::description(std::string_view language) const
{
    if (language.substr(0, 2) == "id" && !descriptionId.empty())
        return descriptionId;
    return descriptionEn;
}

static Text textOf(const json::Value& value)
{
    Text text;
    if (value.isObject()) {
        text.en = value["en"].toString();
        text.id = value["id"].toString();
    }
    return text;
}

static std::vector<Block> blocksOf(const json::Value& value)
{
    std::vector<Block> blocks;
    if (!value.isArray())
        return blocks;
    for (const json::Value& item : value.toArray()) {
        Block block;
        if (item.contains("p")) {
            block.paragraph = item["p"].toString();
        } else if (item["list"].isArray()) {
            for (const json::Value& entry : item["list"].toArray())
                if (entry.isString())
                    block.items.push_back(entry.toString());
        }
        if (!block.paragraph.empty() || !block.items.empty())
            blocks.push_back(std::move(block));
    }
    return blocks;
}

static std::vector<std::string> stringsOf(const json::Value& value)
{
    std::vector<std::string> out;
    if (value.isArray())
        for (const json::Value& item : value.toArray())
            if (item.isString())
                out.push_back(item.toString());
    return out;
}

std::optional<Catalog> Catalog::parse(std::string_view text)
{
    const std::optional<json::Value> root = json::Value::parse(text);
    if (!root || !root->isObject() || (*root)["format"].toInt() != 1 || !(*root)["apps"].isArray())
        return std::nullopt;
    Catalog catalog;
    catalog.m_generated = (*root)["generated"].toString();

    std::set<std::string, std::less<>> categories;
    if ((*root)["categories"].isArray()) {
        for (const json::Value& value : (*root)["categories"].toArray()) {
            Category category{value["id"].toString(), textOf(value["name"])};
            if (category.id.empty() || !categories.insert(category.id).second)
                continue;
            catalog.m_categories.push_back(std::move(category));
        }
    }

    std::set<std::string, std::less<>> ids;
    for (const json::Value& value : (*root)["apps"].toArray()) {
        App app;
        app.id = value["id"].toString();
        app.package = value["package"].toString();
        app.category = value["category"].toString();
        if (app.id.empty() || app.package.empty() || !categories.count(app.category) || !ids.insert(app.id).second)
            continue;
        app.repo = value["repo"].toString();
        app.name = textOf(value["name"]);
        if (app.name.empty())
            app.name.en = app.id;
        app.summary = textOf(value["summary"]);
        app.note = textOf(value["note"]);
        app.descriptionEn = blocksOf(value["description"]["en"]);
        app.descriptionId = blocksOf(value["description"]["id"]);
        if (value["screenshots"].isArray()) {
            for (const json::Value& shot : value["screenshots"].toArray()) {
                Screenshot screenshot{shot["url"].toString(), textOf(shot["caption"]),
                                      int(shot["width"].toInt()), int(shot["height"].toInt())};
                if (!screenshot.url.empty())
                    app.screenshots.push_back(std::move(screenshot));
            }
        }
        app.developer = value["developer"].toString();
        app.licence = value["licence"].toString();
        app.proprietary = value["proprietary"].toBool();
        app.homepage = value["homepage"].toString();
        app.desktopId = value["desktop_id"].toString();
        app.icon = value["icon"].toString();
        // Only a plain file name: it is joined to the cache folder and to the release address.
        if (app.icon.find('/') != std::string::npos || app.icon.find("..") != std::string::npos)
            app.icon.clear();
        catalog.m_apps.push_back(std::move(app));
    }

    const json::Value& home = (*root)["home"];
    if (home["featured"].isArray()) {
        for (const json::Value& value : home["featured"].toArray()) {
            Featured featured{value["app"].toString(), textOf(value["title"]), textOf(value["text"])};
            if (ids.count(featured.app))
                catalog.m_featured.push_back(std::move(featured));
        }
    }
    if (home["rows"].isArray()) {
        for (const json::Value& value : home["rows"].toArray()) {
            Row row{textOf(value["title"]), {}};
            for (std::string& id : stringsOf(value["apps"]))
                if (ids.count(id))
                    row.apps.push_back(std::move(id));
            if (!row.apps.empty())
                catalog.m_rows.push_back(std::move(row));
        }
    }
    return catalog;
}

const App* Catalog::find(std::string_view id) const
{
    for (const App& app : m_apps)
        if (app.id == id)
            return &app;
    return nullptr;
}

const App* Catalog::findPackage(std::string_view package) const
{
    for (const App& app : m_apps)
        if (app.package == package)
            return &app;
    return nullptr;
}

std::vector<const App*> Catalog::inCategory(std::string_view category) const
{
    std::vector<const App*> out;
    for (const App& app : m_apps)
        if (app.category == category)
            out.push_back(&app);
    return out;
}

static std::string lower(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<const App*> Catalog::search(std::string_view query) const
{
    std::vector<std::string> words;
    std::string word;
    for (char c : lower(query)) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!word.empty())
                words.push_back(std::move(word));
            word.clear();
        } else {
            word += c;
        }
    }
    if (!word.empty())
        words.push_back(std::move(word));
    if (words.empty())
        return {};

    std::vector<std::pair<int, const App*>> found;
    for (const App& app : m_apps) {
        const std::string name = lower(app.name.en + " " + app.name.id + " " + app.package);
        const std::string rest = lower(app.summary.en + " " + app.summary.id + " " + app.note.en + " " +
                                       app.note.id + " " + app.developer);
        bool all = true, inName = true;
        for (const std::string& w : words) {
            const bool n = name.find(w) != std::string::npos;
            if (!n && rest.find(w) == std::string::npos) {
                all = false;
                break;
            }
            inName = inName && n;
        }
        if (all)
            found.push_back({inName ? 0 : 1, &app});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<const App*> out;
    for (const auto& entry : found)
        out.push_back(entry.second);
    return out;
}

// ---------------------------------------------------------------- CatalogSource

CatalogSource::CatalogSource() = default;

CatalogSource::~CatalogSource() = default;

std::string CatalogSource::baseUrl()
{
    const char* override = std::getenv("DOT_STORE_CATALOG_URL");
    return override && *override ? std::string(override) : std::string(kReleaseUrl);
}

std::string CatalogSource::cacheDirectory() const
{
    const char* override = std::getenv("DOT_STORE_CACHE");
    return override && *override ? std::string(override) : base::paths::cacheHome() + "/dot-store";
}

bool CatalogSource::use(const std::string& text)
{
    std::optional<Catalog> catalog = Catalog::parse(text);
    if (!catalog)
        return false;
    m_catalog = std::make_unique<Catalog>(std::move(*catalog));
    changed.emit();
    return true;
}

bool CatalogSource::loadCached()
{
    const std::optional<std::string> text = base::file::read(cacheDirectory() + "/catalog.json");
    return text && use(*text);
}

void CatalogSource::refresh()
{
    if (m_refresh)
        return;
    std::error_code ec;
    std::filesystem::create_directories(cacheDirectory(), ec);
    const std::string partial = cacheDirectory() + "/catalog.json.part";
    m_refresh = std::make_unique<base::Process>();
    m_refresh->onFinished = [this, partial](int exitCode, bool crashed) {
        const std::unique_ptr<base::Process> finished = std::move(m_refresh);
        bool ok = false;
        if (!crashed && exitCode == 0) {
            const std::optional<std::string> text = base::file::read(partial);
            if (text && use(*text)) {
                ok = base::file::writeAtomically(cacheDirectory() + "/catalog.json", *text);
                m_error = ok ? std::string() : "the catalogue cannot be saved";
            } else {
                m_error = "the catalogue cannot be read";
            }
        } else {
            m_error = "the catalogue cannot be downloaded";
        }
        std::error_code ignored;
        std::filesystem::remove(partial, ignored);
        refreshFinished.emit(ok);
    };
    if (!m_refresh->start("curl", {"-fsSL", "--max-time", "60", "-o", partial, baseUrl() + "/catalog.json"})) {
        m_refresh.reset();
        m_error = "curl cannot be started";
        refreshFinished.emit(false);
    }
}

std::string CatalogSource::iconPath(const App& app) const
{
    if (app.icon.empty())
        return {};
    const std::string path = cacheDirectory() + "/icons/" + app.icon;
    std::error_code ec;
    return std::filesystem::exists(path, ec) ? path : std::string();
}

void CatalogSource::fetchIcon(const App& app)
{
    if (app.icon.empty() || !iconPath(app).empty())
        return;
    fetch(baseUrl() + "/" + app.icon, cacheDirectory() + "/icons/" + app.icon, app.id, iconReady);
}

std::string CatalogSource::screenshotPath(const App& app) const
{
    if (app.screenshots.empty())
        return {};
    const std::string path = cacheDirectory() + "/shots/" + app.id;
    std::error_code ec;
    return std::filesystem::exists(path, ec) ? path : std::string();
}

void CatalogSource::fetchScreenshot(const App& app)
{
    // Only from the web: a catalogue entry cannot point curl at a local file.
    if (app.screenshots.empty() || !screenshotPath(app).empty() || app.screenshots.front().url.rfind("https://", 0) != 0)
        return;
    fetch(app.screenshots.front().url, cacheDirectory() + "/shots/" + app.id, app.id, screenshotReady);
}

void CatalogSource::fetch(const std::string& url, const std::string& target, const std::string& id,
                          base::Signal<std::string>& ready)
{
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(target).parent_path(), ec);
    auto process = std::make_unique<base::Process>();
    base::Process* raw = process.get();
    process->onFinished = [this, raw, id, target, &ready](int exitCode, bool crashed) {
        std::error_code ignored;
        if (!crashed && exitCode == 0)
            std::filesystem::rename(target + ".part", target, ignored);
        else
            std::filesystem::remove(target + ".part", ignored);
        // Not inside the process's own callback: it goes after it.
        auto it = std::find_if(m_downloads.begin(), m_downloads.end(), [raw](const auto& p) { return p.get() == raw; });
        std::unique_ptr<base::Process> finished;
        if (it != m_downloads.end()) {
            finished = std::move(*it);
            m_downloads.erase(it);
        }
        if (!crashed && exitCode == 0)
            ready.emit(id);
    };
    if (process->start("curl", {"-fsSL", "--max-time", "60", "--max-filesize", "20000000", "-o", target + ".part", url}))
        m_downloads.push_back(std::move(process));
}

} // namespace dot::store
