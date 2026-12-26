extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}
#include "post.h"

#include <algorithm>
#include <ctime>

namespace kc {

// SheetCam gives posts an absurdly large number for "not known yet"; posts test for > 1e17.
static const double UNKNOWN = 1e18;
enum { ARC_SEGMENTS = 1 };

std::string formatNumber(double v, const std::string& pic) {
    size_t dot = pic.find('.'); std::string ip = pic.substr(0, dot), fp = dot == std::string::npos ? "" : pic.substr(dot + 1);
    int mn = (int)std::count(fp.begin(), fp.end(), '0'), mx = mn + (int)std::count(fp.begin(), fp.end(), '#'), pad = (int)std::count(ip.begin(), ip.end(), '0');
    char b[400]; std::snprintf(b, sizeof b, "%.*f", std::min(mx, 15), v); std::string s = b;
    for (auto& c : s) if (c == ',') c = '.';
    bool neg = s[0] == '-'; if (neg) s.erase(0, 1);
    size_t p = s.find('.');
    if (p != std::string::npos) { while ((int)(s.size() - p - 1) > mn && s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); }
    p = s.find('.'); int digits = (int)(p == std::string::npos ? s.size() : p);
    if (digits < pad) s.insert(0, pad - digits, '0');
    if (pad == 0 && s[0] == '0' && s.size() > 1 && s[1] == '.') s.erase(0, 1);
    if (!ip.empty() && ip[0] == '+' && !neg) s = "+" + s;
    return neg ? "-" + s : s;
}

namespace {
struct Runner {
    lua_State* L = nullptr; const PostOptions& o; PostInfo info; ScContext sc; Job jobCopy;
    std::string out, line; bool inNewLine = false;
    std::string modalText; std::map<std::string, std::string> modal;
    std::string from = "", to = "";      // comment characters and their replacements
    std::vector<std::string> warnings; int options = 0;
    double cx = UNKNOWN, cy = UNKNOWN, cz = UNKNOWN; bool penDown = false; double lastFeed = -1;
    int arcBusy = 0;

    explicit Runner(const PostOptions& op) : o(op) {
        L = luaL_newstate(); luaL_openlibs(L);
        sc.programDir = o.programDir;
        installSc(L, &sc);
        static const luaL_Reg f[] = {{"Text", s_text}, {"Eol", s_eol}, {"Number", s_number}, {"ModalText", s_modalText}, {"ModalNumber", s_modalNumber}, {"NonModalNumber", s_nonModalNumber},
            {"CancelModalNumbers", s_cancelNumbers}, {"CancelModalText", s_cancelText}, {"SetCommentChars", s_comment}, {"DefineVariable", s_defVar}, {"DefineCustomToolParam", s_defTool},
            {"ForceExtension", s_ext}, {"SetOptions", s_options}, {"ArcAsMoves", s_arcMoves}, {"Error", s_error}, {"Warning", s_warning}, {nullptr, nullptr}};
        lua_newtable(L);
        for (const luaL_Reg* r = f; r->name; r++) { lua_pushlightuserdata(L, this); lua_pushcclosure(L, r->func, 1); lua_setfield(L, -2, r->name); }
        lua_pushnumber(L, ARC_SEGMENTS); lua_setfield(L, -2, "ARC_SEGMENTS");
        lua_setglobal(L, "post");
        std::string e;
        runLua(L, "setmetatable(post, {__index = function(t, k) error('this post uses post.' .. tostring(k) .. ', which KerfCAM does not provide yet', 2) end})", "post", e);
        if (o.extend) o.extend(L);
        double sc = o.inches ? 1 / 25.4 : 1;
        num("metric", 1); num("inch", 1 / 25.4); num("scale", sc);
        num("endX", UNKNOWN); num("endY", UNKNOWN); num("endZ", UNKNOWN); num("endA", UNKNOWN); num("currentX", UNKNOWN); num("currentY", UNKNOWN); num("currentZ", UNKNOWN); num("currentA", UNKNOWN);
        num("lineNumber", 10); num("toolOffset", 0); num("toolLength", 0); num("spindleSpeed", 0); num("spindleDir", 0); num("retract", 0); num("preheat", 0); num("endDelay", 0); num("pierceDelay", 0); num("drillPeck", 1e17); num("drillRetract", 0); num("drillStart", 0);
    }
    ~Runner() { if (L) lua_close(L); }
    Runner(const Runner&) = delete;

