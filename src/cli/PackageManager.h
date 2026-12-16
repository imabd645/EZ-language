#ifndef PACKAGEMANAGER_H
#define PACKAGEMANAGER_H

// ============================================================================
// Package management against an ez-registry instance.
//
// Dependency resolution happens on the SERVER: the client posts the set of
// requirements it wants and receives a flat, ordered install plan with a
// tarball URL and a SHA-256 for each entry. That keeps a single, testable
// implementation of version solving in one place instead of one per client,
// and means an old binary never resolves a graph with stale rules.
//
// This side therefore only has to: ask, download, verify, unpack, record.
// ============================================================================

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <algorithm>
#include <filesystem>
#include <cstdlib>

#include "cli/Registry.h"
#include "utils/MiniJson.h"
#include "utils/EzLibPath.h"

namespace fs = std::filesystem;

struct PlannedPackage {
    std::string name;
    std::string version;
    std::string installDir;
    std::string mainFile;
    std::string tarball;
    std::string shasum;
    long long   size = 0;
    bool        direct = false;
};

class PackageManager {
public:
    explicit PackageManager(const std::string& projectRoot = ".")
        : root(projectRoot), registry(ezreg::registryUrl()) {}

    const std::string& registryUrl() const { return registry; }

    /**
     * Allow installs to replace a directory ez did not install.
     * Off by default: see the guard in installPlanned().
     */
    void setForce(bool value) { force = value; }

    /**
     * Install into the current project's ./lib instead of the global
     * <exe_dir>/lib. Local libraries are searched before the global library
     * by the compiler, so two apps can use different versions of a package.
     */
    void setLocal(bool value) { localInstall = value; }
    bool isLocal() const { return localInstall; }

    // ── install ─────────────────────────────────────────────────────────────

    /**
     * Install everything listed in package.ez.
     */
    bool installAll() {
        std::map<std::string, std::string> deps;
        if (!readManifestDependencies(deps)) return false;
        if (deps.empty()) {
            std::cout << "No dependencies listed in package.ez." << std::endl;
            return true;
        }
        return installResolved(deps, {});
    }

    /**
     * Install one package (optionally `name@range`) and record it in
     * package.ez so the next `ez install` reproduces this state.
     */
    bool installOne(const std::string& spec) {
        std::string name = spec;
        std::string range = "*";
        size_t at = spec.find('@', 1);   // from 1: a leading @ is not a separator
        if (at != std::string::npos) {
            name = spec.substr(0, at);
            range = spec.substr(at + 1);
            if (range.empty()) range = "*";
        }

        std::map<std::string, std::string> deps;
        readManifestDependencies(deps);          // existing ones stay pinned
        deps[name] = range;

        std::set<std::string> added{name};
        if (!installResolved(deps, added)) return false;
        return true;
    }

    bool uninstall(const std::string& name) {
        std::map<std::string, std::string> deps;
        readManifestDependencies(deps);
        bool listed = deps.erase(name) > 0;

        // Use the installDir recorded in ez.lock rather than the bare package
        // name: some registries install scoped packages into a subdirectory
        // that differs from the name (e.g. "myorg-foo" -> "myorg/foo").
        std::string idir = lockInstallDir(name);
        if (idir.empty()) idir = name; // fallback for packages not in lock

        fs::path dir = installBase() / idir;
        std::error_code ec;
        bool removed = fs::exists(dir) && fs::remove_all(dir, ec) > 0;

        bool unlocked = removeFromLock(name);

        if (!listed && !removed && !unlocked) {
            std::cerr << "'" << name << "' is not installed." << std::endl;
            return false;
        }
        if (listed && fs::exists(manifestPath())) writeManifestDependencies(deps);
        std::cout << "Removed " << name << std::endl;
        return true;
    }

    // ── query ───────────────────────────────────────────────────────────────

    bool search(const std::string& query) {
        ezreg::Response r = ezreg::Http::get(registry + "/api/v1/packages?q=" + urlEncode(query));
        if (!r.ok()) {
            std::cerr << "Search failed: " << ezreg::errorMessage(r) << std::endl;
            return false;
        }
        bool ok = false;
        MiniJson::Value body = ezreg::parseJson(r.body, ok);
        if (!ok) { std::cerr << "Registry returned malformed JSON." << std::endl; return false; }

        const auto& list = body["packages"].items;
        if (list.empty()) {
            std::cout << "No packages match '" << query << "'." << std::endl;
            return true;
        }
        for (const auto& p : list) {
            std::cout << "  " << pad(p.get("name", "").asString(), 22)
                      << pad(p.get("latest", "").asString(), 12)
                      << p.get("description", "").asString() << std::endl;
        }
        std::cout << "\n" << list.size() << " of " << body.get("total", "0").asString()
                  << " package(s)." << std::endl;
        return true;
    }

