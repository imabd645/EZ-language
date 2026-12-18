#ifndef EZ_VERSION_PRAGMA_H
#define EZ_VERSION_PRAGMA_H

// Version pragma: `#ez-version <constraint>`
//
// A script (or module) can declare which EZ releases it is written for:
//
//     #ez-version ^5.6
//
// The line is a normal `#` comment as far as the lexer is concerned, so an
// interpreter that predates this feature simply ignores it. A newer
// interpreter reads it BEFORE lexing or parsing, so a file that uses syntax
// this interpreter cannot parse is rejected with "requires EZ ^6.0" instead
// of a confusing syntax error.
//
// Because it runs before the parser, the grammar below must never change.
//
// Constraint grammar (clauses are separated by whitespace; all must hold):
//
//     5.6        minimum version: >= 5.6.0
//     >=5.6      same as above
//     >5.6 <=5.8 comparison operators: >  >=  <  <=  =
//     ^5.6       compatible: >=5.6.0 and <6.0.0 (for 0.y.z: <0.(y+1).0)
//     ~5.6       patch-level: >=5.6.0 and <5.7.0 (~5 means >=5.0.0 <6.0.0)
//     >=5.6 <6   explicit range
//
// A version is MAJOR[.MINOR[.PATCH]]; missing parts are 0.

#include "cli/Version.h"

#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace ezver {

struct Version {
    int major = 0, minor = 0, patch = 0;

    int compare(const Version& o) const {
        if (major != o.major) return major < o.major ? -1 : 1;
        if (minor != o.minor) return minor < o.minor ? -1 : 1;
        if (patch != o.patch) return patch < o.patch ? -1 : 1;
        return 0;
    }
    std::string str() const {
        return std::to_string(major) + "." + std::to_string(minor) + "." +
               std::to_string(patch);
    }
};

inline Version current() {
    return Version{EZ_VERSION_MAJOR, EZ_VERSION_MINOR, EZ_VERSION_PATCH};
}

// Thrown by the .ezc reader when a version requirement is not met, so the CLI
// can report it as such rather than as a corrupt file.
struct VersionError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// `--ignore-version` turns enforcement off (debugging / CI experiments).
inline bool& ignoreRequirement() {
    static bool flag = false;
    return flag;
}

// Limits keep the parser trivially safe on untrusted input (.ezc headers).
constexpr size_t MAX_PRAGMA_LINE = 256;       // one `#ez-version ...` line
constexpr size_t MAX_CONSTRAINT_LEN = 1024;   // merged constraint text
constexpr size_t MAX_CLAUSES = 64;
constexpr int MAX_COMPONENT = 1000000;
constexpr size_t MAX_SCAN_BYTES = 64 * 1024;  // how far down we look for it

enum class Op { GE, GT, LE, LT, EQ };

struct Clause {
    Op op;
    Version v;
};

struct Constraint {
    std::string text;            // normalized source text, e.g. "^5.6"
    std::vector<Clause> clauses;

    static const char* opText(Op op) {
        switch (op) {
            case Op::GE: return ">=";
            case Op::GT: return ">";
            case Op::LE: return "<=";
            case Op::LT: return "<";
            case Op::EQ: return "=";
        }
        return "?";
    }

    static bool holds(const Clause& c, const Version& cur) {
        int r = cur.compare(c.v);
        switch (c.op) {
            case Op::GE: return r >= 0;
            case Op::GT: return r > 0;
            case Op::LE: return r <= 0;
            case Op::LT: return r < 0;
            case Op::EQ: return r == 0;
        }
        return false;
    }

    bool satisfiedBy(const Version& cur) const {
        for (const auto& c : clauses)
            if (!holds(c, cur)) return false;
        return true;
    }

    // True when the failing clause is a lower bound (interpreter too old),
    // false when it is an upper bound (interpreter too new).
    bool tooOld(const Version& cur) const {
        for (const auto& c : clauses) {
            if (holds(c, cur)) continue;
            return cur.compare(c.v) < 0;
        }
        return false;
    }

    // Parse `text`. On failure returns false and fills `err`.
    static bool parse(const std::string& text, Constraint& out, std::string& err) {
        out = Constraint{};
        if (text.size() > MAX_CONSTRAINT_LEN) {
            err = "version requirement is too long";
            return false;
        }
        std::vector<std::string> words;
        {
            std::string w;
            for (char ch : text) {
                if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                    if (!w.empty()) { words.push_back(w); w.clear(); }
                } else {
                    w.push_back(ch);
                }
            }
            if (!w.empty()) words.push_back(w);
        }
        if (words.empty()) {
            err = "missing version after `#ez-version`";
            return false;
        }
        for (const auto& w : words) {
            if (!parseClause(w, out.clauses, err)) return false;
            if (out.clauses.size() > MAX_CLAUSES) {
                err = "too many version clauses";
                return false;
            }
        }
        for (size_t i = 0; i < words.size(); ++i) {
            if (i) out.text += ' ';
            out.text += words[i];
        }
        return true;
    }