    static Runner& self(lua_State* L) { return *(Runner*)lua_touserdata(L, lua_upvalueindex(1)); }
    void num(const char* n, double v) { lua_pushnumber(L, v); lua_setglobal(L, n); }
    // System text must not contain the machine's comment characters.
    void text(const char* n, std::string v) { for (auto& c : v) { size_t i = from.find(c); if (i != std::string::npos) c = i < to.size() ? to[i] : ' '; } v = utf8ToCp1252(v); lua_pushlstring(L, v.data(), v.size()); lua_setglobal(L, n); }
    double getNum(const char* n, double d) { lua_getglobal(L, n); double v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : d; lua_pop(L, 1); return v; }
    bool has(const char* f) { lua_getglobal(L, f); bool r = lua_isfunction(L, -1); lua_pop(L, 1); return r; }

    // Lua errors propagate as C++ exceptions between the driver and runPost.
    struct Fail { std::string msg; };
    void call(const char* f) {
        lua_getglobal(L, f);
        if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
        if (lua_pcall(L, 0, 0, 0)) { const char* m = lua_tostring(L, -1); std::string e = m ? m : "unknown error"; lua_pop(L, 1); throw Fail{std::string(f) + ": " + e}; }
    }

    // --- output ---
    void begin() {
        if (!line.empty() || inNewLine) return;
        lua_getglobal(L, "OnNewLine"); if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
        inNewLine = true; int r = lua_pcall(L, 0, 0, 0); inNewLine = false;
        if (r) lua_error(L);
    }
    void eol() { if (line.empty()) return; out += line; out += o.lineEnd; line.clear(); }
    void put(const std::string& s) { for (char c : s) { if (c == '\n') { eol(); continue; } if (c == '\r') continue; if (line.empty()) begin(); line += c; } }
    static std::string arg(lua_State* L, int i) { if (lua_isnil(L, i)) luaL_error(L, "argument %d is nil", i); if (lua_isboolean(L, i)) return lua_toboolean(L, i) ? "true" : "false"; size_t n; const char* s = lua_tolstring(L, i, &n); if (!s) luaL_error(L, "argument %d is not text or a number", i); return {s, n}; }

    static int s_text(lua_State* L) { int n = lua_gettop(L); for (int i = 1; i <= n; i++) { if (lua_isnil(L, i)) continue; self(L).put(arg(L, i)); } return 0; }
    static int s_eol(lua_State* L) { self(L).eol(); return 0; }
    static int s_number(lua_State* L) { self(L).put(formatNumber(luaL_checknumber(L, 1), luaL_optstring(L, 2, "0.0000"))); return 0; }
    static int s_modalText(lua_State* L) { auto& r = self(L); std::string s = arg(L, 1); if (s != r.modalText) { r.modalText = s; r.put(s); } return 0; }
    static int numberWith(lua_State* L, bool always) {
        auto& r = self(L); std::string pre = arg(L, 1); double v = luaL_checknumber(L, 2);
        if (std::fabs(v) >= 1e16) return 0;      // an axis whose position is not known yet
        std::string s = formatNumber(v, luaL_optstring(L, 3, "0.0000"));
        auto i = r.modal.find(pre); if (!always && i != r.modal.end() && i->second == s) return 0;
        r.modal[pre] = s; r.put(pre + s); return 0;
    }
    static int s_modalNumber(lua_State* L) { return numberWith(L, false); }
    static int s_nonModalNumber(lua_State* L) { return numberWith(L, true); }
    static int s_cancelNumbers(lua_State* L) { self(L).modal.clear(); return 0; }
    static int s_cancelText(lua_State* L) { self(L).modalText.clear(); return 0; }
    static int s_comment(lua_State* L) { auto& r = self(L); r.from = luaL_optstring(L, 1, ""); r.to = luaL_optstring(L, 2, ""); r.systemText(); return 0; }
    static int s_defVar(lua_State* L) { PostVar v; v.name = luaL_checkstring(L, 1); v.unit = (int)luaL_optnumber(L, 2, 0); v.min = luaL_optnumber(L, 3, -1e17); v.max = luaL_optnumber(L, 4, 1e17); self(L).info.variables.push_back(v); return 0; }
    static int s_defTool(lua_State* L) {
        PostParam p; p.toolType = luaL_checkstring(L, 1); p.label = luaL_checkstring(L, 2); p.name = luaL_checkstring(L, 3); p.unit = (int)luaL_optnumber(L, 4, 0); p.def = luaL_optnumber(L, 5, 0); p.min = luaL_optnumber(L, 6, 0); p.max = luaL_optnumber(L, 7, 0);
        self(L).info.toolParams.push_back(p); lua_pushnumber(L, p.def); lua_setglobal(L, p.name.c_str()); return 0;
    }
    static int s_ext(lua_State* L) { std::string e = luaL_checkstring(L, 1); if (!e.empty() && e[0] == '.') e.erase(0, 1); self(L).info.forcedExtension = e; return 0; }
    static int s_options(lua_State* L) { self(L).options = (int)luaL_optnumber(L, 1, 0); return 0; }
    static int s_error(lua_State* L) { return luaL_error(L, "%s", luaL_optstring(L, 1, "the post stopped with an error")); }
    static int s_warning(lua_State* L) { auto& w = self(L).warnings; std::string s = luaL_optstring(L, 1, ""); if (std::find(w.begin(), w.end(), s) == w.end()) w.push_back(s); return 0; }