    bool info(const std::string& name) {
        ezreg::Response r = ezreg::Http::get(registry + "/api/v1/packages/" + urlEncode(name));
        if (!r.ok()) {
            std::cerr << "Cannot fetch '" << name << "': " << ezreg::errorMessage(r) << std::endl;
            return false;
        }
        bool ok = false;
        MiniJson::Value p = ezreg::parseJson(r.body, ok);
        if (!ok) { std::cerr << "Registry returned malformed JSON." << std::endl; return false; }

        std::cout << p.get("name", "").asString() << "  " << p.get("latest", "").asString() << "\n"
                  << p.get("description", "").asString() << "\n\n";
        std::string license = p.get("license", "").asString();
        std::string repo = p.get("repository", "").asString();
        if (!license.empty()) std::cout << "  license      " << license << "\n";
        if (!repo.empty())    std::cout << "  repository   " << repo << "\n";
        std::cout << "  downloads    " << p.get("downloads", "0").asString() << "\n";

        std::cout << "  owners       ";
        for (size_t i = 0; i < p["owners"].items.size(); ++i) {
            std::cout << (i ? ", " : "") << p["owners"].items[i].asString();
        }
        std::cout << "\n  versions     ";
        const auto& versions = p["versions"].items;
        for (size_t i = 0; i < versions.size() && i < 10; ++i) {
            std::cout << (i ? ", " : "") << versions[i].get("version", "").asString();
            if (versions[i].get("yanked", "false").asString() == "true") std::cout << " (yanked)";
        }
        if (versions.size() > 10) std::cout << ", ... (" << versions.size() << " total)";
        std::cout << std::endl;

        // Find the entry for the latest version to display its dependencies and
        // permissions.  We match against the "latest" field reported by the
        // registry rather than blindly using versions[0], which could be the
        // oldest entry if the registry returns versions in ascending order.
        if (!versions.empty()) {
            std::string latestVer = p.get("latest", "").asString();
            size_t latestIdx = 0; // fallback: first entry
            for (size_t i = 0; i < versions.size(); ++i) {
                if (versions[i].get("version", "").asString() == latestVer) {
                    latestIdx = i;
                    break;
                }
            }
            const auto& latestEntry = versions[latestIdx];
            const auto& deps = latestEntry["dependencies"];
            if (!deps.getMemberNames().empty()) {
                std::cout << "\n  dependencies of " << latestEntry.get("version", "").asString() << ":\n";
                for (const auto& key : deps.getMemberNames()) {
                    std::cout << "    " << pad(key, 20) << deps[key].asString() << "\n";
                }
            }
            const auto& perms = latestEntry["permissions"];
            if (!perms.items.empty()) {
                std::cout << "\n  declared permissions:\n";
                for (const auto& item : perms.items) {
                    std::cout << "    - " << item.asString() << "\n";
                }
            }
        }
        return true;
    }

    void listInstalled() {
        fs::path libDir = installBase();
        if (!fs::exists(libDir)) {
            std::cout << "No packages installed." << std::endl;
            return;
        }
        std::map<std::string, std::string> locked;
        readLock(locked);

        int count = 0;
        for (const auto& entry : fs::directory_iterator(libDir)) {
            if (!entry.is_directory()) continue;
            std::string name = entry.path().filename().string();
            auto it = locked.find(name);
            std::cout << "  " << pad(name, 24) << (it == locked.end() ? "(unmanaged)" : it->second)
                      << std::endl;
            count++;
        }
        if (count == 0) std::cout << "No packages installed." << std::endl;
    }

    // ── accounts ────────────────────────────────────────────────────────────

    bool login(const std::string& username, const std::string& password) {
        std::string payload = "{\"username\":\"" + ezreg::jsonEscape(username) +
                              "\",\"password\":\"" + ezreg::jsonEscape(password) +
                              "\",\"tokenName\":\"ez-cli\"}";
        ezreg::Response r = ezreg::Http::postJson(registry + "/api/v1/login", payload);
        if (!r.ok()) {
            std::cerr << "Login failed: " << ezreg::errorMessage(r) << std::endl;
            return false;
        }
        bool ok = false;
        MiniJson::Value body = ezreg::parseJson(r.body, ok);
        if (!ok) { std::cerr << "Registry returned malformed JSON." << std::endl; return false; }
        std::string token = body.get("token", "").asString();
        if (token.empty()) { std::cerr << "Registry did not return a token." << std::endl; return false; }

        ezreg::storeToken(registry, token, username);
        std::cout << "Logged in to " << registry << " as " << username << std::endl;
        return true;
    }

