#include "toolpath.h"

#include <algorithm>
#include <numeric>
#include <set>

namespace kc {

// SheetCam draws arc lead-ins as a quarter turn whose radius is 0.64 of the stated length,
// and shortens a lead that does not fit in steps of 20%. Both were measured from its output.
static const double kArcLead = 0.64, kShrink = 0.8;

std::vector<int> nestingDepth(const std::vector<Contour>& cs, std::vector<int>* outer) {
    int n = (int)cs.size(); std::vector<int> d(n, 0); std::vector<Box> bx(n); std::vector<char> cl(n); std::vector<double> ar(n);
    if (outer) { outer->resize(n); std::iota(outer->begin(), outer->end(), 0); }
    for (int i = 0; i < n; i++) { bx[i] = cs[i].box(); cl[i] = cs[i].closed(); ar[i] = cl[i] ? std::fabs(cs[i].area()) : 0; }
    for (int i = 0; i < n; i++) {
        double big = -1;
        for (int j = 0; j < n; j++) {
            if (i == j || !cl[j] || !bx[j].grown(1e-6).contains(bx[i]) || (cl[i] && ar[j] <= ar[i])) continue;
            if (!cs[j].contains(cs[i].segs[cs[i].segs.size() / 2].at(0.5))) continue;
            d[i]++;
            if (outer && ar[j] > big) { big = ar[j]; (*outer)[i] = j; }
        }
    }
    return d;
}

static std::vector<int> layerContours(const Part& src, const Operation& o) {
    std::vector<int> r; std::string l = o.p.str("Layer");
    for (size_t i = 0; i < src.contours.size(); i++) if (src.contours[i].layer == l) r.push_back((int)i);
    return r;
}
// Pairs start points with contours: result[start] is a contour index or -1. Several strokes can
// share an end, so a contour that already has its start gives way to one that has none.
static std::map<int, int> matchStarts(const Part& src, const std::vector<int>& ids, int opId, double limit) {
    std::map<int, int> byContour;
    for (size_t s = 0; s < src.starts.size(); s++) {
        const StartPoint& sp = src.starts[s]; if (sp.opId != opId) continue;
        std::vector<double> d; double bd = 1e300; for (int i : ids) { d.push_back(src.contours[i].isPoint() ? 1e300 : src.contours[i].nearest(sp.pos)); bd = std::min(bd, d.back()); }
        if (bd > limit) continue;
        int best = -1, score = -1;
        for (size_t k = 0; k < ids.size(); k++) {
            if (d[k] > bd + 1e-3 || byContour.count(ids[k])) continue;
            const Contour& c = src.contours[ids[k]]; int q = !c.closed() && dist(c.segs.front().a, sp.pos) < 1e-2 ? 2 : !c.closed() && dist(c.segs.back().b, sp.pos) < 1e-2 ? 1 : 0;
            if (q > score) { score = q; best = ids[k]; }
        }
        if (best >= 0) byContour[best] = (int)s;
    }
    return byContour;
}

namespace {
// Everything needed to turn one contour into a cut.
struct Maker {
    const Job& job; const Part& part; const Part& src; const Operation& op; const PathSettings& set;
    int partIdx, opIdx; const Tool* tool; double kerf, feed; int method;
    std::vector<int> ids; std::vector<Contour> placed; std::vector<int> depth, group; std::vector<Box> boxes;

    Maker(const Job& j, int p, int o, const PathSettings& s) : job(j), part(j.parts[p]), src(j.source(j.parts[p])), op(src.ops[o]), set(s), partIdx(p), opIdx(o) {
        tool = j.tool(op.p.integer("Tool")); kerf = tool ? tool->kerf() : 0; feed = op.p.num("Feed rate", tool ? tool->p.num("Feed rate") : 0); method = op.p.integer("Contour method", OUTSIDE_OFFSET);
        ids = layerContours(src, op);
        for (int i : ids) { placed.push_back(part.place(src.contours[i])); boxes.push_back(placed.back().box()); }
        depth = nestingDepth(placed, &group);
    }
    double clearance(Pt p, double limit) const {
        double d = 1e300; Box b; b.add(p); b = b.grown(limit);
        for (size_t i = 0; i < placed.size(); i++) if (boxes[i].hits(b)) d = std::min(d, placed[i].nearest(p));
        return d;
    }
    // side: +1 when waste lies to the left of travel, -1 to the right.
    static std::vector<Seg> lead(int type, double size, Pt at, Pt t, int side, bool in) {
        Pt n = leftOf(t) * side;
        if (size <= 1e-6) return {};
        if (type == LEAD_PERPENDICULAR) return {in ? Seg::line(at + n * size, at) : Seg::line(at, at + n * size)};
        if (type == LEAD_TANGENT) return {in ? Seg::line(at - t * size, at) : Seg::line(at, at + t * size)};
        if (type == LEAD_ARC) {
            double r = size * kArcLead; Pt c = at + n * r;
            return {in ? Seg::arcOf(c - t * r, at, c, side * PI / 2) : Seg::arcOf(at, c + t * r, c, side * PI / 2)};
        }
        return {};
    }
    bool fits(const std::vector<Seg>& l, bool in) const {
        if (l.empty() || method == NO_OFFSET) return true;
        double half = kerf / 2, need = half - std::max(1e-3, half * 0.01), pierce = half * (in ? std::max(1.0, set.pierceClearance) : 1.0);
        Pt far = in ? l.front().a : l.back().b;
        if (clearance(far, pierce) < pierce - std::max(1e-3, half * 0.01)) return false;
        for (auto& s : l) for (int k = 1; k < 8; k++) if (clearance(s.at(k / 8.0), half) < need) return false;
        return true;
    }
    std::vector<Seg> fitted(int type, double size, Pt at, Pt t, int side, bool in, bool* full = nullptr) const {
        if (full) *full = true;
        for (int k = 0; k < 12; k++) { auto l = lead(type, size, at, t, side, in); if (fits(l, in)) return l; size *= kShrink; if (full) *full = false; }
        return {};
    }

