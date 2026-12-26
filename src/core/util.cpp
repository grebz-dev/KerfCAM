#include "util.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <locale>
#include <sstream>

namespace kc {

bool NoCaseLess::operator()(const std::string& a, const std::string& b) const {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::tolower(x) < std::tolower(y); });
}

bool parseDouble(const std::string& in, double& v) {
    std::string s = trim(in);
    if (s.empty()) return false;
    if (s[0] == '+') s.erase(0, 1);
    std::istringstream is(s); is.imbue(std::locale::classic());
    is >> v;
    return !is.fail() && (is.eof() || is.peek() == EOF);
}
std::string fmtNum(double v) {
    if (v == 0) return "0";
    char b[64];
    for (int p = 15; p <= 17; p++) {
        std::ostringstream os; os.imbue(std::locale::classic()); os.precision(p); os << v;
        double r = 0; parseDouble(os.str(), r);
        if (r == v || p == 17) return os.str();
    }
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }
std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> r; std::string t; std::istringstream is(s);
    while (std::getline(is, t, sep)) r.push_back(t);
    return r;
}
std::string baseName(const std::string& p) { size_t i = p.find_last_of("/\\"); return i == std::string::npos ? p : p.substr(i + 1); }
std::string stem(const std::string& p) { std::string b = baseName(p); size_t i = b.rfind('.'); return i == std::string::npos || i == 0 ? b : b.substr(0, i); }
std::string extension(const std::string& p) { std::string b = baseName(p); size_t i = b.rfind('.'); return i == std::string::npos ? "" : lower(b.substr(i + 1)); }

bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}
bool writeFile(const std::string& path, const std::string& data) {
    // Write next to the target first so that a full disk cannot destroy an existing file.
    auto p = std::filesystem::u8path(path), t = p; t += ".tmp~";
    std::error_code ec;
    { std::ofstream f(t, std::ios::binary); if (!f) return false; f.write(data.data(), (std::streamsize)data.size()); f.flush();
      if (!f) { f.close(); std::filesystem::remove(t, ec); return false; } }
    std::filesystem::rename(t, p, ec);
    if (ec) { std::filesystem::remove(t, ec); return false; }
    return true;
}

std::string Props::str(const std::string& k, const std::string& d) const { auto i = find(k); return i == end() ? d : i->second; }
double Props::num(const std::string& k, double d) const {
    auto i = find(k); if (i == end()) return d;
    double v; return parseDouble(i->second, v) ? v : d;
}
void Props::set(const std::string& k, double v) { (*this)[k] = fmtNum(v); }

static std::string unesc(const std::string& s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\\' || i + 1 == s.size()) { r += s[i]; continue; }
        char c = s[++i];
        r += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
    }
    return r;
}
static bool isText(const std::string& k) { std::string l = lower(k); return l == "code" || l == "beforecode" || l == "notes" || l == "comment"; }
Ini parseIni(const std::string& text, bool escaped) {
    Ini ini; std::string sec; std::istringstream is(text); std::string l;
    while (std::getline(is, l)) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.empty() || l[0] == ';' || l[0] == '#') continue;
        if (l[0] == '[') { size_t e = l.rfind(']'); sec = l.substr(1, e == std::string::npos ? std::string::npos : e - 1); if (escaped) sec = unesc(sec); ini[sec]; continue; }
        size_t eq = std::string::npos;
        for (size_t i = 0; i < l.size(); i++) { if (escaped && l[i] == '\\') { i++; continue; } if (l[i] == '=') { eq = i; break; } }
        if (eq == std::string::npos) continue;
        std::string k = l.substr(0, eq), v = l.substr(eq + 1);
        if (escaped) { k = unesc(k); if (v.size() > 1 && v[0] == '"' && v.back() == '"') v = v.substr(1, v.size() - 2); }
        // Plain job files hold Windows paths with bare backslashes, so only text fields are unescaped.
        ini[sec][k] = escaped || isText(k) ? unesc(v) : v;
    }
    return ini;
}
std::string writeIni(const Ini& ini, bool escaped) {
    std::string o; const char* nl = escaped ? "\n" : "\r\n";
    auto val = [&](const std::string& key, const std::string& v) {
        if (!escaped && !isText(key)) return v;
        std::string r;
        for (char c : v) { if (c == '\n') r += "\\n"; else if (c == '\r') r += "\\r"; else if (c == '\t') r += "\\t"; else if (c == '\\') r += "\\\\"; else if (escaped && c == '"') r += "\\\""; else r += c; }
        if (escaped && !v.empty() && (v[0] == ' ' || v[0] == '\t')) r = '"' + r + '"';
        return r;
    };
    for (auto& s : ini) {
        if (!s.first.empty()) o += "[" + s.first + "]" + nl;
        for (auto& k : s.second) {
            std::string key;
            for (char c : k.first) { if (escaped && !std::isalnum((unsigned char)c) && !std::strchr("@_/-!.*%()", c) && (unsigned char)c < 128) key += '\\'; key += c; }
            o += key + "=" + val(k.first, k.second) + nl;
        }
    }
    return o;
}