private:
    static bool parseNumber(const std::string& s, int& out) {
        if (s.empty() || s.size() > 7) return false;
        long v = 0;
        for (char ch : s) {
            if (ch < '0' || ch > '9') return false;
            v = v * 10 + (ch - '0');
        }
        if (v > MAX_COMPONENT) return false;
        out = static_cast<int>(v);
        return true;
    }

    // "5", "5.6", "5.6.1" -> Version; `parts` reports how many were given.
    static bool parseVersion(const std::string& s, Version& v, int& parts) {
        int nums[3] = {0, 0, 0};
        parts = 0;
        size_t start = 0;
        while (true) {
            size_t dot = s.find('.', start);
            std::string piece = s.substr(start, dot == std::string::npos
                                                     ? std::string::npos
                                                     : dot - start);
            if (parts >= 3 || !parseNumber(piece, nums[parts])) return false;
            ++parts;
            if (dot == std::string::npos) break;
            start = dot + 1;
        }
        v = Version{nums[0], nums[1], nums[2]};
        return true;
    }

    static bool parseClause(const std::string& word, std::vector<Clause>& out,
                            std::string& err) {
        size_t i = 0;
        enum { BARE, CARET, TILDE, CMP } kind = BARE;
        Op op = Op::GE;
        if (word.compare(0, 2, ">=") == 0) { kind = CMP; op = Op::GE; i = 2; }
        else if (word.compare(0, 2, "<=") == 0) { kind = CMP; op = Op::LE; i = 2; }
        else if (word[0] == '>') { kind = CMP; op = Op::GT; i = 1; }
        else if (word[0] == '<') { kind = CMP; op = Op::LT; i = 1; }
        else if (word[0] == '=') { kind = CMP; op = Op::EQ; i = 1; }
        else if (word[0] == '^') { kind = CARET; i = 1; }
        else if (word[0] == '~') { kind = TILDE; i = 1; }

        Version v;
        int parts = 0;
        if (!parseVersion(word.substr(i), v, parts)) {
            err = "invalid version requirement '" + word +
                  "' (expected something like ^5.6, ~5.6.1, >=5.6 or 5.6)";
            return false;
        }
        switch (kind) {
            case BARE:
                out.push_back({Op::GE, v});
                break;
            case CMP:
                out.push_back({op, v});
                break;
            case CARET: {
                out.push_back({Op::GE, v});
                Version hi;
                if (v.major > 0 || parts == 1) hi = Version{v.major + 1, 0, 0};
                else hi = Version{0, v.minor + 1, 0};
                out.push_back({Op::LT, hi});
                break;
            }
            case TILDE: {
                out.push_back({Op::GE, v});
                Version hi = parts == 1 ? Version{v.major + 1, 0, 0}
                                        : Version{v.major, v.minor + 1, 0};
                out.push_back({Op::LT, hi});
                break;
            }
        }
        return true;
    }
};

// ── Pragma discovery ────────────────────────────────────────────────────────

struct PragmaScan {
    bool found = false;
    int line = 0;             // 1-based line of the pragma
    std::string text;         // the constraint text after `#ez-version`
    std::string error;        // non-empty => malformed or duplicate pragma
};