    bool make(int k, const StartPoint* sp, int spIdx, Cut& cut, bool* leadFull = nullptr) const {
        const Contour& c0 = placed[k]; bool closed = c0.closed();
        cut.part = partIdx; cut.op = opIdx; cut.contour = ids[k]; cut.start = spIdx; cut.closed = closed; cut.kerf = kerf; cut.depth = depth[k]; cut.group = group[k]; cut.order = sp ? sp->order : 0;
        cut.snippet = sp && !sp->useOpLeads && sp->snippet >= 0 ? sp->snippet : op.p.integer("CodeSnip", -1);
        if (c0.isPoint()) return false;
        bool revOp = !op.p.flag("Reverse cut direction", true), revSp = sp && sp->reverseDir;
        Contour c = c0; int side; double off = 0;
        if (closed) {
            // Alternate contours are holes, so the kept material swaps sides with each level.
            // Without an offset SheetCam cuts closed shapes counter-clockwise.
            bool outside = method != NO_OFFSET && (method == INSIDE_OFFSET) == (depth[k] % 2 == 1);
            // Plasma cuts square on the right of travel: outsides run clockwise, holes counter-clockwise.
            bool wantCcw = !outside; if (revOp != revSp) wantCcw = !wantCcw;
            if ((c.area() > 0) != wantCcw) c = c.reversed();
            bool leftIsOutside = !wantCcw; side = leftIsOutside == outside ? 1 : -1;
            if (method != NO_OFFSET) off = side * kerf / 2; else if (sp && sp->reverseSide) side = -side;
        } else {
            if (op.p.flag("Reverse open paths") != revSp) c = c.reversed();
            side = -1; if (sp && sp->reverseSide) side = 1;
            if (op.p.flag("Offset open paths") && method != NO_OFFSET) off = side * kerf / 2;
            // An open path is cut from whichever end the start point sits on.
            if (sp && !revSp && dist(part.place(sp->pos), c.segs.back().b) < dist(part.place(sp->pos), c.segs.front().a)) c = c.reversed();
        }
        int si = 0; double st = 0;
        Pt want = sp ? part.place(sp->pos) : c.segs[0].a;
        c.nearest(want, &si, &st);
        if (st > 1 - 1e-6 || dist(c.segs[si].at(st), c.segs[si].b) < 1e-4) { si = (si + 1) % (int)c.segs.size(); st = 0; }
        else if (dist(c.segs[si].at(st), c.segs[si].a) < 1e-4) st = 0;

        std::vector<Contour> os = offset(c, off);
        if (os.empty()) return false;
        std::vector<Seg> segs;
        if (closed) {
            Pt q = c.segs[si].at(st) + leftOf(c.segs[si].tangent(st)) * off;
            int bo = -1, bi = 0; double bt = 0, bd = 1e300;
            for (int pass = 0; pass < 2 && bo < 0; pass++)
                for (size_t o = 0; o < os.size(); o++) for (size_t i = 0; i < os[o].segs.size(); i++) {
                    const Seg& g = os[o].segs[i]; if (!pass && g.src != si) continue;
                    double t, d = g.nearest(q, &t); if (d < bd - 1e-9) { bd = d; bo = (int)o; bi = (int)i; bt = t; }
                }
            Contour r = os[bo];
            if (bt * r.segs[bi].length() < 1e-4) bt = 0;
            if ((1 - bt) * r.segs[bi].length() < 1e-4) bt = 1;
            // Merged arcs may straddle the start corner; begin exactly on the source segment.
            r = startAt(r, bi, bt);
            // Starting on an outside corner makes the final rolling arc pointless.
            if (st == 0 && r.segs.size() > 1 && r.segs.back().src == -1 && r.segs.back().arc && dist(r.segs.back().c, c.segs[si].a) < 1e-4) r.segs.pop_back();
            segs = r.segs; mergeSegs(segs, false);
            for (size_t o = 0; o < os.size(); o++) if ((int)o != bo) extraLoops.push_back(os[o]);
        } else segs = os[0].segs;
        if (op.p.integer("Loop corners") && closed) loopCorners(segs, side);

        Pt a = segs.front().a, b = segs.back().b, ta = segs.front().tangent(0), tb = segs.back().tangent(1);
        bool own = sp && !sp->useOpLeads;
        int ti = own ? sp->leadInType : op.p.integer("Lead in type"), to = own ? sp->leadOutType : op.p.integer("Lead out type");
        double li = own ? sp->leadIn : op.p.num("Lead in"), lo = own ? sp->leadOut : op.p.num("Lead out");
        if (!closed && !op.p.flag("Leadins on open paths")) ti = to = LEAD_NONE;
        if (closed && (ti == LEAD_PERPENDICULAR || ti == LEAD_ARC) && li > 0 && segs.size() > 1) {
            // At a corner that points away from the waste a lead would run back along the previous
            // edge, so SheetCam starts half a lead length before the corner instead.
            if (std::atan2(cross(tb, ta), dot(tb, ta)) * side > 0.05) {
                Seg last = segs.back(); double L = last.length(), t = 1 - std::min(li / 2, L * 0.9) / L;
                segs.back() = last.sub(0, t); segs.insert(segs.begin(), last.sub(t, 1));
                a = segs.front().a; b = segs.back().b; ta = segs.front().tangent(0); tb = segs.back().tangent(1);
            }
        }
        auto push = [&](const Seg& s, Role r) { if (s.length() > 1e-6) { PathSeg p; p.seg = s; p.feed = feed; p.role = r; cut.path.push_back(p); } };
        bool f1 = true, f2 = true;
        for (auto& s : fitted(ti, li, a, ta, side, true, &f1)) push(s, R_LEADIN);
        for (auto& s : segs) push(s, R_CUT);
        double over = op.p.num("Overcut");
        if (closed && over > 0 && !(sp && sp->noOvercut)) {
            for (auto& s : segs) { double L = s.length(); if (L < 1e-9) continue; push(over < L ? s.sub(0, over / L) : s, R_OVERCUT); if ((over -= L) <= 0) break; }
            b = cut.path.back().seg.b; tb = cut.path.back().seg.tangent(1);
        }
        for (auto& s : fitted(to, lo, b, tb, side, false, &f2)) push(s, R_LEADOUT);
        if (leadFull) *leadFull = f1 && f2;
        applyRules(cut, side);
        return !cut.path.empty();
    }
    mutable std::vector<Contour> extraLoops;