    static int s_arcMoves(lua_State* L) {
        auto& r = self(L); double tol = std::max(1e-4, luaL_optnumber(L, 1, 0.1));
        Pt a{r.getNum("currentX", 0), r.getNum("currentY", 0)}, b{r.getNum("endX", 0), r.getNum("endY", 0)}, c{r.getNum("arcCentreX", 0), r.getNum("arcCentreY", 0)};
        double z0 = r.getNum("currentZ", 0), z1 = r.getNum("endZ", 0), sweep = -r.getNum("arcAngle", 0), rad = dist(a, c);
        double st = rad > tol ? 2 * std::acos(1 - tol / rad) : PI / 2; 
        // SheetCam rounds a signed count, so counter-clockwise arcs get one segment fewer. Measured from its output.
        int n = std::max(1, std::abs((int)(-sweep / st + 0.5))); if (n > 20000) n = 20000;
        for (int i = 1; i <= n; i++) {
            Pt p = i == n ? b : c + rot(a - c, sweep * i / n); double z = z0 > 1e16 ? z1 : z0 + (z1 - z0) * i / n;
            r.num("endX", p.x); r.num("endY", p.y); r.num("endZ", z);
            lua_getglobal(L, "OnMove"); lua_call(L, 0, 0);
            r.num("currentX", p.x); r.num("currentY", p.y); r.num("currentZ", z);
        }
        return 0;
    }

    // --- values the post reads ---
    std::string fileName, postName, partName, operationName, toolName; std::string date, time;
    void systemText() { text("fileName", fileName); text("postName", postName); text("partName", partName); text("operationName", operationName); text("toolName", toolName); text("date", date); text("time", time); }

    bool load(const std::string& path, std::string& err) {
        std::string src; if (!readFile(path, src)) { err = "Cannot open the post processor " + path; return false; }
        std::time_t now = std::time(nullptr); char b[64]; std::strftime(b, sizeof b, "%d/%m/%Y", std::localtime(&now)); date = o.date.empty() ? b : o.date;
        std::strftime(b, sizeof b, "%H:%M:%S", std::localtime(&now)); time = o.time.empty() ? b : o.time;
        fileName = o.outputName; postName = baseName(path); systemText();
        return runLua(L, src, baseName(path), err);
    }
    bool about(std::string& err) {
        const char* chunk = "if type(OnAbout) == 'function' then local t = {} local c = { AppendText = function(_, s) t[#t + 1] = tostring(s) end, WriteText = function(_, s) t[#t + 1] = tostring(s) end, SetValue = function(_, s) t = { tostring(s) } end }\n"
            "OnAbout({ GetTextCtrl = function() return c end, Skip = function() end }) _kcAbout = table.concat(t) end";
        if (!runLua(L, chunk, "OnAbout", err)) return false;
        lua_getglobal(L, "_kcAbout"); if (lua_isstring(L, -1)) info.about = lua_tostring(L, -1); lua_pop(L, 1);
        return true;
    }