    bool registerAccount(const std::string& username, const std::string& email,
                         const std::string& password) {
        std::string payload = "{\"username\":\"" + ezreg::jsonEscape(username) +
                              "\",\"email\":\"" + ezreg::jsonEscape(email) +
                              "\",\"password\":\"" + ezreg::jsonEscape(password) + "\"}";
        ezreg::Response r = ezreg::Http::postJson(registry + "/api/v1/register", payload);
        if (!r.ok()) {
            std::cerr << "Registration failed: " << ezreg::errorMessage(r) << std::endl;
            return false;
        }
        bool ok = false;
        MiniJson::Value body = ezreg::parseJson(r.body, ok);
        std::string token = ok ? body.get("token", "").asString() : "";
        if (!token.empty()) {
            ezreg::storeToken(registry, token, username);
            std::cout << "Account created; logged in as " << username << std::endl;
        } else {
            // Some registries require email verification before issuing a token.
            std::cout << "Account created for " << username
                      << ". Check your email to verify, then run: ez login" << std::endl;
        }
        return true;
    }

    bool logout() {
        ezreg::storeToken(registry, "", "");
        std::cout << "Logged out of " << registry << std::endl;
        return true;
    }

    bool whoami() {
        std::string token = ezreg::storedToken(registry);
        if (token.empty()) {
            std::cout << "Not logged in to " << registry << ". Run: ez login" << std::endl;
            return false;
        }
        ezreg::Response r = ezreg::Http::get(registry + "/api/v1/me", token);
        if (!r.ok()) {
            std::cerr << "Not authenticated: " << ezreg::errorMessage(r) << std::endl;
            return false;
        }
        bool ok = false;
        MiniJson::Value body = ezreg::parseJson(r.body, ok);
        std::cout << body.get("username", "?").asString() << " <" << body.get("email", "").asString()
                  << "> on " << registry << std::endl;
        return true;
    }

    // ── publish ─────────────────────────────────────────────────────────────

    bool publish() {
        std::string manifestPath = (fs::path(root) / "package.ez").string();
        std::string manifest = ezreg::readFileText(manifestPath);
        if (manifest.empty()) {
            std::cerr << "No package.ez found in " << fs::absolute(root).string() << std::endl;
            std::cerr << "Run 'ez init <name>' to create one." << std::endl;
            return false;
        }
        bool ok = false;
        MiniJson::Value m = ezreg::parseJson(manifest, ok);
        if (!ok) { std::cerr << "package.ez is not valid JSON." << std::endl; return false; }

        std::string name = m.get("name", "").asString();
        std::string version = m.get("version", "").asString();
        if (name.empty() || version.empty()) {
            std::cerr << "package.ez must set both \"name\" and \"version\"." << std::endl;
            return false;
        }

        std::string token = ezreg::storedToken(registry);
        if (token.empty()) {
            std::cerr << "Not logged in to " << registry << ". Run: ez login" << std::endl;
            return false;
        }

        std::string tarball = (fs::path(ezreg::cacheDir()) / (name + "-" + version + ".tgz")).string();
        if (!createTarball(tarball)) return false;

        std::string readme = ezreg::readFileText((fs::path(root) / "README.md").string());

        std::cout << "Publishing " << name << "@" << version << " to " << registry << " ..." << std::endl;
        ezreg::Response r = ezreg::Http::publish(registry + "/api/v1/publish", manifest,
                                                 tarball, readme, token);
        std::error_code ec;
        fs::remove(tarball, ec);

        if (!r.ok()) {
            std::cerr << "Publish failed: " << ezreg::errorMessage(r) << std::endl;
            return false;
        }
        MiniJson::Value body = ezreg::parseJson(r.body, ok);
        std::cout << "Published " << name << "@" << version << "\n"
                  << "  sha256 " << body.get("shasum", "").asString() << std::endl;
        return true;
    }

    bool yank(const std::string& spec, bool yanked) {
        size_t at = spec.find('@', 1);
        if (at == std::string::npos) {
            std::cerr << "Usage: ez " << (yanked ? "yank" : "unyank") << " <package>@<version>" << std::endl;
            return false;
        }
        std::string name = spec.substr(0, at);
        std::string version = spec.substr(at + 1);
        std::string token = ezreg::storedToken(registry);
        if (token.empty()) {
            std::cerr << "Not logged in. Run: ez login" << std::endl;
            return false;
        }
        std::string payload = std::string("{\"yanked\":") + (yanked ? "true" : "false") + "}";
        ezreg::Response r = ezreg::Http::postJson(
            registry + "/api/v1/packages/" + urlEncode(name) + "/" + urlEncode(version) + "/yank",
            payload, token);
        if (!r.ok()) {
            std::cerr << "Failed: " << ezreg::errorMessage(r) << std::endl;
            return false;
        }
        std::cout << (yanked ? "Yanked " : "Unyanked ") << name << "@" << version << std::endl;
        return true;
    }