    // Replaces rolling arcs at sharp outside corners with a loop through the waste.
    void loopCorners(std::vector<Seg>& segs, int side) const {
        double thr = op.p.num("Angle threshold", 0.9), size = std::max(0.1, op.p.num("Loop size", 1)) * std::max(kerf, 0.1) * 2;
        int kind = op.p.integer("Loop corners"); std::vector<Seg> r;
        for (size_t i = 0; i < segs.size(); i++) {
            const Seg& s = segs[i];
            bool corner = s.arc && s.src == -1 && std::fabs(s.sweep) > thr && i > 0 && i + 1 < segs.size();
            if (!corner) { r.push_back(s); continue; }
            Pt t1 = s.tangent(0), t2 = s.tangent(1); double turn = std::fabs(s.sweep), ext = s.radius() * std::tan(std::min(turn, PI * 0.9) / 2);
            Pt x = s.a + t1 * ext;       // where the two edges would meet
            Pt o1 = x + t1 * size, o2 = x - t2 * size; std::vector<Seg> l{Seg::line(s.a, o1)};
            if (kind == 2 && turn < PI * 0.95) {
                // A circle tangent to both extensions, the long way round.
                double rad = size * std::tan((PI - turn) / 2); Pt c = o1 + leftOf(t1) * side * rad;
                l.push_back(Seg::arcOf(o1, o2, c, side * (2 * PI - (PI - (PI - turn)))));
                if (dist(c + rot(o1 - c, l.back().sweep), o2) > 1e-3) l.back() = Seg::line(o1, o2);
            } else l.push_back(Seg::line(o1, o2));
            l.push_back(Seg::line(o2, s.b));
            bool ok = true;
            for (auto& g : l) for (int k = 0; k <= 8 && ok; k++) if (clearance(g.at(k / 8.0), kerf / 2) < kerf / 2 - 1e-2) ok = false;
            if (ok) r.insert(r.end(), l.begin(), l.end()); else r.push_back(s);
        }
        segs = r;
    }