    // --- machine moves ---
    void setEnd(double x, double y, double z) { num("currentX", cx); num("currentY", cy); num("currentZ", cz); num("endX", x); num("endY", y); num("endZ", z);
        if (x < 1e17) num("endA", 0);      // like X and Y, the rotary axis is unknown until the first real move
    }
    void rapid(double x, double y, double z) { setEnd(x, y, z); call("OnRapid"); cx = x; cy = y; cz = z; }
    void feed(double f) { num("feedRate", f); if (f != lastFeed) { lastFeed = f; call("OnSetFeed"); } }
    void move(double x, double y, double z, double f) { feed(f); setEnd(x, y, z); call("OnMove"); cx = x; cy = y; cz = z; }
    void arc(const Seg& s, double z, double f) {
        double minArc = getNum("minArcSize", 0);
        if (s.length() < minArc || !has("OnArc")) { move(s.b.x, s.b.y, z, f); return; }
        bool cut = (options & ARC_SEGMENTS) || getNum("bigArcs", 1) == 0;
        int n = cut ? std::max(1, (int)std::ceil(std::fabs(s.sweep) / (PI / 2) - 1e-6)) : 1;
        for (int i = 0; i < n; i++) {
            Seg p = n == 1 ? s : s.sub(double(i) / n, double(i + 1) / n);
            feed(f); setEnd(p.b.x, p.b.y, z); num("arcCentreX", p.c.x); num("arcCentreY", p.c.y); num("arcCentreZ", z); num("arcAngle", -p.sweep); num("arcRadius", p.radius());
            call("OnArc"); cx = p.b.x; cy = p.b.y; cz = z;
        }
    }
    void snippet(const Job& j, int n) { if (n < 0) return; const Tool* t = j.tool(n); if (t) code(t->p.str("Code")); }
    void code(const std::string& c) {
        eol(); std::string s = utf8ToCp1252(c); bool numbered = has("OnNewLine");
        for (auto l : split(s, '\n')) { l = trim(l); if (l.empty()) continue; lua_getglobal(L, "post"); lua_getfield(L, -1, "Text"); std::string t = (numbered ? " " : "") + l + "\n"; lua_pushlstring(L, t.data(), t.size()); if (lua_pcall(L, 1, 0, 0)) { std::string e = lua_tostring(L, -1); lua_pop(L, 2); throw Fail{e}; } lua_pop(L, 1); }
        modal.clear(); modalText.clear();
    }
    void comment(const std::string& c) { for (auto l : split(c, '\n')) { l = trim(l); if (l.empty()) continue; text("commentText", l); call("OnComment"); eol(); } }

    double safe = 10;
    void lift() {
        if (penDown) { setEnd(cx, cy, cz); call("OnPenUp"); eol(); penDown = false; }
        if (cz < safe - 1e-9) rapid(cx, cy, safe);
    }

