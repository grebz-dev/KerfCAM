#include "geom.h"

#include <algorithm>
#include <functional>
#include <map>
#include <unordered_map>

namespace kc {

static double ang(Pt v) { return std::atan2(v.y, v.x); }
static double norm2pi(double a) { a = std::fmod(a, 2 * PI); return a < 0 ? a + 2 * PI : a; }

Pt Seg::at(double t) const {
    if (t <= 0) return a;
    if (t >= 1) return b;
    return arc ? c + rot(a - c, sweep * t) : a + (b - a) * t;
}
Pt Seg::tangent(double t) const {
    if (!arc) return unit(b - a);
    Pt r = unit(rot(a - c, sweep * t));
    return sweep > 0 ? leftOf(r) : leftOf(r) * -1;
}
Seg Seg::reversed() const { Seg s = *this; std::swap(s.a, s.b); s.sweep = -sweep; return s; }
Seg Seg::sub(double t0, double t1) const {
    Seg s = *this;
    s.a = at(t0); s.b = at(t1);
    s.sweep = sweep * (t1 - t0);
    return s;
}
Box Seg::box() const {
    Box bx; bx.add(a); bx.add(b);
    if (arc) {
        double r = radius(), a0 = ang(a - c);
        for (int q = 0; q < 4; q++) {
            double d = sweep > 0 ? norm2pi(q * PI / 2 - a0) : norm2pi(a0 - q * PI / 2);
            if (d < std::fabs(sweep)) bx.add(c + Pt{r * std::cos(q * PI / 2), r * std::sin(q * PI / 2)});
        }
    }
    return bx;
}
double Seg::nearest(Pt p, double* tOut) const {
    double t;
    if (!arc) {
        Pt d = b - a; double l2 = dot(d, d);
        t = l2 > 0 ? std::clamp(dot(p - a, d) / l2, 0.0, 1.0) : 0;
    } else {
        double d = ang(p - c) - ang(a - c);
        d = sweep > 0 ? norm2pi(d) : norm2pi(-d);
        double sw = std::fabs(sweep);
        if (d <= sw) t = sw > 0 ? d / sw : 0;
        else t = dist(p, a) <= dist(p, b) ? 0 : 1;
        // Just before the start counts as the start.
    }
    if (tOut) *tOut = t;
    return dist(p, at(t));
}

double Contour::length() const { double l = 0; for (auto& s : segs) l += s.length(); return l; }
double Contour::area() const {
    double A = 0;
    for (auto& s : segs) {
        A += cross(s.a, s.b) / 2;
        if (s.arc) { double r = s.radius(); A += r * r * (s.sweep - std::sin(s.sweep)) / 2; }
    }
    return A;
}
Box Contour::box() const { Box b; for (auto& s : segs) b.add(s.box()); return b; }

bool Contour::contains(Pt p) const {
    // Winding number: exact for lines, and arcs are handled by their swept angle.
    double w = 0;
    for (auto& s : segs) {
        int n = s.arc ? std::max(2, (int)std::ceil(std::fabs(s.sweep) / (PI / 16))) : 1;
        Pt q = s.a - p;
        for (int i = 1; i <= n; i++) {
            Pt r = s.at(double(i) / n) - p;
            w += std::atan2(cross(q, r), dot(q, r));
            q = r;
        }
    }
    return std::fabs(w) > PI;
}
bool Contour::isCircle(Pt* c, double* r) const {
    if (segs.empty() || !closed()) return false;
    double sw = 0;
    for (auto& s : segs) {
        if (!s.arc || dist(s.c, segs[0].c) > 1e-3 || std::fabs(s.radius() - segs[0].radius()) > 1e-3) return false;
        sw += s.sweep;
    }
    if (std::fabs(std::fabs(sw) - 2 * PI) > 1e-2) return false;
    if (c) *c = segs[0].c;
    if (r) *r = segs[0].radius();
    return true;
}
double Contour::nearest(Pt p, int* si, double* st) const {
    double best = 1e300;
    for (size_t i = 0; i < segs.size(); i++) {
        double t, d = segs[i].nearest(p, &t);
        if (d < best - 1e-9) { best = d; if (si) *si = (int)i; if (st) *st = t; }
    }
    return best;
}
Contour Contour::reversed() const {
    Contour r = *this;
    std::reverse(r.segs.begin(), r.segs.end());
    for (auto& s : r.segs) s = s.reversed();
    return r;
}
Contour Contour::transformed(bool mx, bool my, double a, Pt mv) const {
    Contour r = *this;
    auto f = [&](Pt p) { if (mx) p.x = -p.x; if (my) p.y = -p.y; return rot(p, a) + mv; };
    for (auto& s : r.segs) { s.a = f(s.a); s.b = f(s.b); s.c = f(s.c); if (mx != my) s.sweep = -s.sweep; }
    return r;
}

static bool onArc(const Seg& s, Pt p, double& t) {
    double d = ang(p - s.c) - ang(s.a - s.c), sw = std::fabs(s.sweep), r = std::max(s.radius(), 1e-9);
    d = s.sweep > 0 ? norm2pi(d) : norm2pi(-d);
    double tol = 1e-7 / r + 1e-9;
    if (d > 2 * PI - tol && sw < 2 * PI - tol) d = 0;
    if (d > sw + tol) return false;
    t = sw > 0 ? std::min(1.0, d / sw) : 0;
    return true;
}

std::vector<std::pair<double, double>> intersect(const Seg& p, const Seg& q) {
    std::vector<std::pair<double, double>> out;
    if (!p.arc && !q.arc) {
        Pt r = p.b - p.a, s = q.b - q.a, w = q.a - p.a;
        double lr = len(r), ls = len(s), d = cross(r, s);
        if (lr < 1e-12 || ls < 1e-12) return out;
        if (std::fabs(d) < 1e-10 * lr * ls) {
            if (std::fabs(cross(r, w)) / lr > 1e-7) return out;   // parallel, apart
            // Collinear: report the overlap ends.
            for (Pt e : {q.a, q.b}) { double t = dot(e - p.a, r) / (lr * lr); if (t > -1e-9 && t < 1 + 1e-9) out.push_back({std::clamp(t, 0., 1.), len(e - q.a) < 1e-12 ? 0. : 1.}); }
            for (Pt e : {p.a, p.b}) { double t = dot(e - q.a, s) / (ls * ls); if (t > -1e-9 && t < 1 + 1e-9) out.push_back({len(e - p.a) < 1e-12 ? 0. : 1., std::clamp(t, 0., 1.)}); }
            return out;
        }
        double t = cross(w, s) / d, u = cross(w, r) / d, et = 1e-7 / lr, eu = 1e-7 / ls;
        if (t > -et && t < 1 + et && u > -eu && u < 1 + eu) out.push_back({std::clamp(t, 0., 1.), std::clamp(u, 0., 1.)});
        return out;
    }
    if (p.arc && q.arc) {
        double r1 = p.radius(), r2 = q.radius(); Pt d = q.c - p.c; double D = len(d);
        if (D < 1e-7) {
            if (std::fabs(r1 - r2) > 1e-7) return out;
            double t;
            if (onArc(p, q.a, t)) out.push_back({t, 0});
            if (onArc(p, q.b, t)) out.push_back({t, 1});
            if (onArc(q, p.a, t)) out.push_back({0, t});
            if (onArc(q, p.b, t)) out.push_back({1, t});
            return out;
        }
        if (D > r1 + r2 + 1e-7 || D < std::fabs(r1 - r2) - 1e-7) return out;
        double a = (D * D + r1 * r1 - r2 * r2) / (2 * D), h = std::sqrt(std::max(0.0, r1 * r1 - a * a));
        Pt u = d * (1 / D), m = p.c + u * a;
        for (int k = 0; k < (h < 1e-9 ? 1 : 2); k++) {
            Pt x = m + leftOf(u) * (k ? -h : h); double t1, t2;
            if (onArc(p, x, t1) && onArc(q, x, t2)) out.push_back({t1, t2});
        }
        return out;
    }
    if (p.arc) { for (auto& r : intersect(q, p)) out.push_back({r.second, r.first}); return out; }
    // line p, arc q
    Pt d = p.b - p.a; double L = len(d); if (L < 1e-12) return out;
    Pt u = d * (1 / L); double r = q.radius(), m = dot(q.c - p.a, u), h2 = r * r - std::pow(cross(u, q.c - p.a), 2);
    if (h2 < -1e-7 * r) return out;
    double h = std::sqrt(std::max(0.0, h2));
    for (int k = 0; k < (h < 1e-9 ? 1 : 2); k++) {
        double s = m + (k ? h : -h), t2;
        if (s < -1e-7 || s > L + 1e-7) continue;
        if (onArc(q, p.a + u * s, t2)) out.push_back({std::clamp(s / L, 0., 1.), t2});
    }
    return out;
}

namespace {
// Uniform grid over segments for fast distance and crossing tests.
struct SegGrid {
    const std::vector<Seg>& segs; std::vector<Box> boxes; double cell; std::unordered_map<long long, std::vector<int>> cells;
    std::vector<int> seen; int stamp = 0;
    static long long key(long long x, long long y) { return (x << 32) ^ (y & 0xffffffffLL); }
    SegGrid(const std::vector<Seg>& s, double minCell) : segs(s), seen(s.size(), 0) {
        Box all; double sum = 0;
        for (auto& g : s) { boxes.push_back(g.box()); all.add(boxes.back()); sum += std::max(boxes.back().w(), boxes.back().h()); }
        cell = std::max({minCell, 1e-6, s.empty() ? 1 : sum / s.size(), all.valid() ? std::max(all.w(), all.h()) / 500 : 1});
        for (size_t i = 0; i < s.size(); i++) each(boxes[i], [&](long long k) { cells[k].push_back((int)i); });
    }
    void each(const Box& b, const std::function<void(long long)>& f) const {
        for (long long x = (long long)std::floor(b.x1 / cell); x <= (long long)std::floor(b.x2 / cell); x++)
            for (long long y = (long long)std::floor(b.y1 / cell); y <= (long long)std::floor(b.y2 / cell); y++) f(key(x, y));
    }
    void query(const Box& b, const std::function<void(int)>& f) {
        ++stamp;
        each(b, [&](long long k) { auto it = cells.find(k); if (it == cells.end()) return;
            for (int i : it->second) if (seen[i] != stamp) { seen[i] = stamp; if (boxes[i].hits(b)) f(i); } });
    }
    bool closerThan(Pt p, double d) {
        Box b; b.add(p); bool hit = false;
        query(b.grown(d), [&](int i) { if (!hit && segs[i].nearest(p) < d) hit = true; });
        return hit;
    }
};
}  // namespace

void mergeSegs(std::vector<Seg>& s, bool closed) {
    auto joins = [](const Seg& p, const Seg& q) {
        if (p.arc != q.arc || dist(p.b, q.a) > 1e-4) return false;
        if (p.arc) return dist(p.c, q.c) < 1e-3 && std::fabs(p.radius() - q.radius()) < 1e-3 && (p.sweep > 0) == (q.sweep > 0) && std::fabs(p.sweep + q.sweep) < 2 * PI + 1e-6;
        return p.src == q.src && p.src >= 0 && dot(p.tangent(0), q.tangent(0)) > 1 - 1e-12;
    };
    std::vector<Seg> r;
    for (auto& g : s) {
        if (g.length() < 1e-7) continue;
        if (!r.empty() && joins(r.back(), g)) { r.back().b = g.b; r.back().sweep += g.sweep; }
        else r.push_back(g);
    }
    if (closed && r.size() > 1 && joins(r.back(), r.front())) { r.front().a = r.back().a; r.front().sweep += r.back().sweep; r.pop_back(); }
    s = std::move(r);
}

Contour startAt(const Contour& c, int i, double t) {
    Contour r = c; r.segs.clear();
    int n = (int)c.segs.size();
    if (t >= 1 - 1e-9) { i = (i + 1) % n; t = 0; }
    bool split = t > 1e-9;
    r.segs.push_back(split ? c.segs[i].sub(t, 1) : c.segs[i]);
    for (int k = 1; k < n; k++) r.segs.push_back(c.segs[(i + k) % n]);
    if (split) r.segs.push_back(c.segs[i].sub(0, t));
    return r;
}

std::vector<Contour> offset(const Contour& in, double d) {
    std::vector<Contour> out;
    if (in.segs.empty() || in.isPoint()) return out;
    bool closed = in.closed();
    if (std::fabs(d) < 1e-9) { Contour c = in; for (size_t i = 0; i < c.segs.size(); i++) c.segs[i].src = (int)i; return {c}; }
    int n = (int)in.segs.size();

    // Raw offset curve.
    std::vector<Seg> par(n);
    for (int i = 0; i < n; i++) {
        const Seg& s = in.segs[i];
        Pt a = s.a + leftOf(s.tangent(0)) * d, b = s.b + leftOf(s.tangent(1)) * d;
        if (s.arc) {
            double r = s.radius(), r2 = s.sweep > 0 ? r - d : r + d;
            par[i] = r2 > 1e-7 ? Seg::arcOf(a, b, s.c, s.sweep) : Seg::line(a, b);
        } else par[i] = Seg::line(a, b);
        par[i].src = i;
    }
    std::vector<Seg> raw;
    for (int i = 0; i < n; i++) {
        if (par[i].length() > 1e-9) raw.push_back(par[i]);
        if (i + 1 == n && !closed) break;
        const Seg &s = in.segs[i], &q = in.segs[(i + 1) % n]; const Seg& nx = par[(i + 1) % n];
        if (dist(par[i].b, nx.a) < 1e-6) continue;
        Pt t1 = s.tangent(1), t2 = q.tangent(0);
        double turn = std::atan2(cross(t1, t2), dot(t1, t2));
        bool convex = d > 0 ? turn < 0 : turn > 0;      // the offset side opens up
        if (std::fabs(std::fabs(turn) - PI) < 1e-6) { convex = true; turn = d > 0 ? -PI : PI; }
        if (convex) { Seg j = Seg::arcOf(par[i].b, nx.a, s.b, turn); raw.push_back(j); }
        else { Seg j = Seg::line(par[i].b, nx.a); j.src = -2; raw.push_back(j); }
    }

    // Split at every self-intersection.
    int m = (int)raw.size();
    std::vector<std::vector<double>> cuts(m);
    {
        SegGrid g(raw, std::fabs(d));
        for (int i = 0; i < m; i++) g.query(g.boxes[i].grown(1e-6), [&](int j) {
            if (j <= i) return;
            for (auto& x : intersect(raw[i], raw[j])) { cuts[i].push_back(x.first); cuts[j].push_back(x.second); }
        });
    }
    double lim = std::fabs(d) - std::max(1e-5, std::fabs(d) * 1e-5);
    SegGrid orig(in.segs, std::fabs(d));
    std::vector<Seg> keep;
    for (int i = 0; i < m; i++) {
        auto& c = cuts[i]; c.push_back(0); c.push_back(1); std::sort(c.begin(), c.end());
        double L = raw[i].length();
        double prev = 0;
        for (double t : c) {
            if ((t - prev) * L < 1e-6) continue;
            Seg p = raw[i].sub(prev, t); prev = t;
            if (orig.closerThan(p.at(0.5), lim) || orig.closerThan(p.at(0.23), lim) || orig.closerThan(p.at(0.77), lim)) continue;
            keep.push_back(p);
        }
    }

    // Stitch what is left.
    std::vector<char> used(keep.size(), 0);
    std::map<std::pair<long long, long long>, std::vector<int>> starts;
    const double snap = 1e-4;
    auto cellOf = [&](Pt p) { return std::make_pair((long long)std::floor(p.x / snap), (long long)std::floor(p.y / snap)); };
    for (size_t i = 0; i < keep.size(); i++) starts[cellOf(keep[i].a)].push_back((int)i);
    auto next = [&](Pt p) {
        auto k = cellOf(p); int best = -1; double bd = snap;
        for (long long dx = -1; dx <= 1; dx++) for (long long dy = -1; dy <= 1; dy++) {
            auto it = starts.find({k.first + dx, k.second + dy}); if (it == starts.end()) continue;
            for (int i : it->second) if (!used[i] && dist(keep[i].a, p) < bd) { bd = dist(keep[i].a, p); best = i; }
        }
        return best;
    };
    double area = in.area();
    for (size_t i = 0; i < keep.size(); i++) {
        if (used[i]) continue;
        // Open results should begin at a piece nothing leads into.
        Contour r; r.layer = in.layer;
        int k = (int)i;
        while (k >= 0) { used[k] = 1; r.segs.push_back(keep[k]); if (dist(keep[k].b, r.segs[0].a) < snap && closed) break; k = next(keep[k].b); }
        if (!closed) {
            // Extend backwards.
            for (bool more = true; more;) { more = false;
                for (size_t j = 0; j < keep.size(); j++) if (!used[j] && dist(keep[j].b, r.segs[0].a) < snap) { used[j] = 1; r.segs.insert(r.segs.begin(), keep[j]); more = true; break; } }
        }
        bool rc = r.closed(1e-3);
        mergeSegs(r.segs, rc);
        if (r.segs.empty()) continue;
        if (closed) { if (!rc || r.area() * area <= 0 || r.length() < 1e-3) continue; r.segs.back().b = r.segs.front().a; }
        for (size_t j = 1; j < r.segs.size(); j++) r.segs[j].a = r.segs[j - 1].b;
        out.push_back(r);
    }
    return out;
}

std::vector<Contour> chain(std::vector<Contour> in, double tol, bool dedupe) {
    std::vector<Contour> out, loose;
    for (auto& c : in) {
        if (c.segs.empty()) continue;
        if (c.isPoint() || c.closed(std::min(tol, 1e-3))) out.push_back(std::move(c)); else loose.push_back(std::move(c));
    }
    if (dedupe) {
        auto q = [](double v) { return (long long)std::llround(v * 1000); };
        std::map<std::vector<long long>, int> seen;
        auto keyOf = [&](const Contour& c) {
            Pt a = c.segs.front().a, b = c.segs.back().b, m = c.segs[c.segs.size() / 2].at(0.5);
            if (c.closed()) { Box bx = c.box(); return std::vector<long long>{(long long)c.segs.size(), q(bx.x1), q(bx.y1), q(bx.x2), q(bx.y2), q(c.length())}; }
            if (b.x < a.x || (b.x == a.x && b.y < a.y)) std::swap(a, b);
            if (c.segs.size() % 2 == 0) m = {c.length(), 0};
            return std::vector<long long>{-1, q(a.x), q(a.y), q(b.x), q(b.y), q(m.x), q(m.y)};
        };
        auto filt = [&](std::vector<Contour>& v) {
            std::vector<Contour> r;
            for (auto& c : v) {
                auto key = keyOf(c); key.push_back((long long)std::hash<std::string>()(c.layer));
                if (c.isPoint() || seen[key]++ == 0) r.push_back(std::move(c));
            }
            v = std::move(r);
        };
        filt(out); filt(loose);
    }
    double cell = std::max(tol, 1e-4);
    using Key = std::pair<long long, long long>;
    std::map<Key, std::vector<std::pair<int, int>>> ends;
    auto k = [&](Pt p) { return Key{(long long)std::floor(p.x / cell), (long long)std::floor(p.y / cell)}; };
    for (size_t i = 0; i < loose.size(); i++) { ends[k(loose[i].segs.front().a)].push_back({(int)i, 0}); ends[k(loose[i].segs.back().b)].push_back({(int)i, 1}); }
    std::vector<char> used(loose.size(), 0);
    auto find = [&](Pt p, const std::string& layer, int& end) {
        Key c = k(p); int best = -1; double bd = cell;
        for (long long dx = -1; dx <= 1; dx++) for (long long dy = -1; dy <= 1; dy++) {
            auto it = ends.find({c.first + dx, c.second + dy}); if (it == ends.end()) continue;
            for (auto& e : it->second) {
                if (used[e.first] || loose[e.first].layer != layer) continue;
                Pt q = e.second ? loose[e.first].segs.back().b : loose[e.first].segs.front().a;
                if (dist(p, q) <= bd) { bd = dist(p, q); best = e.first; end = e.second; }
            }
        }
        return best;
    };
    for (size_t i = 0; i < loose.size(); i++) {
        if (used[i]) continue;
        used[i] = 1; Contour c = loose[i];
        for (int pass = 0; pass < 2; pass++) {
            int e;
            while (dist(c.segs.front().a, c.segs.back().b) > cell || c.segs.size() < 2) {
                int j = find(c.segs.back().b, c.layer, e); if (j < 0) break;
                used[j] = 1; Contour n = e ? loose[j].reversed() : loose[j];
                Pt p = c.segs.back().b; Seg& f = n.segs.front();
                if (!f.arc) f.a = p; else if (dist(f.a, p) > 1e-9) { if (!c.segs.back().arc) c.segs.back().b = f.a; else if (dist(f.a, p) > 1e-6) c.segs.push_back(Seg::line(p, f.a)); }
                c.segs.insert(c.segs.end(), n.segs.begin(), n.segs.end());
            }
            if (dist(c.segs.front().a, c.segs.back().b) <= cell && c.segs.size() > 1) break;
            if (!pass) c = c.reversed();
        }
        double gap = dist(c.segs.front().a, c.segs.back().b);
        if (gap > 0 && gap <= cell && c.length() > 3 * cell && c.segs.size() > 1) {
            if (!c.segs.back().arc) c.segs.back().b = c.segs.front().a;
            else if (!c.segs.front().arc) c.segs.front().a = c.segs.back().b;
            else if (gap > 1e-6) c.segs.push_back(Seg::line(c.segs.back().b, c.segs.front().a));
        }
        out.push_back(c);
    }
    return out;
}

static bool circle3(Pt a, Pt b, Pt c, Pt& o) {
    double d = 2 * cross(b - a, c - a);
    if (std::fabs(d) < 1e-9) return false;
    double B = dot(b - a, b - a), C = dot(c - a, c - a);
    o = a + Pt{((c.y - a.y) * B - (b.y - a.y) * C) / d, ((b.x - a.x) * C - (c.x - a.x) * B) / d};
    return true;
}

void fitArcs(Contour& c, double tol, int minSegs) {
    if (tol <= 0 || minSegs < 2) return;
    std::vector<Seg> out; size_t n = c.segs.size();
    for (size_t i = 0; i < n;) {
        if (c.segs[i].arc) { out.push_back(c.segs[i++]); continue; }
        size_t best = 0; Pt bestC; double bestSw = 0;
        for (size_t j = i + minSegs - 1; j < n; j++) {
            bool ok = true;
            for (size_t k = i; k <= j && ok; k++) ok = !c.segs[k].arc;
            if (!ok) break;
            Pt a = c.segs[i].a, b = c.segs[j].b, m = c.segs[(i + j + 1) / 2].a, o;
            if (!circle3(a, m, b, o)) break;
            double r = dist(a, o), sw = 0;
            if (r > 1e4) break;
            int sign = 0;
            for (size_t k = i; k <= j && ok; k++) {
                Pt p = c.segs[k].a - o, q = c.segs[k].b - o; double s = std::atan2(cross(p, q), dot(p, q));
                if (!sign) sign = s > 0 ? 1 : -1;
                if (s * sign <= 0 || std::fabs(s) > PI / 4 || std::fabs(len(q) - r) > tol || std::fabs(len((p + q) * 0.5) - r) > tol) ok = false;
                sw += s;
            }
            if (!ok || std::fabs(sw) > PI * 1.5) break;
            best = j; bestC = o; bestSw = sw;
        }
        if (best) { out.push_back(Seg::arcOf(c.segs[i].a, c.segs[best].b, bestC, bestSw)); i = best + 1; }
        else out.push_back(c.segs[i++]);
    }
    c.segs = std::move(out);
}

void flatten(const Seg& s, double tol, std::vector<Pt>& out) {
    if (out.empty() || dist(out.back(), s.a) > 1e-9) out.push_back(s.a);
    if (s.arc) {
        double r = s.radius(), st = r > tol ? 2 * std::acos(1 - tol / r) : PI / 2;
        int n = std::max(1, (int)std::ceil(std::fabs(s.sweep) / std::clamp(st, 0.02, PI / 4)));
        for (int i = 1; i < n; i++) out.push_back(s.at(double(i) / n));
    }
    out.push_back(s.b);
}

}  // namespace kc
