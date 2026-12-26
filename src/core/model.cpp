#include "model.h"

#include <algorithm>
#include <cstdio>
#include <set>

namespace kc {

std::vector<std::string> Part::layers() const {
    std::vector<std::string> r;
    for (auto& c : contours) if (std::find(r.begin(), r.end(), c.layer) == r.end()) r.push_back(c.layer);
    return r;
}

Job::Job() {
    misc.set("Optimisation", PARTS_TOGETHER); misc.set("optBias", 0.5); misc.set("Template", 0); misc.set("FileVersion", 1003);
    for (auto k : {"X1", "Y1", "TableX1", "TableY1", "ToolTime"}) table.set(k, 0);
    for (auto k : {"X2", "Y2", "TableX2", "TableY2"}) table.set(k, 1000);
    table.set("RapidSpeed", 2000); table.set("MaxHeight", 1000); table.set("Origin", 6); table.set("tableOrigin", 6);
    for (auto k : {"X1", "Y1", "Bottom", "ParkUseX", "ParkUseY", "ParkUseZ", "ParkX", "ParkY", "ParkZ", "isPolygon", "polyPart"}) work.set(k, 0);
    work.set("X2", 1000); work.set("Y2", 1000); work.set("Origin", 6); work.set("Thickness", 3); work.set("Clearance", 10); work.set("PlungeSafety", 0.5); work.set("Notes", ""); work.set("polyLayer", "");
    for (auto k : {"noSafeZ", "UseX", "UseY", "UseZ", "X", "Y", "Z"}) toolChange.set(k, 0);
    toolChange.set("Code", ""); toolChange.set("BeforeCode", "");
    cutoff = newOperation("RemnantOperation").p; cutoff.set("Enabled", 0);
}

Tool* Job::tool(int n) { for (auto& t : tools) if (t.number() == n) return &t; return nullptr; }

Box Job::partBox(const Part& p) const {
    Box b; for (auto& c : source(p).contours) b.add(p.place(c).box());
    return b;
}
Box Job::box() const { Box b; for (auto& p : parts) b.add(partBox(p)); return b; }

std::map<std::string, double, NoCaseLess> Job::variableValues() const {
    std::map<std::string, double, NoCaseLess> v;
    v["MaterialThickness"] = thickness(); v["RapidClearance"] = safeZ();
    // Variables may refer to each other in any order; anything left over is circular or invalid.
    for (size_t pass = 0; pass <= variables.size(); pass++)
        for (auto& x : variables) { double r; if (!v.count(x.name) && evaluate(x.expr, v, 1, r)) v[x.name] = r; }
    return v;
}
static const int kSnippetBase = 268435456;
int Job::nextToolNumber(bool snippet) const {
    int n = snippet ? kSnippetBase : 1;
    while (tool(n)) n++;
    return n;
}
int Job::nextOpId(const Part& p) const { int n = 0; for (auto& o : p.ops) n = std::max(n, o.id() + 1); return n; }

void Job::removePart(int i) {
    if (i < 0 || i >= (int)parts.size()) return;
    // The first duplicate takes over the drawing and operations.
    int heir = -1;
    for (int k = 0; k < (int)parts.size(); k++) if (k != i && parts[k].copyOf == i) {
        if (heir < 0) { heir = k; Part& h = parts[k]; Part& s = parts[i]; h.copyOf = -1; h.contours = std::move(s.contours); h.ops = s.ops; h.starts = s.starts; h.tabs = s.tabs; h.drawingOrigin = s.drawingOrigin; }
        else parts[k].copyOf = heir;
    }
    parts.erase(parts.begin() + i);
    for (auto& p : parts) if (p.copyOf > i) p.copyOf--;
    manualOrder.clear();
}

Tool newTool(const std::string& type) {
    Tool t; t.p.set("Type", type); t.p.set("Name", ""); t.p.set("Comment", ""); t.p.set("Tool number", 1);
    if (type == "CodeTool") { t.p.set("Code", ""); return t; }
    t.p.set("Feed rate", 2000); t.p.set("Plunge rate", 1000); t.p.set("Cut height", 1.5); t.p.set("Pause at end of cut", 0); t.p.set("Pierce type", 0); t.p.set("Wiggle length", 10);
    if (type == "MarkerTool") { t.p.set("Diameter", 0.5); t.p.set("Start delay", 0); t.p.set("Cut height", 0); }
    else { t.p.set("Kerf width", 1.5); t.p.set("Pierce delay", 0.5); t.p.set("Pierce height", 3.8); }
    if (type == "FlameTool") t.p.set("Preheat time", 0);
    if (type == "WaterTool" || type == "LaserTool") t.p.set("Power", 100);
    return t;
}
Operation newOperation(const std::string& type) {
    Operation o; o.p.set("Type", type); o.p.set("Name", ""); o.p.set("Comment", ""); o.p.set("Enabled", 1); o.p.set("BelongsTo", -1); o.p.set("ID", 0);
    if (type == "JetOperation" || type == "RemnantOperation") {
        o.p.set("Layer", ""); o.p.set("Tool", 1); o.p.set("Contour method", OUTSIDE_OFFSET); o.p.set("Feed rate", 2000); o.p.set("Plunge rate", 1000);
        for (auto k : {"Lead in", "Lead in type", "Lead out", "Lead out type", "Leadins on open paths", "Max chain length", "Offset open paths", "Overcut", "Loop corners", "Start position", "Cutting rules", "Finish allowance", "Start depth", "Cut depth", "Reverse open paths", "Minimise thermal distortion"}) o.p.set(k, 0);
        o.p.set("Loop size", 1); o.p.set("Angle threshold", 0.9); o.p.set("Optimisation", 1); o.p.set("Cut direction", 0.5); o.p.set("CodeSnip", -1); o.p.set("Path rules", ""); o.p.set("Reverse cut direction", 1); o.p.set("Length", 1);
        if (type == "RemnantOperation") { o.p.erase("Reverse cut direction"); for (auto& kv : std::map<std::string, double>{{"Edge overlap", 5}, {"Grid size", 50}, {"Minimum X size", 500}, {"Minimum Y size", 500}, {"Maximum X size", 4000}, {"Maximum Y size", 4000}, {"Remnants must be rectangular", 0}, {"Climb cut", 0}, {"Lead in", -1}, {"Lead out", -1}}) o.p.set(kv.first, kv.second); o.p.set("ID", -1); o.p.set("Contour method", NO_OFFSET); }
    } else if (type == "DrillOperation") {
        o.p.set("Layer", ""); o.p.set("Tool", 1); o.p.set("Min hole size", 0); o.p.set("Max hole size", 10); o.p.set("Optimisation", 1); o.p.set("Start position", 0); o.p.set("Cut direction", 0.5); o.p.set("Feed rate", 2000);
    } else if (type == "CodeOperation") { o.p.set("CodeSnip", -1); o.p.set("Code", ""); }
    else if (type == "PostVarOperation") { o.p.set("Variable", ""); o.p.set("Value", ""); }
    else if (type == "MoveOperation") { for (auto k : {"UseX", "UseY", "UseZ", "X", "Y", "Z", "Z order", "Relative", "Use feed", "Feed rate"}) o.p.set(k, 0); }
    return o;
}

static std::string sized(double mm, bool inch) {
    char b[40]; std::snprintf(b, sizeof b, inch ? "%.4f" : "%.3f", inch ? mm / 25.4 : mm);
    std::string s = b;
    for (auto& c : s) if (c == ',') c = '.';
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s + (inch ? " in" : " mm");
}
std::string autoToolName(const Tool& t, bool inch) {
    std::string ty = t.type();
    if (ty == "CodeTool") return "Code snippet";
    if (ty == "MarkerTool") return "Plate marker, " + sized(t.kerf(), inch) + " diameter";
    std::string n = ty == "FlameTool" ? "Flame" : ty == "WaterTool" ? "Waterjet" : ty == "LaserTool" ? "Laser" : "Plasma";
    return n + ", " + sized(t.kerf(), inch) + " kerf";
}
std::string autoOpName(const Job& j, const Operation& o) {
    const Tool* t = j.tool(o.p.integer("Tool")); std::string tl = t ? t->label() : "no tool";
    std::string ty = o.type();
    if (ty == "JetOperation") { const char* m[] = {"Inside Offset", "Outside Offset", "No Offset"}; return std::string(m[std::clamp(o.p.integer("Contour method"), 0, 2)]) + ", " + o.p.str("Layer") + ", " + tl; }
    if (ty == "DrillOperation") return "Drilling, " + o.p.str("Layer") + ", " + tl;
    if (ty == "CodeOperation") { const Tool* s = j.tool(o.p.integer("CodeSnip", -1)); return "Insert code: " + (s ? s->name() : trim(o.p.str("Code")).substr(0, 24)); }
    if (ty == "PostVarOperation") return "Set " + o.p.str("Variable") + " = " + o.p.str("Value");
    if (ty == "MoveOperation") return "Move to";
    return o.name().empty() ? ty : o.name();
}

}  // namespace kc
