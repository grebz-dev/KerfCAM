#include <algorithm>
#include <cstring>
#include <functional>
#include <set>

#include "model.h"

namespace kc {

struct Mat { double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Pt operator()(Pt p) const { return {a * p.x + c * p.y + e, b * p.x + d * p.y + f}; }
    Mat operator*(const Mat& m) const { return {a * m.a + c * m.b, b * m.a + d * m.b, a * m.c + c * m.d, b * m.c + d * m.d, a * m.e + c * m.f + e, b * m.e + d * m.f + f}; }
    double det() const { return a * d - b * c; }
    double scale() const { return std::sqrt(std::fabs(det())); }
    bool uniform() const { double l1 = std::hypot(a, b), l2 = std::hypot(c, d); return std::fabs(l1 - l2) < 1e-6 * std::max(l1, l2) && std::fabs(a * c + b * d) < 1e-6 * l1 * l2; } };

void addPoly(std::vector<Pt>& pts, std::vector<Seg>& out) {
    for (size_t i = 1; i < pts.size(); i++) if (dist(pts[i - 1], pts[i]) > 1e-7) out.push_back(Seg::line(pts[i - 1], pts[i]));
}

namespace {
struct Sink {
    const ImportOptions& o; Import& out;
    void add(const std::string& layer, std::vector<Seg> s) { if (s.empty()) return; Contour c; c.layer = layer; c.segs = std::move(s); out.contours.push_back(std::move(c)); }
    void curve(const std::string& layer, std::vector<Pt> p) { Contour c; c.layer = layer; addPoly(p, c.segs); fitArcs(c, o.arcTolerance, o.arcMinSegments); if (!c.segs.empty()) out.contours.push_back(std::move(c)); }
    void warn(const std::string& w) { if (std::find(out.warnings.begin(), out.warnings.end(), w) == out.warnings.end()) out.warnings.push_back(w); }
    // An arc under a transform: exact when the scaling is uniform, otherwise flattened.
    std::vector<Seg> arc(const Mat& m, Pt c, double r, double a0, double sweep) {
        auto at = [&](double t) { return c + Pt{r * std::cos(a0 + sweep * t), r * std::sin(a0 + sweep * t)}; };
        if (m.uniform()) { double s = m.det() < 0 ? -sweep : sweep; Pt cc = m(c); int n = std::fabs(sweep) > PI * 1.01 ? 4 : 1; std::vector<Seg> v; for (int i = 0; i < n; i++) v.push_back(Seg::arcOf(m(at(double(i) / n)), m(at(double(i + 1) / n)), cc, s / n)); return v; }
        Contour q; std::vector<Pt> p; double R = r * std::max(std::hypot(m.a, m.b), std::hypot(m.c, m.d)); int n = std::clamp((int)std::ceil(std::fabs(sweep) / std::acos(std::max(0.0, 1 - o.curveTolerance / std::max(R, 1e-6)))), 8, 2000);
        for (int i = 0; i <= n; i++) p.push_back(m(at(double(i) / n)));
        addPoly(p, q.segs); fitArcs(q, o.arcTolerance, o.arcMinSegments); return q.segs;
    }
};
}  // namespace

// ---------------------------------------------------------------- DXF

namespace {
struct Code { int g; std::string v; double d() const { double x = 0; parseDouble(v, x); return x; } int i() const { return (int)d(); } };
struct Ent { std::string type; std::vector<Code> c; std::vector<Ent> sub;
    double num(int g, double def = 0) const { for (auto& x : c) if (x.g == g) return x.d(); return def; }
    std::string str(int g, const std::string& def = "") const { for (auto& x : c) if (x.g == g) return x.v; return def; } };

struct Dxf {
    Sink s; std::vector<Code> codes; std::map<std::string, std::pair<Pt, std::vector<Ent>>> blocks; std::vector<Ent> ents; double unit = 1; std::set<std::string> hidden; int depth = 0; size_t made = 0;