static const unsigned short cp80[32] = {0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};
static size_t u8len(unsigned char c) { return c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0; }
bool validUtf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) { size_t n = u8len((unsigned char)s[i]); if (!n || i + n > s.size()) return false; for (size_t k = 1; k < n; k++) if ((s[i + k] & 0xC0) != 0x80) return false; i += n; }
    return true;
}
std::string utf8ToCp1252(const std::string& s) {
    if (!validUtf8(s)) return s;   // already in a byte encoding
    std::string r;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i]; size_t n = u8len(c);
        unsigned u = n == 1 ? c : c & (0xFF >> (n + 1));
        for (size_t k = 1; k < n; k++) u = (u << 6) | (s[i + k] & 0x3F);
        i += n;
        if (u < 0x80 || (u >= 0xA0 && u < 0x100)) { r += (char)u; continue; }
        char m = '?'; for (int k = 0; k < 32; k++) if (cp80[k] == u && u) m = (char)(0x80 + k);
        r += m;
    }
    return r;
}
std::string cp1252ToUtf8(const std::string& s) {
    std::string r;
    for (unsigned char c : s) {
        unsigned u = c >= 0x80 && c < 0xA0 && cp80[c - 0x80] ? cp80[c - 0x80] : c;
        if (u < 0x80) r += (char)u;
        else if (u < 0x800) { r += (char)(0xC0 | u >> 6); r += (char)(0x80 | (u & 63)); }
        else { r += (char)(0xE0 | u >> 12); r += (char)(0x80 | ((u >> 6) & 63)); r += (char)(0x80 | (u & 63)); }
    }
    return r;
}

