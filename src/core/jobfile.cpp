// Reading and writing SheetCam job (.job) and tool set (.tools) files.
//
// A job is an INI section followed by "[BinaryDataStart]" and a run of records:
//   uint16 tag, uint16 type (low byte only, the high byte is noise), uint16 length, data
// Each part contributes: 0x25 origin, then per contour 3 (layer), entities (4..0xA, 2) and 1,
// then per start point 0x12..0x1C, and finally 0xB.
#include <algorithm>
#include <cstring>

#include "model.h"

namespace kc {

static const char* kBin = "[BinaryDataStart]";

namespace {
enum : unsigned short { T_END_CONTOUR = 1, T_END_ENT = 2, T_LAYER = 3, T_ENT = 4, T_A = 5, T_B = 6, T_C = 7, T_SWEEP = 8, T_ANGLE = 9, T_RADIUS = 10, T_END_PART = 11,
    T_LEADIN = 0x12, T_LEADOUT = 0x13, T_INTYPE = 0x14, T_OUTTYPE = 0x15, T_SNIP = 0x16, T_USEOP = 0x17, T_SX = 0x18, T_SY = 0x19, T_ORDER = 0x1a, T_OPINDEX = 0x1b, T_OPID = 0x1c, T_REVDIR = 0x23, T_REVSIDE = 0x24, T_ORIGIN = 0x25 };
enum : unsigned short { K_NONE = 0, K_STR = 1, K_INT = 2, K_DBL = 3, K_BOOL = 4, K_PT = 5 };

template <class T> T get(const std::string& d) { T v{}; if (d.size() >= sizeof v) std::memcpy(&v, d.data(), sizeof v); return v; }

struct BinPart { bool hasOrigin = false; Pt origin; std::vector<Contour> contours; std::vector<StartPoint> starts; };

bool sane(Pt p) { return std::fabs(p.x) < 1e7 && std::fabs(p.y) < 1e7; }

bool readBin(const char* p, size_t n, std::vector<BinPart>& parts, std::string& err) {
    BinPart cur; Contour con; Seg seg; int ent = 0; bool inCon = false, started = false; StartPoint sp; bool inSp = false;
    size_t i = 0;
    while (i + 6 <= n) {
        unsigned short h[3]; std::memcpy(h, p + i, 6);
        if (i + 6 + h[2] > n) { err = "The drawing data at the end of the job file is cut short."; return false; }
        std::string d(p + i + 6, h[2]); i += 6 + h[2]; started = true;
        auto pt = [&] { Pt q; if (d.size() >= 16) { std::memcpy(&q.x, d.data(), 8); std::memcpy(&q.y, d.data() + 8, 8); } return q; };
        if (inSp && (h[0] == T_LEADIN || h[0] == T_END_PART)) { cur.starts.push_back(sp); inSp = false; }
        switch (h[0]) {
        case T_ORIGIN: cur.origin = pt(); cur.hasOrigin = true; break;
        case T_LAYER: con = Contour(); con.layer = d.c_str(); inCon = true; break;
        case T_ENT: ent = get<int>(d); seg = Seg(); break;
        case T_A: seg.a = pt(); break;
        case T_B: seg.b = pt(); break;
        case T_C: seg.c = pt(); break;
        case T_SWEEP: seg.sweep = -get<double>(d); break;
        case T_END_ENT:
            if (!sane(seg.a)) { err = "The job file contains impossible coordinates."; return false; }
            if (ent == 2 && sane(seg.b) && sane(seg.c)) seg.arc = true;
            else { seg.sweep = 0; seg.c = {}; if (ent != 1 || !sane(seg.b)) seg.b = seg.a; }
            con.segs.push_back(seg); break;
        case T_END_CONTOUR: if (inCon && !con.segs.empty()) cur.contours.push_back(con); inCon = false; break;
        case T_LEADIN: sp = StartPoint(); inSp = true; sp.leadIn = get<double>(d); break;
        case T_LEADOUT: sp.leadOut = get<double>(d); break;
        case T_INTYPE: sp.leadInType = get<int>(d); break;
        case T_OUTTYPE: sp.leadOutType = get<int>(d); break;
        case T_SNIP: sp.snippet = get<int>(d); break;
        case T_USEOP: sp.useOpLeads = !d.empty() && d[0]; break;
        case T_SX: sp.pos.x = get<double>(d); break;
        case T_SY: sp.pos.y = get<double>(d); break;
        case T_ORDER: sp.order = get<int>(d); break;
        case T_REVDIR: sp.reverseDir = !d.empty() && d[0]; break;
        case T_REVSIDE: sp.reverseSide = !d.empty() && d[0]; break;
        case T_OPINDEX: break;
        case T_OPID: sp.opId = get<int>(d); break;
        case T_ANGLE: case T_RADIUS: break;
        case T_END_PART: parts.push_back(std::move(cur)); cur = BinPart(); started = false; break;
        default: if (inSp) sp.extra.push_back({h[0], h[1], d}); break;
        }
    }
    if (started) { if (inSp) cur.starts.push_back(sp); parts.push_back(std::move(cur)); }
    return true;
}

struct BinOut {
    std::string o;
    void rec(unsigned short tag, unsigned short type, const void* d, size_t n) { unsigned short h[3] = {tag, type, (unsigned short)n}; o.append((const char*)h, 6); o.append((const char*)d, n); }
    void none(unsigned short t) { rec(t, K_NONE, "", 0); }
    void i(unsigned short t, int v) { rec(t, K_INT, &v, 4); }
    void d(unsigned short t, double v) { rec(t, K_DBL, &v, 8); }
    void b(unsigned short t, bool v) { char c = v; rec(t, K_BOOL, &c, 1); }
    void p(unsigned short t, Pt v) { double x[2] = {v.x, v.y}; rec(t, K_PT, x, 16); }
    void s(unsigned short t, const std::string& v) { rec(t, K_STR, v.c_str(), v.size() + 1); }
};
}  // namespace

static std::vector<int> numbered(const Ini& ini, const std::string& prefix) {
    std::vector<int> r;
    for (auto& s : ini) {
        if (s.first.size() <= prefix.size() || lower(s.first.substr(0, prefix.size())) != lower(prefix)) continue;
        std::string n = s.first.substr(prefix.size());
        if (n.size() < 9 && n.find_first_not_of("0123456789") == std::string::npos) r.push_back(std::stoi(n));
    }
    std::sort(r.begin(), r.end());
    return r;
}
static void readTools(const Ini& ini, std::vector<Tool>& tools) {
    for (int i : numbered(ini, "Tool")) {
        std::string s = "Tool" + std::to_string(i); Tool t; t.p = ini.at(s);
        auto c = ini.find(s + "/Custom"); if (c != ini.end()) t.custom = c->second;
        if (t.p.count("Type")) tools.push_back(t);
    }
}
static void readRules(const Ini& ini, Job& job) {
    auto g = ini.find("pathRules"); if (g != ini.end()) job.globalRule = g->second.integer("GlobalRule", -1);
    for (int i : numbered(ini, "pathRules/Set")) {
        std::string s = "pathRules/Set" + std::to_string(i); RuleSet r; r.name = ini.at(s).str("name");
        for (int k : numbered(ini, s + "/Rule")) r.rules.push_back({ini.at(s + "/Rule" + std::to_string(k))});
        job.ruleSets.push_back(r);
    }
}
static void writeToolsTo(Ini& ini, const Job& job) {
    int n = 0;
    for (auto& t : job.tools) { std::string s = "Tool" + std::to_string(n++); ini[s] = t.p; ini[s + "/Custom"] = t.custom; }
    ini["pathRules"].set("GlobalRule", job.globalRule);
    n = 0;
    for (auto& r : job.ruleSets) { std::string s = "pathRules/Set" + std::to_string(n++); ini[s].set("name", r.name); int k = 0; for (auto& x : r.rules) ini[s + "/Rule" + std::to_string(k++)] = x.p; }
}

bool parseJob(const std::string& data, Job& out, std::string& err) {
    size_t b = data.find(kBin);
    std::string text = data.substr(0, b);
    if (!validUtf8(text)) text = cp1252ToUtf8(text);
    Ini ini = parseIni(text, false);
    if (!ini.count("Misc") || (!ini.count("Work") && !ini.count("Table"))) { err = "This does not look like a SheetCam or KerfCAM job file."; return false; }
    Job job; job.parts.clear();
    auto take = [&](const char* s, Props& p) { auto i = ini.find(s); if (i != ini.end()) for (auto& kv : i->second) p[kv.first] = kv.second; };
    take("Misc", job.misc); take("Table", job.table); take("Work", job.work); take("ToolChange", job.toolChange); take("Work/keepout", job.keepout);
    if (ini.count("Cutoff")) job.cutoff = ini["Cutoff"];
    take("Cutoff/Custom", job.cutoffCustom);
    readTools(ini, job.tools); readRules(ini, job);
    for (auto& s : ini) if (s.first.rfind("Variables/", 0) == 0) {
        Variable v; v.name = s.first.substr(10); v.units = s.second.integer("Units");
        for (auto& kv : s.second) if (lower(kv.first) != "units") v.expr = kv.second;
        job.variables.push_back(v);
    }
    if (ini.count("OpOrder")) for (auto& kv : ini["OpOrder"]) { double v; if (parseDouble(kv.second, v)) job.manualOrder.push_back((int)v); }
    std::vector<BinPart> bin;
    if (b != std::string::npos && !readBin(data.data() + b + std::strlen(kBin), data.size() - b - std::strlen(kBin), bin, err)) return false;
    size_t bi = 0; auto idx = numbered(ini, "Part ");
    size_t own = 0; for (int i : idx) if (ini["Part " + std::to_string(i)].integer("copyOf", -1) < 0) own++;
    bool perPart = bin.size() == idx.size() && own != idx.size();
    for (int i : idx) {
        std::string s = "Part " + std::to_string(i); Props& p = ini[s]; Part q;
        q.name = p.str("name"); q.drawingFile = p.str("DrawingFile"); q.enabled = p.flag("enabled", true); q.locked = p.flag("Locked");
        q.mirrorX = p.flag("HRef"); q.mirrorY = p.flag("VRef"); q.angle = p.num("Angle"); q.pos = {p.num("XPos"), p.num("YPos")}; q.copyOf = p.integer("copyOf", -1);
        q.extra = p;
        for (auto k : {"name", "DrawingFile", "enabled", "Locked", "HRef", "VRef", "Angle", "XPos", "YPos", "copyOf"}) q.extra.erase(k);
        for (int k : numbered(ini, s + "/Operation")) {
            std::string os = s + "/Operation" + std::to_string(k); Operation o; o.p = ini[os];
            if (ini.count(os + "/Custom")) o.custom = ini[os + "/Custom"];
            q.ops.push_back(o);
        }
        auto tb = ini.find(s + "/KerfCAM tabs");
        if (tb != ini.end()) for (auto& kv : tb->second) { auto f = split(kv.second, ' '); Tab t; double v; if (f.size() == 3 && parseDouble(f[0], v)) { t.opId = (int)v; if (parseDouble(f[1], t.pos.x) && parseDouble(f[2], t.pos.y)) q.tabs.push_back(t); } }
        if ((q.copyOf < 0 || perPart) && bi < bin.size()) {
            BinPart& x = bin[bi++];
            if (q.copyOf < 0) { q.contours = std::move(x.contours); q.starts = std::move(x.starts); if (x.hasOrigin) q.drawingOrigin = x.origin; }
        }
        if (q.copyOf >= (int)idx.size() || q.copyOf == i) q.copyOf = -1;
        job.parts.push_back(std::move(q));
    }
    out = std::move(job);
    return true;
}

bool loadJob(const std::string& path, Job& job, std::string& err) {
    std::string d; if (!readFile(path, d)) { err = "Cannot open " + path; return false; }
    if (!parseJob(d, job, err)) return false;
    job.path = path; return true;
}

std::string serialiseJob(const Job& job) {
    Ini ini;
    ini["Misc"] = job.misc; ini["Misc"].set("Count", (int)job.parts.size());
    ini["Table"] = job.table; ini["Work"] = job.work; ini["Work/keepout"] = job.keepout; ini["ToolChange"] = job.toolChange; ini["Cutoff"] = job.cutoff; ini["Cutoff/Custom"] = job.cutoffCustom;
    ini["OpOrder"]; { int n = 0; for (int v : job.manualOrder) { char k[16]; std::snprintf(k, sizeof k, "%05d", n++); ini["OpOrder"].set(k, v); } }
    ini["Variables"];
    for (auto& v : job.variables) { Props& p = ini["Variables/" + v.name]; p.set("Units", v.units); p.set(v.name, v.expr); }
    writeToolsTo(ini, job);
    BinOut bo;
    for (size_t i = 0; i < job.parts.size(); i++) {
        const Part& q = job.parts[i]; std::string s = "Part " + std::to_string(i); Props p = q.extra;
        p.set("name", q.name); p.set("DrawingFile", q.drawingFile); p.set("enabled", q.enabled); p.set("Locked", q.locked); p.set("HRef", q.mirrorX); p.set("VRef", q.mirrorY);
        p.set("Angle", q.angle); p.set("XPos", q.pos.x); p.set("YPos", q.pos.y); p.set("copyOf", q.copyOf);
        ini[s] = p; ini[s + "/GroupSources"];
        for (size_t k = 0; k < q.ops.size(); k++) { std::string os = s + "/Operation" + std::to_string(k); ini[os] = q.ops[k].p; ini[os + "/Custom"] = q.ops[k].custom; }
        if (!q.tabs.empty()) { int n = 0; for (auto& t : q.tabs) ini[s + "/KerfCAM tabs"].set(std::to_string(n++), std::to_string(t.opId) + " " + fmtNum(t.pos.x) + " " + fmtNum(t.pos.y)); }
        if (q.copyOf >= 0) continue;
        bo.p(T_ORIGIN, q.drawingOrigin);
        for (auto& c : q.contours) {
            bo.s(T_LAYER, c.layer);
            for (auto& g : c.segs) {
                bo.i(T_ENT, g.arc ? 2 : 1); bo.p(T_A, g.a); bo.p(T_B, g.b); bo.p(T_C, g.c);
                // Headings are measured clockwise from +Y.
                if (g.arc) { bo.d(T_SWEEP, -g.sweep); bo.d(T_ANGLE, std::atan2(g.a.x - g.c.x, g.a.y - g.c.y)); bo.d(T_RADIUS, g.radius()); }
                else { bo.d(T_SWEEP, std::atan2(g.b.x - g.a.x, g.b.y - g.a.y)); bo.d(T_ANGLE, 0); bo.d(T_RADIUS, 0); }
                bo.none(T_END_ENT);
            }
            bo.none(T_END_CONTOUR);
        }
        for (auto& sp : q.starts) {
            int index = 0; for (size_t k = 0; k < q.ops.size(); k++) if (q.ops[k].id() == sp.opId) index = (int)k;
            bo.d(T_LEADIN, sp.leadIn); bo.d(T_LEADOUT, sp.leadOut); bo.i(T_INTYPE, sp.leadInType); bo.i(T_OUTTYPE, sp.leadOutType); bo.i(T_SNIP, sp.snippet); bo.b(T_USEOP, sp.useOpLeads);
            bo.d(T_SX, sp.pos.x); bo.d(T_SY, sp.pos.y); bo.i(T_ORDER, sp.order); bo.b(T_REVDIR, sp.reverseDir); bo.b(T_REVSIDE, sp.reverseSide); bo.i(T_OPINDEX, index); bo.i(T_OPID, sp.opId);
            for (auto& r : sp.extra) bo.rec(r.tag, r.type, r.data.data(), r.data.size());
        }
        bo.none(T_END_PART);
    }
    return writeIni(ini, false) + kBin + bo.o;
}
bool saveJob(const std::string& path, const Job& job, std::string& err) {
    if (writeFile(path, serialiseJob(job))) return true;
    err = "Cannot write " + path; return false;
}

bool loadTools(const std::string& path, Job& into, bool replace, std::string& err) {
    std::string d; if (!readFile(path, d)) { err = "Cannot open " + path; return false; }
    if (!validUtf8(d)) d = cp1252ToUtf8(d);
    if (d.compare(0, 2, "PK") == 0) { err = "This tool file is not a SheetCam tool set (it looks like a Fusion 360 library)."; return false; }
    Job t; readTools(parseIni(d, true), t.tools); readRules(parseIni(d, true), t);
    if (t.tools.empty() && t.ruleSets.empty()) { err = "No tools were found in " + path; return false; }
    if (replace) { into.tools = t.tools; into.ruleSets = t.ruleSets; into.globalRule = t.globalRule; return true; }
    std::map<int, int> snip;
    for (auto& x : t.tools) if (into.tool(x.number())) { int n = into.nextToolNumber(x.isSnippet()); snip[x.number()] = n; x.p.set("Tool number", n); into.tools.push_back(x); } else into.tools.push_back(x);
    for (auto& r : t.ruleSets) { for (auto& u : r.rules) for (auto k : {"Start code", "End code"}) { auto f = snip.find(u.p.integer(k, -1)); if (f != snip.end()) u.p.set(k, f->second); } into.ruleSets.push_back(r); }
    return true;
}
bool saveTools(const std::string& path, const Job& job, std::string& err) {
    Ini ini; writeToolsTo(ini, job);
    for (auto i = ini.begin(); i != ini.end();) if (i->second.empty()) i = ini.erase(i); else ++i;
    if (writeFile(path, writeIni(ini, true))) return true;
    err = "Cannot write " + path; return false;
}

}  // namespace kc