    bool parse(const std::string& data, std::string& err) {
        if (data.compare(0, 18, "AutoCAD Binary DXF") == 0) { err = "This is a binary DXF file. Save it as an ASCII DXF and try again."; return false; }
        std::vector<std::string> lines; size_t p = 0;
        while (p <= data.size()) { size_t e = data.find_first_of("\r\n", p); if (e == std::string::npos) { lines.push_back(data.substr(p)); break; } lines.push_back(data.substr(p, e - p)); p = e + (data[e] == '\r' && e + 1 < data.size() && data[e + 1] == '\n' ? 2 : 1); }
        for (size_t i = 0; i + 1 < lines.size(); i += 2) { double g; if (!parseDouble(lines[i], g)) { if (trim(lines[i]).empty()) { i--; continue; } err = "This DXF file is damaged near line " + std::to_string(i + 1) + "."; return false; } if (g == 999) continue; codes.push_back({(int)g, trim(lines[i + 1])}); }
        std::string sec;
        for (size_t i = 0; i < codes.size();) {
            if (codes[i].g == 0 && codes[i].v == "SECTION") { sec = i + 1 < codes.size() ? codes[i + 1].v : ""; i += 2; continue; }
            if (codes[i].g == 0 && codes[i].v == "ENDSEC") { sec.clear(); i++; continue; }
            if (sec == "HEADER") { if (codes[i].g == 9 && codes[i].v == "$INSUNITS" && i + 1 < codes.size()) { static const double u[] = {0, 25.4, 304.8, 1609344, 1, 10, 1000, 1e6, 2.54e-5, 0.0254, 914.4}; int k = codes[i + 1].i(); if (k > 0 && k <= 10) unit = u[k]; } i++; continue; }
            if (sec == "BLOCKS" || sec == "ENTITIES") {
                std::vector<Ent>* into = &ents; std::vector<Ent> list; Pt base; std::string name;
                if (sec == "BLOCKS") {
                    if (codes[i].g == 0 && codes[i].v == "BLOCK") { Ent b = read(i); name = b.str(2); base = {b.num(10), b.num(20)}; into = &list; } else { i++; continue; }
                }
                while (i < codes.size() && !(codes[i].g == 0 && (codes[i].v == "ENDSEC" || codes[i].v == "ENDBLK"))) into->push_back(read(i));
                if (sec == "BLOCKS") { blocks[lower(name)] = {base, list}; if (i < codes.size() && codes[i].v == "ENDBLK") read(i); }
                continue;
            }
            i++;
        }
        return true;
    }
    Ent read(size_t& i) {
        Ent e; e.type = codes[i++].v;
        while (i < codes.size() && codes[i].g != 0) e.c.push_back(codes[i++]);
        if (e.type == "POLYLINE") { while (i < codes.size() && codes[i].g == 0 && codes[i].v == "VERTEX") e.sub.push_back(read(i)); if (i < codes.size() && codes[i].v == "SEQEND") read(i); }
        if (e.type == "INSERT" && e.num(66) == 1) { while (i < codes.size() && codes[i].g == 0 && codes[i].v == "ATTRIB") read(i); if (i < codes.size() && codes[i].v == "SEQEND") read(i); }
        return e;
    }
    static std::vector<Seg> bulge(Sink& s, const Mat& m, Pt a, Pt b, double k) {
        if (std::fabs(k) < 1e-9) { Pt p = m(a), q = m(b); if (dist(p, q) < 1e-7) return {}; return {Seg::line(p, q)}; }
        double sw = 4 * std::atan(k), d = dist(a, b); if (d < 1e-9) return {}; double r = d / 2 / std::sin(std::fabs(sw) / 2);
        Pt mid = (a + b) * 0.5, n = leftOf(kc::unit(b - a)); Pt c = mid + n * (r * std::cos(sw / 2) * (k > 0 ? 1 : -1));
        auto v = s.arc(m, c, r, std::atan2(a.y - c.y, a.x - c.x), sw); if (!v.empty()) { v.front().a = m(a); v.back().b = m(b); } return v;
    }
    void poly(const std::string& layer, const Mat& m, const std::vector<std::pair<Pt, double>>& v, bool closed) {
        std::vector<Seg> r; size_t n = v.size(); if (n < 2) return;
        for (size_t i = 0; i + (closed ? 0 : 1) < n; i++) { auto x = bulge(s, m, v[i].first, v[(i + 1) % n].first, v[i].second); r.insert(r.end(), x.begin(), x.end()); }
        s.add(layer, r);
    }
    void draw(const Ent& e, const Mat& m0, const std::string& parentLayer) {
        if (e.num(67) == 1 || e.num(60) == 1 || ++made > 2000000) return;
        std::string layer = e.str(8, "0"); if (layer == "0" && !parentLayer.empty()) layer = parentLayer;
        if (!validUtf8(layer)) layer = cp1252ToUtf8(layer);
        Mat m = m0; const std::string& t = e.type;
        // A (0,0,-1) extrusion mirrors the entity's own coordinate system.
        if (e.num(230, 1) < 0 && t != "LINE" && t != "POINT" && t != "SPLINE" && t != "ELLIPSE") m = m * Mat{-1, 0, 0, 1, 0, 0};
        Pt p{e.num(10), e.num(20)};
        if (t == "LINE") { Pt q{e.num(11), e.num(21)}; if (dist(m(p), m(q)) > 1e-7) s.add(layer, {Seg::line(m(p), m(q))}); }
        else if (t == "CIRCLE") s.add(layer, s.arc(m, p, std::fabs(e.num(40)), 0, 2 * PI));
        else if (t == "ARC") { double a = e.num(50) * PI / 180, b = e.num(51) * PI / 180, w = std::fmod(b - a, 2 * PI); if (w <= 1e-9) w += 2 * PI; s.add(layer, s.arc(m, p, std::fabs(e.num(40)), a, w)); }
        else if (t == "LWPOLYLINE") {
            std::vector<std::pair<Pt, double>> v; for (auto& c : e.c) { if (c.g == 10) v.push_back({{c.d(), 0}, 0}); else if (c.g == 20 && !v.empty()) v.back().first.y = c.d(); else if (c.g == 42 && !v.empty()) v.back().second = c.d(); }
            poly(layer, m, v, (int)e.num(70) & 1);
        } else if (t == "POLYLINE") {
            int f = (int)e.num(70); if (f & (16 | 64)) { s.warn("3D meshes in the drawing were skipped."); return; }
            std::vector<std::pair<Pt, double>> v; for (auto& x : e.sub) if (!((int)x.num(70) & 16)) v.push_back({{x.num(10), x.num(20)}, x.num(42)});
            poly(layer, m, v, f & 1);
        } else if (t == "ELLIPSE") {
            Pt maj{e.num(11), e.num(21)}, mn = leftOf(maj) * e.num(40, 1); if (e.num(230, 1) < 0) mn = mn * -1; double a = e.num(41), b = e.num(42, 2 * PI); if (b <= a) b += 2 * PI;
            Mat em{maj.x, maj.y, mn.x, mn.y, p.x, p.y}; s.add(layer, s.arc(m * em, {0, 0}, 1, a, b - a));
        } else if (t == "SPLINE") spline(e, m, layer);
        else if (t == "POINT") { if (s.o.dxfPointsForDrilling) s.add(layer, {Seg::line(m(p), m(p))}); }
        else if (t == "SOLID" || t == "TRACE") { std::vector<std::pair<Pt, double>> v{{p, 0}, {{e.num(11), e.num(21)}, 0}, {{e.num(13), e.num(23)}, 0}, {{e.num(12), e.num(22)}, 0}}; poly(layer, m, v, true); }
        else if (t == "INSERT") {
            auto b = blocks.find(lower(e.str(2))); if (b == blocks.end()) return;
            if (depth > 16) { s.warn("Blocks nested too deeply were skipped."); return; }
            double sx = e.num(41, 1), sy = e.num(42, 1), r = e.num(50) * PI / 180; int cols = std::clamp((int)e.num(70, 1), 1, 1000), rows = std::clamp((int)e.num(71, 1), 1, 1000);
            Mat ro{std::cos(r), std::sin(r), -std::sin(r), std::cos(r), p.x, p.y}; depth++;
            for (int y = 0; y < rows; y++) for (int x = 0; x < cols; x++) { Mat k = m * ro * Mat{1, 0, 0, 1, x * e.num(44), y * e.num(45)} * Mat{sx, 0, 0, sy, 0, 0} * Mat{1, 0, 0, 1, -b->second.first.x, -b->second.first.y}; for (auto& q : b->second.second) draw(q, k, layer); }
            depth--;
        } else if (t == "TEXT" || t == "MTEXT") s.warn("Text in the drawing was skipped. Explode or convert it to curves in your CAD package to cut it.");
        else if (t == "HATCH" || t == "DIMENSION" || t == "LEADER" || t == "MLINE" || t == "REGION" || t == "3DSOLID" || t == "BODY") s.warn(t + " objects in the drawing were skipped.");
    }
    void spline(const Ent& e, const Mat& m, const std::string& layer) {
        int deg = std::clamp((int)e.num(71, 3), 1, 10); std::vector<double> k, w; std::vector<Pt> c, fit;
        for (auto& x : e.c) { if (x.g == 40) k.push_back(x.d()); else if (x.g == 41) w.push_back(x.d()); else if (x.g == 10) c.push_back({x.d(), 0}); else if (x.g == 20 && !c.empty()) c.back().y = x.d(); else if (x.g == 11) fit.push_back({x.d(), 0}); else if (x.g == 21 && !fit.empty()) fit.back().y = x.d(); }
        int n = (int)c.size();
        if (n < deg + 1 || (int)k.size() < n + deg + 1) { if (fit.size() > 1) { s.warn("A spline without control points was drawn through its fit points."); std::vector<Pt> p; for (auto q : fit) p.push_back(m(q)); s.curve(layer, p); } return; }
        if ((int)w.size() != n) w.assign(n, 1);
        auto eval = [&](int span, double u) {
            double x[11], y[11], z[11];
            for (int j = 0; j <= deg; j++) { int i = span - deg + j; x[j] = c[i].x * w[i]; y[j] = c[i].y * w[i]; z[j] = w[i]; }
            for (int r = 1; r <= deg; r++) for (int j = deg; j >= r; j--) { int i = span - deg + j; double den = k[i + deg - r + 1] - k[i], a = den > 0 ? (u - k[i]) / den : 0; x[j] = (1 - a) * x[j - 1] + a * x[j]; y[j] = (1 - a) * y[j - 1] + a * y[j]; z[j] = (1 - a) * z[j - 1] + a * z[j]; }
            return m(Pt{x[deg] / z[deg], y[deg] / z[deg]});
        };
        std::vector<Pt> p; double tol = s.o.curveTolerance;
        for (int sp = deg; sp < n; sp++) {
            double u0 = k[sp], u1 = k[sp + 1]; if (u1 - u0 < 1e-12) continue;
            if (p.empty()) p.push_back(eval(sp, u0));
            std::function<void(double, Pt, double, Pt, int)> rec = [&](double a, Pt pa, double b, Pt pb, int d) {
                Pt q = eval(sp, (a + b) / 2), q1 = eval(sp, a + (b - a) * 0.25), q2 = eval(sp, a + (b - a) * 0.75); Seg l = Seg::line(pa, pb);
                if (d < 12 && (d < 2 || l.nearest(q) > tol || l.nearest(q1) > tol || l.nearest(q2) > tol)) { rec(a, pa, (a + b) / 2, q, d + 1); rec((a + b) / 2, q, b, pb, d + 1); } else p.push_back(pb); };
            rec(u0, p.back(), u1, eval(sp, u1), 0);
        }
        s.curve(layer, p);
    }
};
}  // namespace

bool importDxf(const std::string& data, const ImportOptions& o, Import& out, std::string& err) {
    Dxf d{{o, out}, {}, {}, {}, 1, {}, 0, 0}; if (!d.parse(data, err)) return false;
    double u = (o.dxfUnitScale > 0 ? o.dxfUnitScale : d.unit) * o.scale; out.unitScale = u; Mat m{u, 0, 0, u, 0, 0};
    for (auto& e : d.ents) d.draw(e, m, "");
    if (out.contours.empty()) { err = "The DXF file has nothing in it that can be cut."; return false; }
    return true;
}

// ---------------------------------------------------------------- SVG

namespace {
struct Node { std::string tag; std::map<std::string, std::string> at; std::vector<Node> kids; std::string get(const char* k, const std::string& d = "") const { auto i = at.find(k); return i == at.end() ? d : i->second; } };

struct Xml {
    const std::string& s; size_t i = 0; int depth = 0;
    static std::string ent(const std::string& v) {
        std::string r; for (size_t i = 0; i < v.size(); i++) { if (v[i] != '&') { r += v[i]; continue; } size_t e = v.find(';', i); if (e == std::string::npos || e - i > 10) { r += '&'; continue; } std::string n = v.substr(i + 1, e - i - 1); i = e;
            if (n == "lt") r += '<'; else if (n == "gt") r += '>'; else if (n == "amp") r += '&'; else if (n == "quot") r += '"'; else if (n == "apos") r += '\'';
            else if (n[0] == '#') { long c = std::strtol(n.c_str() + (n.size() > 1 && n[1] == 'x' ? 2 : 1), nullptr, n.size() > 1 && n[1] == 'x' ? 16 : 10); if (c > 0 && c < 0x80) r += (char)c; else if (c < 0x800) { r += (char)(0xC0 | c >> 6); r += (char)(0x80 | (c & 63)); } else { r += (char)(0xE0 | c >> 12); r += (char)(0x80 | ((c >> 6) & 63)); r += (char)(0x80 | (c & 63)); } } } return r; }
    void children(Node& p) {
        if (++depth > 400) { i = s.size(); return; }
        while (i < s.size()) {
            size_t l = s.find('<', i); if (l == std::string::npos) { i = s.size(); break; } i = l + 1;
            if (s.compare(i, 3, "!--") == 0) { size_t e = s.find("-->", i); i = e == std::string::npos ? s.size() : e + 3; continue; }
            if (s.compare(i, 8, "![CDATA[") == 0) { size_t e = s.find("]]>", i); i = e == std::string::npos ? s.size() : e + 3; continue; }
            if (s[i] == '!') { int b = 0; for (; i < s.size(); i++) { if (s[i] == '[') b++; else if (s[i] == ']') b--; else if (s[i] == '>' && b <= 0) break; } i++; continue; }
            if (s[i] == '?') { size_t e = s.find("?>", i); i = e == std::string::npos ? s.size() : e + 2; continue; }
            if (s[i] == '/') { size_t e = s.find('>', i); i = e == std::string::npos ? s.size() : e + 1; break; }
            Node n; size_t b = i; while (i < s.size() && !std::isspace((unsigned char)s[i]) && s[i] != '>' && s[i] != '/') i++;
            n.tag = s.substr(b, i - b); size_t c = n.tag.find(':'); if (c != std::string::npos) n.tag = n.tag.substr(c + 1);
            bool self = false;
            while (i < s.size()) {
                while (i < s.size() && std::isspace((unsigned char)s[i])) i++;
                if (i >= s.size()) break;
                if (s[i] == '>') { i++; break; } if (s[i] == '/') { self = true; i++; continue; }
                b = i; while (i < s.size() && s[i] != '=' && !std::isspace((unsigned char)s[i]) && s[i] != '>') i++; std::string k = s.substr(b, i - b);
                while (i < s.size() && std::isspace((unsigned char)s[i])) i++; if (i >= s.size() || s[i] != '=') continue; i++;
                while (i < s.size() && std::isspace((unsigned char)s[i])) i++; if (i >= s.size()) break; char q = s[i++]; if (q != '"' && q != '\'') continue;
                size_t e = s.find(q, i); if (e == std::string::npos) { i = s.size(); break; } n.at[k] = ent(s.substr(i, e - i)); i = e + 1;
            }
            if (!self) children(n);
            p.kids.push_back(std::move(n));
        }
        depth--;
    }
};

struct Scan { const std::string& s; size_t i = 0; void ws() { while (i < s.size() && (std::isspace((unsigned char)s[i]) || s[i] == ',')) i++; }
    bool num(double& v) { ws(); size_t b = i; if (i < s.size() && (s[i] == '-' || s[i] == '+')) i++; bool dig = false, dot = false; while (i < s.size() && (std::isdigit((unsigned char)s[i]) || (s[i] == '.' && !dot))) { if (s[i] == '.') dot = true; else dig = true; i++; } if (!dig) { i = b; return false; }
        if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) { size_t k = i + 1; if (k < s.size() && (s[k] == '-' || s[k] == '+')) k++; if (k < s.size() && std::isdigit((unsigned char)s[k])) { while (k < s.size() && std::isdigit((unsigned char)s[k])) k++; i = k; } }
        return parseDouble(s.substr(b, i - b), v); }
    bool flag(double& v) { ws(); if (i < s.size() && (s[i] == '0' || s[i] == '1')) { v = s[i++] - '0'; return true; } return false; } };

double svgLen(const std::string& t, double ref, double def) { Scan sc{t}; double v; if (!sc.num(v)) return def; std::string u = lower(trim(t.substr(sc.i))); if (u == "mm") return v * 96 / 25.4; if (u == "cm") return v * 960 / 25.4; if (u == "in") return v * 96; if (u == "pt") return v * 96 / 72; if (u == "pc") return v * 16; if (u == "%") return v * ref / 100; return v; }

struct Svg {
    Sink s; std::map<std::string, const Node*> ids; int depth = 0; std::map<std::string, std::string> css;
    static Mat transform(const std::string& t) {
        Mat m; Scan sc{t};
        while (sc.i < t.size()) {
            sc.ws(); size_t b = sc.i; while (sc.i < t.size() && std::isalpha((unsigned char)t[sc.i])) sc.i++; std::string f = t.substr(b, sc.i - b); size_t p = t.find('(', sc.i); if (f.empty() || p == std::string::npos) break; sc.i = p + 1;
            std::vector<double> v; double x; while (sc.num(x)) v.push_back(x); p = t.find(')', sc.i); if (p == std::string::npos) break; sc.i = p + 1; size_t n = v.size(); auto g = [&](size_t k, double d) { return k < n ? v[k] : d; }; Mat q;
            if (f == "matrix" && n == 6) q = {v[0], v[1], v[2], v[3], v[4], v[5]}; else if (f == "translate") q = {1, 0, 0, 1, g(0, 0), g(1, 0)}; else if (f == "scale") q = {g(0, 1), 0, 0, g(1, g(0, 1)), 0, 0};
            else if (f == "rotate") { double a = g(0, 0) * PI / 180; q = Mat{1, 0, 0, 1, g(1, 0), g(2, 0)} * Mat{std::cos(a), std::sin(a), -std::sin(a), std::cos(a), 0, 0} * Mat{1, 0, 0, 1, -g(1, 0), -g(2, 0)}; }
            else if (f == "skewX") q = {1, 0, std::tan(g(0, 0) * PI / 180), 1, 0, 0}; else if (f == "skewY") q = {1, std::tan(g(0, 0) * PI / 180), 0, 1, 0, 0};
            m = m * q;
        }
        return m;
    }
    std::string prop(const Node& n, const std::string& k) {
        std::string st = n.get("style"); for (auto& d : split(st, ';')) { size_t c = d.find(':'); if (c != std::string::npos && trim(d.substr(0, c)) == k) return trim(d.substr(c + 1)); }
        for (auto& c : split(n.get("class"), ' ')) { auto f = css.find("." + c + "/" + k); if (f != css.end()) return f->second; }
        return n.get(k.c_str());
    }
    void sheet(const std::string& data) {   // only .class { stroke: ...; } rules matter here
        size_t i = 0; while ((i = data.find("<style", i)) != std::string::npos) { size_t e = data.find("</style", i); if (e == std::string::npos) break; std::string t = data.substr(i, e - i); i = e; size_t p = 0;
            while ((p = t.find('{', p)) != std::string::npos) { size_t q = t.find('}', p), b = t.find_last_of("}>", p); if (q == std::string::npos) break; std::string sel = t.substr(b == std::string::npos ? 0 : b + 1, p - (b == std::string::npos ? 0 : b + 1)); for (auto& d : split(t.substr(p + 1, q - p - 1), ';')) { size_t c = d.find(':'); if (c != std::string::npos) for (auto& x : split(sel, ',')) css[trim(x) + "/" + trim(d.substr(0, c))] = trim(d.substr(c + 1)); } p = q + 1; } }
    }
    void bez(const Mat& m, Pt a, Pt b, Pt c, Pt d, std::vector<Pt>& p) {
        a = m(a); b = m(b); c = m(c); d = m(d); double dev = std::max(len(a - b * 2 + c), len(b - c * 2 + d)); int n = std::clamp((int)std::ceil(std::sqrt(0.75 * dev / s.o.curveTolerance)), 1, 2000); if (p.empty()) p.push_back(a);
        for (int i = 1; i <= n; i++) { double t = double(i) / n, u = 1 - t; p.push_back(i == n ? d : a * (u * u * u) + b * (3 * u * u * t) + c * (3 * u * t * t) + d * (t * t * t)); }
    }
    void path(const std::string& d, const Mat& m, const std::string& layer) {
        Scan sc{d}; char cmd = 0; Pt at, start, ctl; char last = 0; std::vector<Seg> cur;
        auto flush = [&] { s.add(layer, cur); cur.clear(); };
        auto line = [&](Pt q) { Pt a = m(at), b = m(q); if (dist(a, b) > 1e-7) cur.push_back(Seg::line(a, b)); at = q; };
        auto curve = [&](Pt b, Pt c, Pt e) { std::vector<Pt> p; bez(m, at, b, c, e, p); Contour k; addPoly(p, k.segs); fitArcs(k, s.o.arcTolerance, s.o.arcMinSegments); cur.insert(cur.end(), k.segs.begin(), k.segs.end()); at = e; };
        while (true) {
            sc.ws(); if (sc.i >= d.size()) break;
            if (std::isalpha((unsigned char)d[sc.i])) cmd = d[sc.i++]; else if (!cmd || cmd == 'Z' || cmd == 'z') break;
            bool rel = std::islower((unsigned char)cmd); char C = (char)std::toupper((unsigned char)cmd); Pt o = rel ? at : Pt{}; double v[7]; auto rd = [&](int n) { for (int i = 0; i < n; i++) if (!sc.num(v[i])) return false; return true; };
            if (C == 'Z') { line(start); if (!cur.empty() && dist(cur.back().b, cur.front().a) < 1e-6) cur.back().b = cur.front().a; flush(); last = 'Z'; continue; }
            if (C == 'M') { if (!rd(2)) break; flush(); at = o + Pt{v[0], v[1]}; start = at; cmd = rel ? 'l' : 'L'; }
            else if (C == 'L') { if (!rd(2)) break; line(o + Pt{v[0], v[1]}); }
            else if (C == 'H') { if (!rd(1)) break; line({o.x + v[0], at.y}); }
            else if (C == 'V') { if (!rd(1)) break; line({at.x, o.y + v[0]}); }
            else if (C == 'C') { if (!rd(6)) break; Pt c2 = o + Pt{v[2], v[3]}; curve(o + Pt{v[0], v[1]}, c2, o + Pt{v[4], v[5]}); ctl = c2; }
            else if (C == 'S') { if (!rd(4)) break; Pt c1 = last == 'C' || last == 'S' ? at * 2 - ctl : at, c2 = o + Pt{v[0], v[1]}; curve(c1, c2, o + Pt{v[2], v[3]}); ctl = c2; }
            else if (C == 'Q' || C == 'T') { Pt q, e; if (C == 'Q') { if (!rd(4)) break; q = o + Pt{v[0], v[1]}; e = o + Pt{v[2], v[3]}; } else { if (!rd(2)) break; q = last == 'Q' || last == 'T' ? at * 2 - ctl : at; e = o + Pt{v[0], v[1]}; } curve(at + (q - at) * (2 / 3.0), e + (q - e) * (2 / 3.0), e); ctl = q; }
            else if (C == 'A') { if (!sc.num(v[0]) || !sc.num(v[1]) || !sc.num(v[2]) || !sc.flag(v[3]) || !sc.flag(v[4]) || !sc.num(v[5]) || !sc.num(v[6])) break; ellArc(m, at, std::fabs(v[0]), std::fabs(v[1]), v[2] * PI / 180, v[3] != 0, v[4] != 0, o + Pt{v[5], v[6]}, cur); at = o + Pt{v[5], v[6]}; }
            else break;
            last = C;
        }
        flush();
    }
    void ellArc(const Mat& m, Pt a, double rx, double ry, double phi, bool large, bool sweep, Pt b, std::vector<Seg>& cur) {
        if (dist(a, b) < 1e-12) return; if (rx < 1e-12 || ry < 1e-12) { cur.push_back(Seg::line(m(a), m(b))); return; }
        Pt p = rot((a - b) * 0.5, -phi); double l = p.x * p.x / (rx * rx) + p.y * p.y / (ry * ry); if (l > 1) { rx *= std::sqrt(l); ry *= std::sqrt(l); }
        double q = (rx * rx * ry * ry - rx * rx * p.y * p.y - ry * ry * p.x * p.x) / (rx * rx * p.y * p.y + ry * ry * p.x * p.x), k = std::sqrt(std::max(0.0, q)) * (large == sweep ? -1 : 1);
        Pt cp{k * rx * p.y / ry, -k * ry * p.x / rx}, c = rot(cp, phi) + (a + b) * 0.5; double t0 = std::atan2((p.y - cp.y) / ry, (p.x - cp.x) / rx), t1 = std::atan2((-p.y - cp.y) / ry, (-p.x - cp.x) / rx), dt = t1 - t0;
        if (sweep && dt < 0) dt += 2 * PI; if (!sweep && dt > 0) dt -= 2 * PI;
        Mat e{rx * std::cos(phi), rx * std::sin(phi), -ry * std::sin(phi), ry * std::cos(phi), c.x, c.y}; auto v = s.arc(m * e, {0, 0}, 1, t0, dt); if (v.empty()) return; v.front().a = m(a); v.back().b = m(b); cur.insert(cur.end(), v.begin(), v.end());
    }
    void index(const Node& n) { if (n.at.count("id")) ids[n.at.at("id")] = &n; for (auto& k : n.kids) index(k); }
    void draw(const Node& n, Mat m, std::string layer, std::string stroke, double w, double h) {
        const std::string& t = n.tag; if (t == "defs" || t == "clipPath" || t == "mask" || t == "pattern" || t == "marker" || t == "metadata" || t == "namedview" || (t == "symbol" && !depth) || t == "style" || prop(n, "display") == "none") return;
        if (n.at.count("transform")) m = m * transform(n.at.at("transform"));
        std::string c = prop(n, "stroke"); if (c.empty() || c == "none") { std::string f = prop(n, "fill"); if (!f.empty() && f != "none" && (c == "none" || stroke.empty() || stroke == "none")) c = f; } if (!c.empty()) stroke = c;
        if (t == "g" || t == "a" || t == "svg" || t == "symbol" || t == "switch") {
            if (t == "g" && n.get("inkscape:groupmode") == "layer") layer = n.get("inkscape:label", n.get("id", "0")); else if (t == "g" && layer.empty() && n.at.count("id")) layer = n.at.at("id");
            for (auto& k : n.kids) draw(k, m, layer, stroke, w, h); return;
        }
        std::string l = s.o.svgColoursAsLayers ? (stroke.empty() ? "black" : lower(stroke)) : layer.empty() ? "0" : layer;
        auto len = [&](const char* k, double ref, double d = 0) { return svgLen(n.get(k), ref, d); };
        if (t == "path") path(n.get("d"), m, l);
        else if (t == "line") { Pt a = m({len("x1", w), len("y1", h)}), b = m({len("x2", w), len("y2", h)}); if (dist(a, b) > 1e-7) s.add(l, {Seg::line(a, b)}); }
        else if (t == "polyline" || t == "polygon") { std::vector<Pt> p; std::string v = n.get("points"); Scan sc{v}; double x, y; while (sc.num(x) && sc.num(y)) p.push_back(m({x, y})); if (t == "polygon" && p.size() > 2) p.push_back(p[0]); std::vector<Seg> r; addPoly(p, r); s.add(l, r); }
        else if (t == "circle") { double r = len("r", w); if (r > 0) s.add(l, s.arc(m, {len("cx", w), len("cy", h)}, r, 0, 2 * PI)); }
        else if (t == "ellipse") { double rx = len("rx", w), ry = len("ry", h); if (rx > 0 && ry > 0) s.add(l, s.arc(m * Mat{rx, 0, 0, ry, len("cx", w), len("cy", h)}, {0, 0}, 1, 0, 2 * PI)); }
        else if (t == "rect") {
            double x = len("x", w), y = len("y", h), W = len("width", w), H = len("height", h), rx = len("rx", w, -1), ry = len("ry", h, -1); if (W <= 0 || H <= 0) return; if (rx < 0) rx = ry; if (ry < 0) ry = rx; rx = std::min(std::max(rx, 0.0), W / 2); ry = std::min(std::max(ry, 0.0), H / 2);
            std::vector<Seg> r; auto ln = [&](Pt a, Pt b) { a = m(a); b = m(b); if (dist(a, b) > 1e-7) r.push_back(Seg::line(a, b)); }; auto co = [&](Pt c, double a0) { if (rx <= 0 || ry <= 0) return; auto v = s.arc(m * Mat{rx, 0, 0, ry, c.x, c.y}, {0, 0}, 1, a0, PI / 2); r.insert(r.end(), v.begin(), v.end()); };
            ln({x + rx, y}, {x + W - rx, y}); co({x + W - rx, y + ry}, -PI / 2); ln({x + W, y + ry}, {x + W, y + H - ry}); co({x + W - rx, y + H - ry}, 0); ln({x + W - rx, y + H}, {x + rx, y + H}); co({x + rx, y + H - ry}, PI / 2); ln({x, y + H - ry}, {x, y + ry}); co({x + rx, y + ry}, PI);
            s.add(l, r);
        } else if (t == "use") { std::string h1 = n.get("href", n.get("xlink:href")); if (h1.size() < 2 || depth > 16) return; auto f = ids.find(h1.substr(1)); if (f == ids.end()) return; depth++; draw(*f->second, m * Mat{1, 0, 0, 1, len("x", w), len("y", h)}, layer, stroke, w, h); depth--; }
        else if (t == "text") s.warn("Text in the drawing was skipped. Convert it to paths in your drawing program to cut it."); else if (t == "image") s.warn("Pictures in the drawing were skipped.");
    }
};
}  // namespace