    struct Zone { double a, b, feed; int sc, ec; };
    void applyRules(Cut& cut, int side) const {
        const RuleSet* rs = nullptr; std::string n = op.p.str("Path rules");
        for (auto& r : job.ruleSets) if (!n.empty() && r.name == n) rs = &r;
        if (job.globalRule >= 0 && job.globalRule < (int)job.ruleSets.size()) rs = &job.ruleSets[job.globalRule];
        if (!rs || cut.path.empty()) return;
        std::vector<double> at{0}; double cutA = -1, cutB = 0;
        for (auto& p : cut.path) { double s = at.back(), e = s + p.seg.length(); if (p.role == R_CUT || p.role == R_OVERCUT) { if (cutA < 0) cutA = s; cutB = e; } at.push_back(e); }
        double L = at.back(); if (cutA < 0) cutA = 0;
        std::vector<Zone> z; const Contour& c = placed[std::find(ids.begin(), ids.end(), cut.contour) - ids.begin()];
        for (auto& r : rs->rules) {
            if (!r.enabled()) continue;
            std::string k = r.cls(); double f = r.p.num("Feed rate", 1), d = r.p.num("Distance"), small = r.p.num("Smaller than"); int sc = r.p.integer("Start code", -1), ec = r.p.integer("End code", -1);
            size_t before = z.size();
            auto add = [&](double a, double b) { a = std::max(0.0, a); b = std::min(L, b); if (b >= a) z.push_back({a, b, f, sc, ec}); };
            if (k == "PathRuleOnStart") add(0, d);
            else if (k == "PathRuleBeforeEnd") { double e = r.p.flag("Include leadout") ? L : cutB; add(e - d, e); }
            else if (k == "PathRuleLeadIn" || k == "PathRuleOnLeadIn") { if (cutA > 0) add(0, cutA); }
            else if (k == "PathRuleLeadOut" || k == "PathRuleOnLeadOut") { if (cutB < L) add(cutB, L); }
            else if (k == "PathRuleOnCircle") { double rad; if (c.isCircle(nullptr, &rad) && 2 * rad < small) add(0, L); }
            else if (k == "PathRuleOnShape") { Box b = c.box(); if (cut.closed && std::max(b.w(), b.h()) < small) add(0, L); }
            else if (k == "PathRuleOnArc") { for (size_t i = 0; i < cut.path.size(); i++) if (cut.path[i].role == R_CUT && cut.path[i].seg.arc && cut.path[i].seg.radius() < small) add(at[i], at[i + 1]); }
            else if (k == "PathRuleInsideCorner" || k == "PathRuleOutsideCorner" || k == "PathRuleCorner" || k == "PathRuleOnInsideCorner" || k == "PathRuleOnOutsideCorner" || k == "PathRuleOnCorner") {
                for (size_t i = 0; i < cut.path.size(); i++) {
                    auto& g = cut.path[i]; if (g.role != R_CUT) continue;
                    double turn, pos;
                    if (g.seg.arc && g.seg.src == -1) { turn = g.seg.sweep; pos = (at[i] + at[i + 1]) / 2; }
                    else if (i && cut.path[i - 1].role == R_CUT) { Pt a = cut.path[i - 1].seg.tangent(1), b = g.seg.tangent(0); turn = std::atan2(cross(a, b), dot(a, b)); pos = at[i]; }
                    else continue;
                    if (std::fabs(turn) < 0.35) continue;
                    bool outside = turn * side < 0;    // turning away from the waste side
                    if (k.find("Inside") != std::string::npos && outside) continue;
                    if (k.find("Outside") != std::string::npos && !outside) continue;
                    add(pos - d, pos + d);
                }
            }
            if (z.size() > before) cut.ruleNames.push_back(rs->name);
        }
        cut.ruleNames.erase(std::unique(cut.ruleNames.begin(), cut.ruleNames.end()), cut.ruleNames.end());
        if (z.empty()) return;
        std::vector<double> cuts; for (auto& q : z) { cuts.push_back(q.a); cuts.push_back(q.b); }
        std::sort(cuts.begin(), cuts.end());
        std::vector<PathSeg> out; std::vector<double> pos;
        for (size_t i = 0; i < cut.path.size(); i++) {
            double s = at[i], l = at[i + 1] - s, prev = 0;
            auto emit = [&](double t0, double t1) { if ((t1 - t0) * l < 1e-6) return; PathSeg p = cut.path[i]; p.seg = p.seg.sub(t0, t1); pos.push_back(s + t0 * l); out.push_back(p); };
            for (double x : cuts) { double t = (x - s) / l; if (t <= prev + 1e-9 || t >= 1 - 1e-9) continue; emit(prev, t); prev = t; }
            emit(prev, 1);
        }
        auto codeAt = [&](double x, int code) { if (code < 0) return; for (size_t i = 0; i < out.size(); i++) if (pos[i] >= x - 1e-6) { out[i].code.push_back(code); return; } cut.endCode.push_back(code); };
        for (auto& q : z) { codeAt(q.a, q.sc); codeAt(q.b, q.ec); }
        for (size_t i = 0; i < out.size(); i++) { double m = pos[i] + out[i].seg.length() / 2, f = 1; bool in = false; for (auto& q : z) if (m > q.a && m < q.b) { f = in ? std::min(f, q.feed) : q.feed; in = true; } if (in && f > 0) out[i].feed *= f; }
        cut.path = out;
    }
};

Pt startCorner(const Box& b, int pos) {
    switch (pos) { case 1: return {b.x2, b.y1}; case 2: return {b.x1, b.y2}; case 3: return {b.x2, b.y2}; case 4: return b.centre(); default: return {b.x1, b.y1}; }
}
// Travel cost with the H/V bias applied: 0 favours vertical moves, 1 horizontal ones.
struct Cost { double wx = 1, wy = 1; explicit Cost(double bias) { bias = std::clamp(bias, 0.0, 1.0); wx = 1 + 4 * std::max(0.0, 0.5 - bias); wy = 1 + 4 * std::max(0.0, bias - 0.5); }
    double operator()(Pt a, Pt b) const { return std::hypot((a.x - b.x) * wx, (a.y - b.y) * wy); } };

// Orders items by travel: nearest neighbour, then 2-opt. Returns positions into items.
std::vector<int> route(const std::vector<std::pair<Pt, Pt>>& items, Pt from, const Cost& cost, double spread) {
    int n = (int)items.size(); std::vector<int> r; std::vector<char> used(n, 0); Pt at = from;
    for (int k = 0; k < n; k++) {
        int best = -1; double bd = 1e300;
        for (int i = 0; i < n; i++) if (!used[i]) {
            double d = cost(at, items[i].first);
            if (spread > 0) for (int b = std::max(0, k - 6); b < k; b++) { double near = dist(items[r[b]].first, items[i].first); if (near < spread) d += (spread - near) * 20; }
            if (d < bd) { bd = d; best = i; }
        }
        used[best] = 1; r.push_back(best); at = items[best].second;
    }
    if (spread > 0 || n < 3 || n > 1500) return r;
    auto leg = [&](int i) { return cost(i < 0 ? from : items[r[i]].second, items[r[i + 1]].first); };
    for (int pass = 0; pass < 20; pass++) {
        bool better = false;
        for (int i = 0; i + 1 < n; i++) for (int j = i + 1; j < n; j++) {
            // Start and end of a closed cut nearly coincide, so reversal costs are symmetric enough.
            double was = leg(i - 1) + (j + 1 < n ? leg(j) : 0);
            double now = cost(i ? items[r[i - 1]].second : from, items[r[j]].first) + (j + 1 < n ? cost(items[r[i]].second, items[r[j + 1]].first) : 0);
            if (now < was - 1e-6) { std::reverse(r.begin() + i, r.begin() + j + 1); better = true; }
        }
        if (!better) break;
    }
    return r;
}
}  // namespace

void refreshStarts(Job& job, int pi, int oi, const PathSettings& set) {
    if (job.parts[pi].copyOf >= 0) return;
    Part& p = job.parts[pi]; Operation& o = p.ops[oi]; int id = o.id();
    if (o.type() != "JetOperation") return;
    auto ids = layerContours(p, o); std::map<int, int> have = matchStarts(p, ids, id, 0.5); std::vector<StartPoint> keep; int mx = -1; std::set<int> used;
    for (auto& h : have) used.insert(h.second);
    for (size_t k = 0; k < p.starts.size(); k++) { auto& s = p.starts[k]; if (s.opId != id) keep.push_back(s); else if (used.count((int)k)) { mx = std::max(mx, s.order); keep.push_back(s); } }
    bool added = false; p.starts = keep;
    Maker mk(job, pi, oi, set);
    for (size_t k = 0; k < ids.size(); k++) {
        int c = ids[k]; if (have.count(c) || p.contours[c].isPoint()) continue;
        const Contour& con = p.contours[c]; StartPoint s; s.opId = id; s.order = ++mx; s.pos = con.segs[0].a; s.leadIn = o.p.num("Lead in"); s.leadOut = o.p.num("Lead out"); s.leadInType = o.p.integer("Lead in type"); s.leadOutType = o.p.integer("Lead out type"); s.snippet = -1;
        if (con.closed()) {
            // Try the drawing's own start, then line middles and vertices until the leads fit.
            bool full = false; Cut t; mk.make((int)k, &s, 0, t, &full);
            for (int pass = 0; pass < 2 && !full; pass++) {
                std::vector<size_t> bySize(con.segs.size()); std::iota(bySize.begin(), bySize.end(), 0);
                std::sort(bySize.begin(), bySize.end(), [&](size_t a, size_t b) { return con.segs[a].length() > con.segs[b].length(); });
                for (size_t j = 0; j < std::min<size_t>(bySize.size(), 24) && !full; j++) { StartPoint q = s; q.pos = con.segs[bySize[j]].at(pass ? 0 : 0.5); Cut u; mk.make((int)k, &q, 0, u, &full); if (full) s = q; }
            }
        }
        p.starts.push_back(s); added = true;
    }
    if (added && o.p.flag("Optimisation", true)) optimiseOrder(job, pi, oi, set);
}

void optimiseOrder(Job& job, int pi, int oi, const PathSettings& set) {
    if (job.parts[pi].copyOf >= 0) return;
    Part& p = job.parts[pi]; const Operation& o = p.ops[oi]; if (o.type() != "JetOperation") return;
    OpPath path = operationPath(job, pi, oi, set); if (path.cuts.empty()) return;
    int rule = o.p.integer("Cutting rules"); if (o.p.flag("Minimise thermal distortion")) rule = MINIMISE_DISTORTION;
    Cost cost(o.p.num("Cut direction", 0.5)); double spread = rule == MINIMISE_DISTORTION ? std::max(1.0, o.p.num("Preferred distance", 50)) : 0;
    Pt at = startCorner(job.partBox(p), o.p.integer("Start position"));
    int mxDepth = 0; for (auto& c : path.cuts) mxDepth = std::max(mxDepth, c.depth);
    // Lower rank is cut first: open paths, then the innermost contours, then outsides.
    auto rank = [&](const Cut& c) { return rule == SHORTEST_PATH ? 0 : !c.closed ? 0 : 1 + mxDepth - c.depth; };
    std::vector<int> order;
    auto run = [&](std::vector<int> ids) {
        std::map<int, std::vector<int>> byRank; for (int i : ids) byRank[rank(path.cuts[i])].push_back(i);
        for (auto& b : byRank) {
            std::vector<std::pair<Pt, Pt>> it; for (int i : b.second) it.push_back({path.cuts[i].first(), path.cuts[i].last()});
            for (int k : route(it, at, cost, spread)) { order.push_back(b.second[k]); }
            at = path.cuts[order.back()].last();
        }
    };
    std::vector<int> all(path.cuts.size()); std::iota(all.begin(), all.end(), 0);
    if (rule == KEEP_PARTS_TOGETHER) {
        std::map<int, std::vector<int>> g; for (int i : all) g[path.cuts[i].group].push_back(i);
        std::vector<std::pair<Pt, Pt>> it; std::vector<std::vector<int>> gs;
        for (auto& x : g) { Box b; for (int i : x.second) { b.add(path.cuts[i].first()); } it.push_back({b.centre(), b.centre()}); gs.push_back(x.second); }
        for (int k : route(it, at, cost, 0)) run(gs[k]);
    } else run(all);
    for (size_t k = 0; k < order.size(); k++) { int s = path.cuts[order[k]].start; if (s >= 0) p.starts[s].order = (int)k; }
}

void refreshAll(Job& job, const PathSettings& s) {
    for (size_t i = 0; i < job.parts.size(); i++) if (job.parts[i].copyOf < 0) {
        Part& p = job.parts[i]; std::set<int> live; for (auto& o : p.ops) live.insert(o.id());
        p.starts.erase(std::remove_if(p.starts.begin(), p.starts.end(), [&](const StartPoint& q) { return !live.count(q.opId); }), p.starts.end());
        for (size_t k = 0; k < p.ops.size(); k++) refreshStarts(job, (int)i, (int)k, s);
    }
}

OpPath operationPath(const Job& job, int pi, int oi, const PathSettings& set, std::vector<std::string>* warn) {
    OpPath r; r.part = pi; r.op = oi; const Part& part = job.parts[pi]; const Part& src = job.source(part);
    if (oi < 0 || oi >= (int)src.ops.size()) return r;
    const Operation& o = src.ops[oi]; std::string ty = o.type();
    auto say = [&](const std::string& s) { if (warn) warn->push_back(part.name + ", " + o.name() + ": " + s); };
    if (ty == "DrillOperation") {
        double mn = o.p.num("Min hole size"), mx = o.p.num("Max hole size", 1e9);
        for (int i : layerContours(src, o)) {
            const Contour& c = src.contours[i]; Pt q; double rad;
            if (c.isPoint()) r.holes.push_back({pi, oi, part.place(c.segs[0].a), 0});
            else if (c.isCircle(&q, &rad) && 2 * rad >= mn - 1e-6 && 2 * rad <= mx + 1e-6) r.holes.push_back({pi, oi, part.place(q), 2 * rad});
        }
        if (r.holes.empty()) say("no points or circles on this layer are in its size range");
        std::vector<std::pair<Pt, Pt>> it; for (auto& h : r.holes) it.push_back({h.pos, h.pos});
        std::vector<Hole> s; for (int k : route(it, startCorner(job.partBox(part), o.p.integer("Start position")), Cost(o.p.num("Cut direction", 0.5)), 0)) s.push_back(r.holes[k]);
        r.holes = s; return r;
    }
    if (ty != "JetOperation") return r;
    Maker mk(job, pi, oi, set);
    if (!mk.tool) { say("the tool it uses does not exist"); return r; }
    std::map<int, int> startOf = matchStarts(src, mk.ids, o.id(), 1e300);
    int lost = 0;
    for (size_t k = 0; k < mk.ids.size(); k++) {
        if (src.contours[mk.ids[k]].isPoint()) continue;
        auto s = startOf.find(mk.ids[k]); Cut c; mk.extraLoops.clear();
        if (!mk.make((int)k, s == startOf.end() ? nullptr : &src.starts[s->second], s == startOf.end() ? -1 : s->second, c)) { lost++; continue; }
        if (s == startOf.end()) c.order = 1000000 + (int)k;
        auto loops = mk.extraLoops; r.cuts.push_back(c);
        // A narrow neck can split one contour into several cuts.
        for (auto& l : loops) { Cut e = c; e.start = -1; e.path.clear(); e.endCode.clear(); for (auto& g : l.segs) { PathSeg q; q.seg = g; q.feed = mk.feed; e.path.push_back(q); } r.cuts.push_back(e); }
    }
    if (lost) say(std::to_string(lost) + (lost == 1 ? " contour is" : " contours are") + " too small for the kerf and will not be cut");
    std::stable_sort(r.cuts.begin(), r.cuts.end(), [](const Cut& a, const Cut& b) { return a.order < b.order; });
    double chainMax = o.p.num("Max chain length");
    if (chainMax > 0) for (size_t i = 1; i < r.cuts.size(); i++) {
        Pt a = r.cuts[i - 1].last(), b = r.cuts[i].first(); double d = dist(a, b); if (d > chainMax) continue;
        bool ok = true; for (int k = 0; k <= 20 && ok; k++) if (mk.clearance(a + (b - a) * (k / 20.0), mk.kerf / 2) < mk.kerf / 2 - 1e-2 && mk.method != NO_OFFSET) ok = false;
        if (!ok) continue;
        r.cuts[i].chained = true;
        if (d > 1e-6) { PathSeg p; p.seg = Seg::line(a, b); p.feed = mk.feed; p.role = R_CHAIN; r.cuts[i].path.insert(r.cuts[i].path.begin(), p); }
    }
    // Holding tabs on a torch are gaps in the cut.
    double tabLen = o.p.num("Tab length"); std::vector<Pt> tabs; for (auto& t : src.tabs) if (t.opId == o.id()) tabs.push_back(part.place(t.pos));
    if (tabLen > 0 && !tabs.empty()) {
        std::vector<Cut> out;
        for (auto& c : r.cuts) {
            std::vector<double> at{0}; for (auto& p : c.path) at.push_back(at.back() + p.seg.length());
            std::vector<std::pair<double, double>> gaps;
            for (auto& t : tabs) { double bd = 1e300, pos = 0; for (size_t i = 0; i < c.path.size(); i++) if (c.path[i].role == R_CUT) { double tt, d = c.path[i].seg.nearest(t, &tt); if (d < bd) { bd = d; pos = at[i] + tt * c.path[i].seg.length(); } }
                double g = tabLen + c.kerf; if (bd < std::max(1.0, c.kerf)) gaps.push_back({std::max(0.0, pos - g / 2), std::min(at.back(), pos + g / 2)}); }
            if (gaps.empty()) { out.push_back(c); continue; }
            std::sort(gaps.begin(), gaps.end()); Cut cur = c; cur.path.clear(); auto end = cur.endCode; cur.endCode.clear();
            auto inGap = [&](double x) { for (auto& g : gaps) if (x > g.first && x < g.second) return true; return false; };
            for (size_t i = 0; i < c.path.size(); i++) {
                std::vector<double> ts{0, 1}; double l = at[i + 1] - at[i];
                for (auto& g : gaps) for (double x : {g.first, g.second}) if (x > at[i] + 1e-6 && x < at[i + 1] - 1e-6) ts.push_back((x - at[i]) / l);
                std::sort(ts.begin(), ts.end());
                for (size_t k = 1; k < ts.size(); k++) {
                    if (inGap(at[i] + (ts[k] + ts[k - 1]) / 2 * l)) { if (!cur.path.empty()) { out.push_back(cur); cur.path.clear(); cur.chained = false; } continue; }
                    PathSeg p = c.path[i]; p.seg = p.seg.sub(ts[k - 1], ts[k]); if (k > 1) p.code.clear(); cur.path.push_back(p);
                }
            }
            cur.endCode = end; if (!cur.path.empty()) out.push_back(cur);
        }
        r.cuts = out;
    }
    return r;
}

// Cuts the unused right-hand and upper parts of the sheet free as rectangles.
static OpPath remnants(const Job& job) {
    OpPath r; r.op = -1; const Props& p = job.cutoff; const Tool* t = job.tool(p.integer("Tool", 1)); Box m = job.material(), used; if (!t) return r;
    for (auto& q : job.parts) if (q.enabled) used.add(job.partBox(q));
    if (!used.valid()) return r;
    double grid = std::max(1.0, p.num("Grid size", 50)), over = p.num("Edge overlap", 5), feed = p.num("Feed rate", 1000), mnx = p.num("Minimum X size", 500), mny = p.num("Minimum Y size", 500), mxx = std::max(grid, p.num("Maximum X size", 4000)), mxy = std::max(grid, p.num("Maximum Y size", 4000));
    auto line = [&](Pt a, Pt b) { Cut c; c.op = -1; c.kerf = t->kerf(); PathSeg s; s.seg = Seg::line(a, b); s.feed = feed; c.path.push_back(s); r.cuts.push_back(c); };
    double x = m.x1 + std::ceil((used.x2 + t->kerf() - m.x1) / grid) * grid, y = m.y1 + std::ceil((used.y2 + t->kerf() - m.y1) / grid) * grid;
    bool cx = m.x2 - x >= mnx, cy = m.y2 - y >= mny; double right = cx ? x : m.x2;
    // Always finish over an edge, never start on one.
    if (cy) { line({right - (cx ? 0 : grid), y}, {m.x1 - over, y}); if (!cx) line({right - grid, y}, {m.x2 + over, y}); for (double k = m.x1 + mxx; right - k >= mnx; k += mxx) line({k, y}, {k, m.y2 + over}); }
    if (cx) { double mid = cy ? y : (m.y1 + m.y2) / 2; line({x, mid}, {x, m.y1 - over}); line({x, mid}, {x, m.y2 + over}); for (double k = m.y1 + mxy; m.y2 - k >= mny; k += mxy) line({x, k}, {m.x2 + over, k}); }
    return r;
}

Program buildProgram(const Job& job, const PathSettings& set, int only) {
    Program pr; std::vector<int> parts;
    for (size_t i = 0; i < job.parts.size(); i++) if (job.parts[i].enabled && (only < 0 || only == (int)i)) parts.push_back((int)i);
    int mode = job.misc.integer("Optimisation", PARTS_TOGETHER);
    if (parts.size() > 1 && mode != MANUAL_ORDER && mode != MANUAL_PARTS) {
        std::vector<std::pair<Pt, Pt>> it; for (int i : parts) { Pt c = job.partBox(job.parts[i]).valid() ? job.partBox(job.parts[i]).centre() : job.parts[i].pos; it.push_back({c, c}); }
        Box m = job.material(); std::vector<int> s; for (int k : route(it, {m.x1, m.y1}, Cost(job.misc.num("optBias", 0.5)), 0)) s.push_back(parts[k]);
        parts = s;
    }
    auto live = [&](int p, size_t o) { return job.source(job.parts[p]).ops[o].enabled(); };
    std::vector<std::pair<int, int>> seq;
    if (mode == MANUAL_ORDER || mode == MANUAL_PARTS) {
        std::set<std::pair<int, int>> done;
        for (int v : job.manualOrder) { int p = v / 1000, o = v % 1000; if (std::find(parts.begin(), parts.end(), p) != parts.end() && o < (int)job.source(job.parts[p]).ops.size() && done.insert({p, o}).second) seq.push_back({p, o}); }
        for (int p : parts) for (size_t o = 0; o < job.source(job.parts[p]).ops.size(); o++) if (!done.count({p, (int)o})) seq.push_back({p, (int)o});
    } else if (mode == MIN_TOOL_CHANGES) {
        std::map<int, size_t> next; int tool = -1; size_t left = 0; for (int p : parts) left += job.source(job.parts[p]).ops.size();
        while (left) {
            bool any = false;
            for (int p : parts) { auto& ops = job.source(job.parts[p]).ops; while (next[p] < ops.size()) { const Operation& o = ops[next[p]]; int t = o.p.count("Tool") ? o.p.integer("Tool") : tool; if (o.enabled() && t != tool && tool != -1) break; if (o.enabled()) tool = t; seq.push_back({p, (int)next[p]++}); left--; any = true; } }
            if (!any) tool = -1;
        }
    } else for (int p : parts) for (size_t o = 0; o < job.source(job.parts[p]).ops.size(); o++) seq.push_back({p, (int)o});
    for (auto& s : seq) if (live(s.first, s.second)) pr.ops.push_back(operationPath(job, s.first, s.second, set, &pr.warnings));
    if (only < 0 && job.cutoff.flag("Enabled")) { auto r = remnants(job); if (!r.cuts.empty()) pr.ops.push_back(r); }
    return pr;
}

double Program::cutLength() const { double l = 0; for (auto& o : ops) for (auto& c : o.cuts) l += c.length(); return l; }
int Program::pierces() const { int n = 0; for (auto& o : ops) { n += (int)o.holes.size(); for (auto& c : o.cuts) n += !c.chained; } return n; }
double Program::rapidLength() const {
    double l = 0; Pt at{0, 0};
    for (auto& o : ops) { for (auto& c : o.cuts) { if (!c.chained) l += dist(at, c.first()); at = c.last(); } for (auto& h : o.holes) { l += dist(at, h.pos); at = h.pos; } }
    return l;
}
double Program::seconds(const Job& j) const {
    double t = 0, rapid = std::max(1.0, j.table.num("RapidSpeed", 2000));
    for (auto& o : ops) {
        const Tool* tool = nullptr;
        if (o.op >= 0) tool = j.tool(j.source(j.parts[o.part]).ops[o.op].p.integer("Tool")); else tool = j.tool(j.cutoff.integer("Tool"));
        double per = tool ? tool->p.num("Pierce delay") + tool->p.num("Start delay") + tool->p.num("Preheat time") + tool->p.num("Pause at end of cut") : 0;
        for (auto& c : o.cuts) { if (!c.chained) t += per; for (auto& p : c.path) if (p.feed > 0) t += p.seg.length() / p.feed * 60; }
        t += per * o.holes.size();
    }
    return t + rapidLength() / rapid * 60;
}

}  // namespace kc