namespace {
struct Expr {
    const std::string& s; const std::map<std::string, double, NoCaseLess>& vars; double us; size_t i = 0; std::string err; int depth = 0;
    void ws() { while (i < s.size() && std::isspace((unsigned char)s[i])) i++; }
    std::string word() {
        ws(); size_t b = i;
        if (i < s.size() && (s[i] == '"' || s[i] == '\'')) return std::string(1, s[i++]);
        if (i < s.size() && s[i] == '%') { i++; return "%"; }
        while (i < s.size() && (std::isalpha((unsigned char)s[i]) || s[i] == '/' || (unsigned char)s[i] >= 0x80)) { if (s[i] == '/' && (i + 1 >= s.size() || !std::isalpha((unsigned char)s[i + 1]))) break; i++; }
        return s.substr(b, i - b);
    }
    bool unitOf(const std::string& w0, double& k) {
        std::string w = lower(w0);
        static const std::map<std::string, double> u = {{"mm", 1}, {"cm", 10}, {"m", 1000}, {"in", 25.4}, {"inch", 25.4}, {"inches", 25.4}, {"\"", 25.4}, {"ft", 304.8}, {"'", 304.8}, {"thou", 0.0254},
            {"mm/min", 1}, {"mm/m", 1}, {"mm/sec", 60}, {"mm/s", 60}, {"m/min", 1000}, {"in/min", 25.4}, {"inch/min", 25.4}, {"inches/min", 25.4}, {"ipm", 25.4}, {"in/sec", 1524}, {"inches/sec", 1524},
            {"deg", 0.017453292519943295}, {"degrees", 0.017453292519943295}, {"rad", 1}, {"radians", 1}, {"s", 1}, {"sec", 1}, {"seconds", 1}, {"ms", 0.001}, {"min", 60}, {"minutes", 60}, {"%", 0.01}, {"rpm", 1}};
        auto f = u.find(w); if (f == u.end()) return false; k = f->second; return true;
    }
    double prim(bool& bare) {
        ws(); bare = false;
        if (++depth > 100) { err = "expression is too deep"; return 0; }
        struct D { int& d; ~D() { d--; } } dg{depth};
        if (i >= s.size()) { err = "value expected"; return 0; }
        if (s[i] == '-') { i++; return -prim(bare); }
        if (s[i] == '+') { i++; return prim(bare); }
        if (s[i] == '(') { i++; double v = sum(bare); ws(); if (i < s.size() && s[i] == ')') i++; else err = "missing )"; return v; }
        if (std::isdigit((unsigned char)s[i]) || s[i] == '.') {
            size_t b = i; while (i < s.size() && (std::isdigit((unsigned char)s[i]) || s[i] == '.')) i++;
            if (i + 1 < s.size() && (s[i] == 'e' || s[i] == 'E') && (std::isdigit((unsigned char)s[i + 1]) || ((s[i + 1] == '-' || s[i + 1] == '+') && i + 2 < s.size() && std::isdigit((unsigned char)s[i + 2])))) { i += 2; while (i < s.size() && std::isdigit((unsigned char)s[i])) i++; }
            double v = 0; if (!parseDouble(s.substr(b, i - b), v)) err = "bad number";
            size_t save = i; double k; std::string w = word();
            if (!w.empty() && unitOf(w, k)) return v * k;
            // In "1/8 in" the unit belongs to the whole fraction, not to the 8.
            i = save; ws(); if (i < s.size() && s[i] == '/') {
                size_t n = ++i; ws(); n = i; while (i < s.size() && (std::isdigit((unsigned char)s[i]) || s[i] == '.')) i++;
                double d; if (i > n && parseDouble(s.substr(n, i - n), d) && d != 0) { std::string u = word(); if (!u.empty() && unitOf(u, k)) return v / d * k; }
            }
            i = save; bare = true; return v;
        }
        if (std::isalpha((unsigned char)s[i]) || s[i] == '_') {
            size_t b = i; while (i < s.size() && (std::isalnum((unsigned char)s[i]) || s[i] == '_')) i++;
            std::string n = s.substr(b, i - b); ws();
            if (i < s.size() && s[i] == '(') {
                i++; bool bb; double v = sum(bb); ws(); if (i < s.size() && s[i] == ')') i++; else err = "missing )";
                n = lower(n); bare = bb;
                if (n == "sqrt") return std::sqrt(v);
                if (n == "abs") return std::fabs(v);
                if (n == "sin") return std::sin(v);
                if (n == "cos") return std::cos(v);
                if (n == "tan") return std::tan(v);
                if (n == "int" || n == "floor") return std::floor(v);
                err = "unknown function " + n; return 0;
            }
            auto f = vars.find(n); if (f != vars.end()) return f->second;
            err = "unknown name " + n; return 0;
        }
        err = std::string("unexpected ") + s[i]; return 0;
    }
    double prod(bool& bare) {
        double v = prim(bare);
        for (;;) { ws(); if (!err.empty() || i >= s.size() || (s[i] != '*' && s[i] != '/')) return v;
            char o = s[i++]; bool b; double w = prim(b);
            if (o == '*') v *= w; else if (w == 0) err = "division by zero"; else v /= w;
            // "1/8 in": the unit binds to the whole fraction because v was bare.
            bare = bare && b; }
    }
    double sum(bool& bare) {
        double v = prod(bare); bool all = bare;
        for (;;) { ws(); if (!err.empty() || i >= s.size() || (s[i] != '+' && s[i] != '-')) { bare = all; return v; }
            char o = s[i++]; bool b; double w = prod(b);
            if (all && !b) { v *= us; all = false; } else if (!all && b) w *= us;
            v = o == '+' ? v + w : v - w; }
    }
};
}  // namespace

bool evaluate(const std::string& e0, const std::map<std::string, double, NoCaseLess>& vars, double us, double& out, std::string* err) {
    std::string e = trim(e0); if (!e.empty() && e[0] == '=') e = e.substr(1);
    Expr x{e, vars, us}; bool bare; double v = x.sum(bare); x.ws();
    if (x.err.empty() && x.i < e.size()) x.err = "unexpected " + e.substr(x.i);
    if (!x.err.empty() || !std::isfinite(v)) { if (err) *err = x.err.empty() ? "not a number" : x.err; return false; }
    out = bare ? v * us : v;
    return true;
}

}  // namespace kc