bool importSvg(const std::string& data, const ImportOptions& o, Import& out, std::string& err) {
    Node root; Xml x{data}; while (x.i < data.size()) { size_t b = x.i; x.children(root); if (x.i == b) break; }
    const Node* svg = nullptr; for (auto& k : root.kids) if (k.tag == "svg") svg = &k;
    if (!svg) { err = "This is not an SVG drawing."; return false; }
    double vb[4] = {0, 0, 0, 0}; std::string v = svg->get("viewBox"); Scan sc{v}; bool has = sc.num(vb[0]) && sc.num(vb[1]) && sc.num(vb[2]) && sc.num(vb[3]) && vb[2] > 0 && vb[3] > 0;
    double w = svgLen(svg->get("width"), vb[2], has ? vb[2] : 100), h = svgLen(svg->get("height"), vb[3], has ? vb[3] : 100); if (svg->get("width").find('%') != std::string::npos && has) w = vb[2], h = vb[3];
    double k = has ? std::min(w / vb[2], h / vb[3]) : 1, mm = 25.4 / 96 * o.scale; out.unitScale = k * mm;
    // SVG's Y axis points down.
    Mat m = Mat{mm, 0, 0, -mm, 0, h * mm} * Mat{k, 0, 0, k, -vb[0] * k, -vb[1] * k};
    Svg s{{o, out}, {}, 0, {}}; s.sheet(data); s.index(*svg); Node top = *svg; top.at.erase("transform"); s.ids.clear(); s.index(top); s.draw(top, m, "", "", has ? vb[2] : w, has ? vb[3] : h);
    if (out.contours.empty()) { err = "The SVG file has nothing in it that can be cut."; return false; }
    return true;
}