    const Tool* tool = nullptr; bool haveTool = false;
    void toolVars(const Tool& t) {
        toolName = t.name(); systemText(); lua_pushstring(L, t.type().c_str()); lua_setglobal(L, "toolClass");
        bool mark = t.isMarker(); double ch = t.p.num("Cut height");
        num("tool", t.number()); num("toolDia", t.kerf()); num("toolRad", t.kerf() / 2); num("toolAngle", 0); num("kerfWidth", t.kerf()); num("cutHeight", ch); num("pierceHeight", mark ? ch : t.p.num("Pierce height", ch)); num("pierceDelay", mark ? t.p.num("Start delay") : t.p.num("Pierce delay"));
        num("plungeRate", t.p.num("Plunge rate")); num("endDelay", t.p.num("Pause at end of cut")); num("preheat", t.p.num("Preheat time")); num("power", t.p.num("Power")); num("toolFeedRate", t.p.num("Feed rate"));
        for (auto& p : info.toolParams) if (p.toolType == t.type()) num(p.name.c_str(), t.custom.num(p.name, p.def));
        // The path rules in a post may compare against the tool's own feed rate.
        num("feedRate", t.p.num("Feed rate"));
    }
    void changeTool(const Job& job, const Tool* t) {
        if (!t || (haveTool && tool == t)) { if (t) toolVars(*t); return; }
        const Props& tc = job.toolChange;
        lift(); 
        if (haveTool && !tc.str("BeforeCode").empty()) code(tc.str("BeforeCode"));
        if (haveTool && (tc.flag("UseX") || tc.flag("UseY") || tc.flag("UseZ"))) {
            if (tc.flag("UseZ")) rapid(cx, cy, tc.num("Z"));
            if (tc.flag("UseX") || tc.flag("UseY")) rapid(tc.flag("UseX") ? tc.num("X") : cx, tc.flag("UseY") ? tc.num("Y") : cy, cz);
        }
        toolVars(*t); setEnd(cx, cy, safe); call("OnToolChange"); eol();
        modal.clear(); modalText.clear();
        if (haveTool && !tc.str("Code").empty()) code(tc.str("Code"));
        if (cx < 1e17 && !tc.flag("noSafeZ")) rapid(cx, cy, safe);
        tool = t; haveTool = true;
    }