// Look for `#ez-version <constraint>` in the header of `source`: before the first
// line of real code. Blank lines, `#` and `//` comments, `/* */` comments, a
// UTF-8 BOM and a `#!/usr/bin/env ez` shebang may precede it. This is a raw
// text scan; it never touches the lexer, so it works on files whose syntax
// this interpreter cannot parse.
inline PragmaScan scanPragma(const std::string& source) {
    PragmaScan r;
    size_t i = 0, n = source.size();
    if (n >= 3 && (unsigned char)source[0] == 0xEF &&
        (unsigned char)source[1] == 0xBB && (unsigned char)source[2] == 0xBF)
        i = 3;
    if (n > MAX_SCAN_BYTES) n = MAX_SCAN_BYTES;
    int line = 1;

    auto isWs = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };

    while (i < n) {
        while (i < n && isWs(source[i])) ++i;
        if (i >= n) break;
        if (source[i] == '\n') { ++i; ++line; continue; }

        if (source[i] == '/' && i + 1 < n && source[i + 1] == '*') {
            // EZ block comments nest, so track the depth.
            int depth = 1;
            i += 2;
            while (i < n && depth > 0) {
                if (source[i] == '/' && i + 1 < n && source[i + 1] == '*') {
                    ++depth; i += 2;
                } else if (source[i] == '*' && i + 1 < n && source[i + 1] == '/') {
                    --depth; i += 2;
                } else {
                    if (source[i] == '\n') ++line;
                    ++i;
                }
            }
            continue;
        }

        bool hash = source[i] == '#';
        bool slashes = source[i] == '/' && i + 1 < n && source[i + 1] == '/';
        if (!hash && !slashes) break;  // real code: the header is over

        size_t eol = source.find('\n', i);
        if (eol == std::string::npos || eol > n) eol = n;
        std::string text = source.substr(i, eol - i);

        static const std::string TAG = "#ez-version";
        if (hash && text.compare(0, TAG.size(), TAG) == 0 &&
            (text.size() == TAG.size() || isWs(text[TAG.size()]))) {
            if (r.found) {
                r.error = "duplicate `#ez-version` line (first on line " +
                          std::to_string(r.line) + ", again on line " +
                          std::to_string(line) + ")";
                return r;
            }
            if (text.size() > MAX_PRAGMA_LINE) {
                r.error = "`#ez-version` line is too long";
                r.line = line;
                return r;
            }
            r.found = true;
            r.line = line;
            r.text = text.substr(TAG.size());
            // Allow a trailing `// comment` or `# comment`.
            size_t cut = r.text.find("//");
            if (cut != std::string::npos) r.text.erase(cut);
            cut = r.text.find('#');
            if (cut != std::string::npos) r.text.erase(cut);
        }
        i = eol;
    }
    return r;
}

// ── Enforcement ─────────────────────────────────────────────────────────────

inline std::string upgradeHint(const Constraint& c, const Version& cur) {
    if (c.tooOld(cur))
        return "  Upgrade EZ (e.g. `winget install imabd645.EZ`), or lower the\n"
               "  `#ez-version` requirement if the script does not need newer features.\n";
    return "  This script targets an older EZ release line. Run it with a matching\n"
           "  interpreter, or re-check it against this version and update the\n"
           "  `#ez-version` line.\n";
}

// Check a constraint (already extracted as text) against `cur`.
// `what` names the file for the message, e.g. "main.ez" or "app.ezc".
inline bool checkConstraintText(const std::string& text, const std::string& what,
                                std::string& err, const Version& cur = current()) {
    if (text.empty()) return true;
    Constraint c;
    std::string perr;
    if (!Constraint::parse(text, c, perr)) {
        err = what + ": " + perr;
        return false;
    }
    if (c.satisfiedBy(cur)) return true;
    err = what + " requires EZ " + c.text + ", but this is EZ " + cur.str() + ".\n" +
          upgradeHint(c, cur) + "  (Use --ignore-version to run it anyway.)";
    return false;
}

// Check the pragma in `source`. On success `outRequirement` is the constraint
// text ("" when the file has no pragma). Always true under --ignore-version
// unless the pragma itself is malformed.
inline bool checkSource(const std::string& source, const std::string& what,
                        std::string& outRequirement, std::string& err,
                        const Version& cur = current()) {
    outRequirement.clear();
    PragmaScan s = scanPragma(source);
    if (!s.error.empty()) {
        err = what + ": " + s.error;
        return false;
    }
    if (!s.found) return true;

    Constraint c;
    std::string perr;
    if (!Constraint::parse(s.text, c, perr)) {
        err = what + ":" + std::to_string(s.line) + ": " + perr;
        return false;
    }
    outRequirement = c.text;
    if (ignoreRequirement() || c.satisfiedBy(cur)) return true;
    err = what + " requires EZ " + c.text + ", but this is EZ " + cur.str() + ".\n" +
          upgradeHint(c, cur) + "  (Use --ignore-version to run it anyway.)";
    return false;
}

// Merge constraint texts into one (a conjunction: all clauses must hold).
// Duplicates are dropped. Returns "" if nothing to merge or if the result
// would exceed the length limit (callers then keep the first constraint).
inline std::string mergeRequirements(const std::vector<std::string>& texts) {
    std::vector<std::string> words;
    for (const auto& t : texts) {
        std::istringstream in(t);
        std::string w;
        while (in >> w) {
            bool dup = false;
            for (const auto& e : words) if (e == w) { dup = true; break; }
            if (!dup) words.push_back(w);
        }
    }
    std::string out;
    for (size_t i = 0; i < words.size(); ++i) {
        if (i) out += ' ';
        out += words[i];
    }
    return out.size() <= MAX_CONSTRAINT_LEN ? out : std::string();
}

} // namespace ezver

#endif // EZ_VERSION_PRAGMA_H