bool importDrawing(const std::string& path, const ImportOptions& o, Part& part, std::vector<std::string>& warnings, std::string& err) {
    std::string d, ext = extension(path); if (!readFile(path, d)) { err = "Cannot open " + path; return false; }
    Import im; if (ext == "dxf") { if (!importDxf(d, o, im, err)) return false; } else if (ext == "svg") { if (!importSvg(d, o, im, err)) return false; } else { err = "KerfCAM can open DXF and SVG drawings, not ." + ext + " files."; return false; }
    for (auto& c : im.contours) for (auto& s : c.segs) if (!std::isfinite(s.a.x + s.a.y + s.b.x + s.b.y) || std::fabs(s.a.x) > 1e7 || std::fabs(s.a.y) > 1e7) { err = "The drawing contains impossible coordinates."; return false; }
    part.contours = chain(std::move(im.contours), o.linkTolerance, o.removeDuplicates);
    Box b = part.localBox(); Pt c = b.centre(); for (auto& k : part.contours) k = k.transformed(false, false, 0, c * -1);
    part.drawingOrigin = c * -1; part.drawingFile = path; part.name = stem(path);
    if (o.position == 0) part.pos = c; else if (o.position == 1) part.pos = {0, 0};
    warnings = im.warnings;
    int open = 0; for (auto& k : part.contours) if (!k.closed() && !k.isPoint()) open++;
    if (open) warnings.push_back(std::to_string(open) + (open == 1 ? " outline is" : " outlines are") + " not closed. Turn on Show path ends to find the gaps.");
    return true;
}

}  // namespace kc