    // ── scaffolding ─────────────────────────────────────────────────────────

    bool initPackage(const std::string& name) {
        fs::path dir = fs::path(root) / name;
        std::error_code ec;
        if (fs::exists(dir)) {
            std::cerr << "'" << name << "' already exists." << std::endl;
            return false;
        }
        fs::create_directories(dir, ec);
        ezreg::writeFileText((dir / "package.ez").string(),
            "{\n"
            "  \"name\": \"" + ezreg::jsonEscape(name) + "\",\n"
            "  \"version\": \"0.1.0\",\n"
            "  \"description\": \"\",\n"
            "  \"main\": \"main.ez\",\n"
            "  \"license\": \"MIT\",\n"
            "  \"keywords\": [],\n"
            "  \"permissions\": [],\n"
            "  \"dependencies\": {}\n"
            "}\n");
        ezreg::writeFileText((dir / "main.ez").string(),
            "# " + name + "\n\nexport task hello() {\n    give \"hello from " + name + "\"\n}\n");
        ezreg::writeFileText((dir / "README.md").string(), "# " + name + "\n");
        std::cout << "Created " << name << "/ (package.ez, main.ez, README.md)" << std::endl;
        return true;
    }

private:
    std::string root;
    std::string registry;
    bool        force = false;
    bool        localInstall = false;

    static std::string pad(const std::string& s, size_t width) {
        std::string out = s;
        while (out.size() < width) out += ' ';
        return out;
    }