    void run(const Job& job, const Program& prog) {
        safe = job.safeZ(); jobCopy = job; sc.job = &jobCopy;
        num("safeZ", safe); num("materialThick", job.thickness()); num("materialThickness", job.thickness()); num("topOfWork", 0); num("materialTop", 0); num("plungeSafety", job.work.num("PlungeSafety", 0.5)); num("clearance", safe);
        Box m = job.material(); num("materialX", m.x1); num("materialY", m.y1); num("materialW", m.w()); num("materialH", m.h());
        num("jobTime", prog.seconds(job)); num("cutLength", prog.cutLength()); num("pierceCount", prog.pierces());
        call("OnInit"); eol(); systemText();
        comment(job.work.str("Notes"));
        rapid(UNKNOWN, UNKNOWN, safe);
        int lastPart = -1;
        for (auto& op : prog.ops) {
            const Part* part = op.op >= 0 ? &job.parts[op.part] : nullptr; Operation cut; if (!part) { cut.p = job.cutoff; cut.p.set("Name", "Remnant cutoff"); }
            const Operation& o = part ? job.source(*part).ops[op.op] : cut; std::string ty = o.type();
            if (part && op.part != lastPart) { partName = part->name; systemText(); num("partIndex", op.part); call("OnNewPart"); lastPart = op.part; }
            operationName = o.name().empty() ? autoOpName(job, o) : o.name(); systemText();
            lua_pushstring(L, ty.c_str()); lua_setglobal(L, "operationClass"); num("operationIndex", std::max(0, op.op));
            if (ty == "PostVarOperation") {
                double v; std::string val = o.p.str("Value"), n = o.p.str("Variable"); if (n.empty()) continue;
                if (evaluate(val, job.variableValues(), 1, v)) num(n.c_str(), v); else text(n.c_str(), val);
                continue;
            }
            const Tool* t = o.p.count("Tool") ? job.tool(o.p.integer("Tool")) : nullptr;
            // The previous tool stays current until its last cut has been ended, after OnNewOperation.
            if (t && !haveTool) toolVars(*t);
            call("OnNewOperation"); comment(o.p.str("Comment"));
            if (ty == "CodeOperation") { lift(); snippet(job, o.p.integer("CodeSnip", -1)); if (o.p.integer("CodeSnip", -1) < 0) code(o.p.str("Code")); continue; }
            if (ty == "MoveOperation") { moveTo(o); continue; }
            changeTool(job, t); if (!t) continue;
            num("feedRate", o.p.num("Feed rate", t->p.num("Feed rate")));
            double pierce = t->isMarker() ? t->p.num("Cut height") : t->p.num("Pierce height", t->p.num("Cut height")), ch = t->p.num("Cut height"), plunge = t->p.num("Plunge rate"); 
            for (auto& h : op.holes) {
                lift(); num("entityLength", 0); num("holeDiameter", h.diameter); num("drillZ", ch); num("drillStart", 0); num("feedRate", plunge);
                if (has("OnDrill")) { setEnd(h.pos.x, h.pos.y, safe); num("drillX", h.pos.x); num("drillY", h.pos.y); call("OnDrill"); eol(); cx = h.pos.x; cy = h.pos.y; cz = safe; continue; }
                rapid(h.pos.x, h.pos.y, safe); rapid(h.pos.x, h.pos.y, pierce); setEnd(cx, cy, cz); call("OnPenDown"); eol(); penDown = true; if (std::fabs(ch - pierce) > 1e-9) move(cx, cy, ch, plunge);
            }
            for (auto& c : op.cuts) {
                if (c.path.empty()) continue;
                if (!c.chained || !penDown) {
                    lift(); num("entityLength", c.length()); num("contourClosed", c.closed);
                    rapid(c.first().x, c.first().y, safe); if (std::fabs(pierce - safe) > 1e-9) rapid(cx, cy, pierce);
                    num("feedRate", c.path[0].feed); num("entityLength", c.length());
                    if (this->o.ruleNames) for (auto& r : c.ruleNames) comment("Path rules: " + r);
                    setEnd(cx, cy, cz); call("OnPenDown"); eol(); penDown = true;
                    snippet(job, c.snippet);
                    if (std::fabs(ch - pierce) > 1e-9) move(cx, cy, ch, plunge);
                }
                for (auto& p : c.path) { for (int s : p.code) snippet(job, s); if (p.seg.length() < 0.01) continue; /* SheetCam drops these too */ if (p.seg.arc) arc(p.seg, ch, p.feed); else move(p.seg.b.x, p.seg.b.y, ch, p.feed); }
                for (int s : c.endCode) snippet(job, s);
            }
        }
        lift(); num("entityLength", 0);
        const Props& w = job.work; bool ux = w.flag("ParkUseX"), uy = w.flag("ParkUseY"), uz = w.flag("ParkUseZ"); double pz = w.num("ParkZ");
        if (uz && pz >= safe) rapid(cx, cy, pz);
        if (ux || uy) rapid(ux ? w.num("ParkX") : cx, uy ? w.num("ParkY") : cy, cz);
        if (uz && pz < safe) rapid(cx, cy, pz);
        setEnd(cx, cy, cz); call("OnFinish"); eol();
    }
    void moveTo(const Operation& o) {
        lift(); const Props& p = o.p; double x = cx, y = cy, z = cz; bool rel = p.flag("Relative");
        auto ax = [&](const char* u, const char* k, double c) { return p.flag(u) ? (rel ? c + p.num(k) : p.num(k)) : c; };
        x = ax("UseX", "X", cx); y = ax("UseY", "Y", cy); z = ax("UseZ", "Z", cz);
        auto go = [&](double a, double b, double c) { if (p.flag("Use feed")) move(a, b, c, p.num("Feed rate")); else rapid(a, b, c); };
        int order = p.integer("Z order"); bool xy = p.flag("UseX") || p.flag("UseY");
        if (order == 2 || !p.flag("UseZ") || !xy) go(x, y, z); else if (order == 0) { go(cx, cy, z); go(x, y, z); } else { go(x, y, cz); go(x, y, z); }
    }
};
}  // namespace

bool inspectPost(const std::string& path, const PostOptions& o, PostInfo& info, std::string& err) {
    Runner r(o); if (!r.load(path, err) || !r.about(err)) return false;
    info = r.info; return true;
}
bool runPost(const std::string& path, const Job& job, const Program& prog, const PostOptions& o, PostResult& res, std::string& err) {
    Runner r(o); if (!r.load(path, err)) return false;
    try { r.run(job, prog); } catch (Runner::Fail& f) { err = f.msg; return false; }
    r.eol(); res.code = r.out; res.warnings = prog.warnings; res.warnings.insert(res.warnings.end(), r.warnings.begin(), r.warnings.end()); res.forcedExtension = r.info.forcedExtension;
    return true;
}

}  // namespace kc