    static std::string urlEncode(const std::string& s) {
        static const char* hex = "0123456789ABCDEF";
        std::string out;
        for (unsigned char c : s) {
            if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                out += static_cast<char>(c);
            } else {
                out += '%';
                out += hex[c >> 4];
                out += hex[c & 0xF];
            }
        }
        return out;
    }

    /**
     * Validate that a registry-supplied identifier (package name, version,
     * installDir) contains only safe characters before it is embedded in a
     * shell command.  Allowed: letters, digits, hyphen, dot, underscore, and
     * forward-slash (for scoped installDirs like "scope/pkg").  Everything
     * else – including quotes, semicolons, backticks, dollar signs, etc. –
     * is rejected to prevent shell-injection via tar argument strings.
     */
    static bool isSafeShellToken(const std::string& s) {
        if (s.empty() || s.size() > 256) return false;
        for (unsigned char c : s) {
            if (!isalnum(c) && c != '-' && c != '_' && c != '.' && c != '/') {
                return false;
            }
        }
        // Disallow path-traversal sequences
        if (s.find("..") != std::string::npos) return false;
        // Must not start or end with slash
        if (s.front() == '/' || s.back() == '/') return false;
        return true;
    }

    /**
     * Where installed packages live:
     *   - global (default): <exe_dir>/lib/
     *   - --local:          <current_working_dir>/lib/
     *
     * The compiler searches the project-local lib (cwd, then app dir) before
     * the global interpreter lib, so local installs shadow global packages.
     */
    fs::path installBase() const {
        return localInstall ? fs::path(ezLocalLibBaseNoSlash())
                            : fs::path(ezLibBaseNoSlash());
    }

    std::string manifestPath() const { return (fs::path(root) / "package.ez").string(); }
    /** The lock describes the shared library root, so it lives beside it. */
    std::string lockPath() const { return (installBase() / "ez.lock").string(); }

    bool readManifestDependencies(std::map<std::string, std::string>& out) {
        std::string text = ezreg::readFileText(manifestPath());
        if (text.empty()) {
            // No manifest is fine for `ez install <pkg>`; installAll() reports it.
            return true;
        }
        bool ok = false;
        MiniJson::Value m = ezreg::parseJson(text, ok);
        if (!ok) {
            std::cerr << "package.ez is not valid JSON." << std::endl;
            return false;
        }
        if (m.properties.count("dependencies")) {
            MiniJson::Value deps = m["dependencies"];
            for (const auto& key : deps.getMemberNames()) out[key] = deps[key].asString();
        }
        return true;
    }

    /**
     * Rewrite only the dependencies block, leaving the rest of package.ez as
     * the author wrote it -- comments and key order included. Re-serialising
     * the whole document would quietly reformat a file the user maintains.
     *
     * Finding the "dependencies" key: we scan for the first occurrence that
     * appears at JSON value-key position, i.e. NOT inside a string.  To avoid
     * false matches like `"description": "has a dependencies field"` we track
     * whether we are currently inside a quoted string when searching.
     *
     * Finding the matching closing brace: same guard -- brace characters inside
     * string values must not affect the depth counter.
     */
    bool writeManifestDependencies(const std::map<std::string, std::string>& deps) {
        std::string text = ezreg::readFileText(manifestPath());
        std::string block = "\"dependencies\": {";
        bool first = true;
        for (const auto& [name, range] : deps) {
            block += (first ? "\n" : ",\n");
            block += "    \"" + ezreg::jsonEscape(name) + "\": \"" + ezreg::jsonEscape(range) + "\"";
            first = false;
        }
        block += first ? "}" : "\n  }";

        if (text.empty()) {
            return ezreg::writeFileText(manifestPath(), "{\n  " + block + "\n}\n");
        }

        // Helper: find the byte offset of needle in `text` while skipping
        // characters that are inside JSON strings (handles \" escapes).
        auto findOutsideStrings = [&](const std::string& needle, size_t from) -> size_t {
            bool inStr = false;
            for (size_t i = from; i < text.size(); ++i) {
                if (inStr) {
                    if (text[i] == '\\') { ++i; continue; } // skip escaped char
                    if (text[i] == '"')  inStr = false;
                } else {
                    if (text[i] == '"') { inStr = true; continue; }
                    if (i + needle.size() <= text.size() &&
                        text.compare(i, needle.size(), needle) == 0)
                        return i;
                }
            }
            return std::string::npos;
        };

        // Locate the "dependencies" key outside any string value.
        size_t start = findOutsideStrings("\"dependencies\"", 0);
        if (start == std::string::npos) {
            // No existing block: insert before the final closing brace.
            // Find the last } that is outside strings.
            size_t lastBrace = std::string::npos;
            bool inStr = false;
            for (size_t i = 0; i < text.size(); ++i) {
                if (inStr) {
                    if (text[i] == '\\') { ++i; continue; }
                    if (text[i] == '"')  inStr = false;
                } else {
                    if (text[i] == '"') { inStr = true; continue; }
                    if (text[i] == '}')  lastBrace = i;
                }
            }
            if (lastBrace == std::string::npos) return false;
            size_t before = text.find_last_not_of(" \t\r\n", lastBrace - 1);
            std::string sep = (before != std::string::npos && text[before] == '{') ? "\n  " : ",\n  ";
            text.insert(lastBrace, sep + block + "\n");
            return ezreg::writeFileText(manifestPath(), text);
        }

        // Find the opening brace of the block (outside strings, after the key).
        size_t open = std::string::npos;
        {
            bool inStr = false;
            for (size_t i = start + 14 /*len of "dependencies"*/; i < text.size(); ++i) {
                if (inStr) {
                    if (text[i] == '\\') { ++i; continue; }
                    if (text[i] == '"')  inStr = false;
                } else {
                    if (text[i] == '"') { inStr = true; continue; }
                    if (text[i] == '{') { open = i; break; }
                }
            }
        }
        if (open == std::string::npos) return false;

        // Walk forward tracking depth, skipping string contents.
        int depth = 0;
        size_t close = open;
        bool inStr = false;
        for (size_t i = open; i < text.size(); ++i) {
            if (inStr) {
                if (text[i] == '\\') { ++i; continue; }
                if (text[i] == '"')  inStr = false;
            } else {
                if (text[i] == '"') { inStr = true; continue; }
                if (text[i] == '{') { depth++; }
                else if (text[i] == '}') { depth--; if (depth == 0) { close = i; break; } }
            }
        }
        text.replace(start, close - start + 1, block);
        return ezreg::writeFileText(manifestPath(), text);
    }

    /**
     * Drop one package from the lock. Returns whether it was there.
     * The lock spans the whole library root, so uninstalling must edit it
     * rather than leave a record of something no longer on disk.
     */
    bool removeFromLock(const std::string& name) {
        bool ok = false;
        MiniJson::Value lock = ezreg::parseJson(ezreg::readFileText(lockPath()), ok);
        if (!ok || !lock.properties.count("packages")) return false;

        MiniJson::Value pkgs = lock["packages"];
        if (!pkgs.properties.count(name)) return false;

        std::string out = "{\n  \"registry\": \"" + ezreg::jsonEscape(registry) + "\",\n  \"packages\": {";
        bool first = true;
        for (const auto& key : pkgs.getMemberNames()) {
            if (key == name) continue;
            out += (first ? "\n" : ",\n");
            std::string idir = pkgs[key].get("installDir", "").asString();
            if (idir.empty()) idir = key;
            out += "    \"" + ezreg::jsonEscape(key) + "\": {\n"
                   "      \"version\": \""    + ezreg::jsonEscape(pkgs[key].get("version", "").asString())  + "\",\n"
                   "      \"sha256\": \""     + ezreg::jsonEscape(pkgs[key].get("sha256",  "").asString())  + "\",\n"
                   "      \"installDir\": \"" + ezreg::jsonEscape(idir)                                     + "\",\n"
                   "      \"direct\": " +
                   (pkgs[key].get("direct", "false").asString() == "true" ? "true" : "false") + "\n    }";
            first = false;
        }
        out += first ? "}\n}\n" : "\n  }\n}\n";
        ezreg::writeFileText(lockPath(), out);
        return true;
    }

    /** Whether ez.lock claims this package, i.e. ez installed it. */
    bool lockHasPackage(const std::string& name) {
        std::map<std::string, std::string> locked;
        readLock(locked);
        return locked.count(name) > 0;
    }

    /** Return the installDir recorded for a package in ez.lock, or "" if not found. */
    std::string lockInstallDir(const std::string& name) {
        bool ok = false;
        MiniJson::Value lock = ezreg::parseJson(ezreg::readFileText(lockPath()), ok);
        if (!ok || !lock.properties.count("packages")) return "";
        MiniJson::Value pkgs = lock["packages"];
        if (!pkgs.properties.count(name)) return "";
        std::string idir = pkgs[name].get("installDir", "").asString();
        return idir.empty() ? name : idir; // back-compat with old locks
    }

    void readLock(std::map<std::string, std::string>& out) {
        bool ok = false;
        MiniJson::Value lock = ezreg::parseJson(ezreg::readFileText(lockPath()), ok);
        if (!ok || !lock.properties.count("packages")) return;
        MiniJson::Value pkgs = lock["packages"];
        for (const auto& key : pkgs.getMemberNames()) {
            out[key] = pkgs[key].get("version", "").asString();
        }
    }

    /** One entry of ez.lock. */
    struct LockEntry {
        std::string version;
        std::string sha256;
        std::string installDir; // may differ from package name (scoped installs)
        bool        direct = false;
    };

    /**
     * ez.lock records exactly what was installed, with checksums, so a later
     * install can be reproduced and verified rather than re-resolved to
     * whatever is newest today.
     *
     * The lock covers the whole shared library root, so this MERGES: the plan
     * only describes the packages touched by this command, and rewriting the
     * file from it alone would drop every previously installed package.
     */
    void writeLock(const std::vector<PlannedPackage>& plan) {
        std::map<std::string, LockEntry> entries;

        bool ok = false;
        MiniJson::Value lock = ezreg::parseJson(ezreg::readFileText(lockPath()), ok);
        if (ok && lock.properties.count("packages")) {
            MiniJson::Value pkgs = lock["packages"];
            for (const auto& key : pkgs.getMemberNames()) {
                LockEntry e;
                e.version    = pkgs[key].get("version", "").asString();
                e.sha256     = pkgs[key].get("sha256", "").asString();
                e.installDir = pkgs[key].get("installDir", "").asString();
                if (e.installDir.empty()) e.installDir = key; // back-compat with old locks
                e.direct     = pkgs[key].get("direct", "false").asString() == "true";
                entries[key] = e;
            }
        }

        for (const auto& p : plan) {
            LockEntry e;
            e.version    = p.version;
            e.sha256     = p.shasum;
            e.installDir = p.installDir;
            // A package already recorded as directly wanted stays direct even
            // if it turns up again only as someone else's dependency.
            auto prev = entries.find(p.name);
            e.direct = p.direct || (prev != entries.end() && prev->second.direct);
            entries[p.name] = e;
        }

        std::string out = "{\n  \"registry\": \"" + ezreg::jsonEscape(registry) + "\",\n  \"packages\": {";
        bool first = true;
        for (const auto& [name, e] : entries) {
            out += (first ? "\n" : ",\n");
            out += "    \"" + ezreg::jsonEscape(name) + "\": {\n"
                   "      \"version\": \""    + ezreg::jsonEscape(e.version)    + "\",\n"
                   "      \"sha256\": \""     + ezreg::jsonEscape(e.sha256)     + "\",\n"
                   "      \"installDir\": \"" + ezreg::jsonEscape(e.installDir) + "\",\n"
                   "      \"direct\": "       + (e.direct ? "true" : "false")   + "\n    }";
            first = false;
        }
        out += first ? "}\n}\n" : "\n  }\n}\n";
        std::error_code lec;
        fs::create_directories(installBase(), lec);
        ezreg::writeFileText(lockPath(), out);
    }

    /** Ask the registry for a full install plan. */
    bool resolvePlan(const std::map<std::string, std::string>& deps,
                     std::vector<PlannedPackage>& plan) {
        std::string payload = "{\"dependencies\":{";
        bool first = true;
        for (const auto& [name, range] : deps) {
            if (!first) payload += ",";
            payload += "\"" + ezreg::jsonEscape(name) + "\":\"" + ezreg::jsonEscape(range) + "\"";
            first = false;
        }
        payload += "}}";

        ezreg::Response r = ezreg::Http::postJson(registry + "/api/v1/resolve", payload);
        if (!r.ok()) {
            std::cerr << "Could not resolve dependencies:\n  " << ezreg::errorMessage(r) << std::endl;
            return false;
        }
        bool ok = false;
        MiniJson::Value body = ezreg::parseJson(r.body, ok);
        if (!ok || !body.properties.count("install")) {
            std::cerr << "Registry returned an unexpected response." << std::endl;
            return false;
        }
        for (const auto& item : body["install"].items) {
            PlannedPackage p;
            p.name       = item.get("name", "").asString();
            p.version    = item.get("version", "").asString();
            p.installDir = item.get("installDir", "").asString();
            if (p.installDir.empty()) p.installDir = p.name;
            p.mainFile   = item.get("main", "main.ez").asString();
            p.tarball    = item.get("tarball", "").asString();
            p.shasum     = item.get("shasum", "").asString();
            p.direct     = item.get("direct", "false").asString() == "true";

            // Reject any registry-supplied identifier that contains characters
            // unsafe for shell use; prevents injection via tar argument strings.
            if (!isSafeShellToken(p.name)) {
                std::cerr << "Registry returned an unsafe package name: '" << p.name << "'" << std::endl;
                return false;
            }
            if (!isSafeShellToken(p.version)) {
                std::cerr << "Registry returned an unsafe version for '" << p.name << "': '" << p.version << "'" << std::endl;
                return false;
            }
            if (!isSafeShellToken(p.installDir)) {
                std::cerr << "Registry returned an unsafe installDir for '" << p.name << "': '" << p.installDir << "'" << std::endl;
                return false;
            }

            plan.push_back(p);
        }
        return true;
    }

    bool installResolved(const std::map<std::string, std::string>& deps,
                         const std::set<std::string>& newlyAdded) {
        std::cout << "Resolving from " << registry << " ..." << std::endl
                  << "Install location: " << installBase().string()
                  << (localInstall ? " (local)" : " (global)") << std::endl;
        std::vector<PlannedPackage> plan;
        if (!resolvePlan(deps, plan)) return false;
        if (plan.empty()) {
            std::cout << "Nothing to install." << std::endl;
            return true;
        }

        std::cout << "Installing " << plan.size() << " package"
                  << (plan.size() == 1 ? "" : "s") << ":" << std::endl;
        for (const auto& p : plan) {
            std::cout << "  " << pad(p.name, 22) << p.version
                      << (p.direct ? "" : "  (dependency)") << std::endl;
        }

        // The plan arrives dependency-first, so installing straight down the
        // list never leaves a package without something it needs.
        for (const auto& p : plan) {
            if (!installPlanned(p)) return false;
        }

        std::map<std::string, std::string> updated = deps;
        for (const auto& name : newlyAdded) {
            // Record what was actually chosen, as a caret range: reproducible
            // without pinning the user out of compatible updates.
            for (const auto& p : plan) {
                if (p.name == name) updated[name] = "^" + p.version;
            }
        }
        // Record the dependency only when the current directory really is a
        // package. Installing is global, so `ez install x` run from an
        // arbitrary directory must not drop a package.ez into it -- that
        // used to leave stray manifests in unrelated projects.
        if (!newlyAdded.empty() && fs::exists(manifestPath())) {
            writeManifestDependencies(updated);
        }
        writeLock(plan);

        std::cout << "Done." << std::endl;
        return true;
    }

    bool installPlanned(const PlannedPackage& p) {
        std::string cached = (fs::path(ezreg::cacheDir()) /
                              (p.name + "-" + p.version + ".tgz")).string();

        // A cached tarball is only reused if its checksum still matches; a
        // truncated or tampered cache entry must not be trusted.
        bool haveValid = fs::exists(cached) && !p.shasum.empty() &&
                         ezreg::sha256File(cached) == p.shasum;

        if (!haveValid) {
            std::string err;
            if (!ezreg::Http::download(p.tarball, cached, err)) {
                std::cerr << "  Download of " << p.name << "@" << p.version << " failed: "
                          << err << std::endl;
                return false;
            }
            std::string actual = ezreg::sha256File(cached);
            if (!p.shasum.empty() && actual != p.shasum) {
                std::error_code ec;
                fs::remove(cached, ec);
                std::cerr << "  Checksum mismatch for " << p.name << "@" << p.version << "\n"
                          << "    expected " << p.shasum << "\n"
                          << "    got      " << actual << "\n"
                          << "  Refusing to install." << std::endl;
                return false;
            }
        }

        fs::path target = installBase() / p.installDir;

        // Installing replaces the target directory outright. Because that
        // directory now lives in the shared library root, it may hold a
        // hand-written package that this tool never installed -- overwriting
        // it would silently destroy source that exists nowhere else.
        //
        // ez.lock records everything installed from a registry, so anything
        // present but absent from the lock is treated as locally owned and
        // left alone until the user says otherwise.
        if (fs::exists(target) && !lockHasPackage(p.name) && !force) {
            std::cerr << "  " << target.string() << " already exists and was not installed by ez.\n"
                      << "  Refusing to overwrite it: it may be a local package.\n"
                      << "  Move it aside, or re-run with --force to replace it." << std::endl;
            return false;
        }

        std::error_code ec;
        fs::remove_all(target, ec);
        fs::create_directories(target, ec);
        if (ec) {
            std::cerr << "  Cannot create " << target.string() << std::endl;
            return false;
        }

        if (!extractTarball(cached, target.string())) {
            std::cerr << "  Could not unpack " << p.name << "@" << p.version << std::endl;
            return false;
        }
        return true;
    }

    /**
     * Unpack with the system tar. Windows 10+ ships bsdtar as tar.exe, so this
     * needs nothing installed on any supported platform.
     *
     * --strip-components=1 is deliberately NOT used: the archive is created by
     * `ez publish` with its files at the root, so stripping would discard them.
     *
     * stderr is intentionally NOT suppressed: if tar fails (corrupt archive,
     * disk full, permissions) the user needs to see the actual error message.
     */
    bool extractTarball(const std::string& archive, const std::string& outDir) {
        std::string cmd = "tar -xzf \"" + archive + "\" -C \"" + outDir + "\"";
        return std::system(cmd.c_str()) == 0;
    }

    /** Build the publishable archive from the project directory. */
    bool createTarball(const std::string& outPath) {
        std::error_code ec;
        fs::remove(outPath, ec);

        // Excludes keep the archive to source: no VCS metadata, no installed
        // dependencies (they are resolved fresh), no local caches.
        // We do NOT exclude a bare "lib" directory here because a package
        // author may legitimately have a "lib/" subdirectory as part of their
        // source tree. Instead we only exclude the global ezlib install path
        // by computing its name relative to the project root (if it falls
        // inside it at all).
        // stderr is not suppressed so pack errors are visible to the publisher.
        std::string excludes = " --exclude=.git --exclude=node_modules"
                               " --exclude=ez.lock --exclude=data --exclude=\"*.tgz\"";

        // A project-local lib created by `ez install --local` should not be
        // bundled into a published package. Only exclude it when ez owns it
        // (ez.lock is present), so a hand-authored source `lib/` is left alone.
        {
            fs::path absRootCheck = fs::absolute(root, ec);
            if (fs::exists(absRootCheck / "lib" / "ez.lock"))
                excludes += " --exclude=\"./lib\"";
        }

        // If the global ezlib directory lives inside the project root, exclude it
        // by its basename to avoid bundling installed dependencies.
        fs::path absRoot = fs::absolute(root, ec);
        fs::path absLib  = fs::path(ezLibBaseNoSlash());
        std::error_code relEc;
        // Check whether absLib is a subdirectory of absRoot
        auto rootStr = absRoot.string();
        auto libStr  = absLib.string();
        if (libStr.size() > rootStr.size() &&
            libStr.substr(0, rootStr.size()) == rootStr) {
            // e.g. absLib = /project/lib  -> exclude "./lib"
            std::string relLib = libStr.substr(rootStr.size());
            // Strip leading separator
            if (!relLib.empty() && (relLib[0] == '/' || relLib[0] == '\\'))
                relLib = relLib.substr(1);
            if (!relLib.empty())
                excludes += " --exclude=\"" + relLib + "\"";
        }

        std::string cmd = "tar -czf \"" + outPath + "\"" + excludes +
                          " -C \"" + absRoot.string() + "\" .";
        if (std::system(cmd.c_str()) != 0 || !fs::exists(outPath)) {
            std::cerr << "Could not create the package archive (is `tar` available?)." << std::endl;
            return false;
        }
        return true;
    }
};

#endif
