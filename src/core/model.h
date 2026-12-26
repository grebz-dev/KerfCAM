// The job model. Field names in Props match the keys in SheetCam job files.
#pragma once
#include <memory>

#include "geom.h"
#include "util.h"

namespace kc {

enum LeadType { LEAD_NONE = 0, LEAD_ARC = 1, LEAD_TANGENT = 2, LEAD_PERPENDICULAR = 3 };
enum ContourMethod { INSIDE_OFFSET = 0, OUTSIDE_OFFSET = 1, NO_OFFSET = 2 };
enum CuttingRules { ALL_INSIDE_FIRST = 0, SHORTEST_PATH = 1, KEEP_PARTS_TOGETHER = 2, MINIMISE_DISTORTION = 3 };
enum NestOptimise { MIN_TOOL_CHANGES = 0, PARTS_TOGETHER = 1, MANUAL_ORDER = 2, MANUAL_PARTS = 3 };

struct Tool {
    Props p;           // "Type", "Name", "Tool number", "Kerf width", "Feed rate", ...
    Props custom;      // values for parameters a post defined with DefineCustomToolParam
    std::string type() const { return p.str("Type", "PlasmaTool"); }
    std::string name() const { return p.str("Name"); }
    int number() const { return p.integer("Tool number"); }
    bool isSnippet() const { return type() == "CodeTool"; }
    bool isMarker() const { return type() == "MarkerTool"; }
    double kerf() const { return isMarker() ? p.num("Diameter") : p.num("Kerf width", p.num("Diameter")); }
    std::string label() const { return isSnippet() ? name() : "T" + std::to_string(number()) + ": " + name(); }
};

struct Operation {
    Props p;           // "Type", "Layer", "Tool", "Contour method", "Lead in", ...
    Props custom;
    std::string type() const { return p.str("Type", "JetOperation"); }
    std::string name() const { return p.str("Name"); }
    bool enabled() const { return p.flag("Enabled", true); }
    int id() const { return p.integer("ID"); }
};

struct RawRecord { unsigned short tag, type; std::string data; };

struct StartPoint {
    Pt pos;                    // in drawing coordinates
    int opId = 0;
    int order = 0;             // cutting sequence within the operation
    bool useOpLeads = true;
    double leadIn = 0, leadOut = 0;
    int leadInType = 0, leadOutType = 0;
    int snippet = -1;
    bool reverseDir = false, reverseSide = false, noOvercut = false;
    std::vector<RawRecord> extra;
};
struct Tab { Pt pos; int opId = 0; };

struct Part {
    std::string name, drawingFile;
    bool enabled = true, locked = false;
    bool mirrorX = false, mirrorY = false;
    double angle = 0;          // clockwise, as shown in the interface
    Pt pos;
    Pt drawingOrigin;          // where the drawing's own origin sits relative to the part centre
    int copyOf = -1;           // index of the part this one duplicates, -1 when independent
    std::vector<Contour> contours;   // centred on the drawing's middle
    std::vector<Operation> ops;
    std::vector<StartPoint> starts;
    std::vector<Tab> tabs;
    std::vector<std::string> hiddenLayers;
    Props extra;

    Contour place(const Contour& c) const { return c.transformed(mirrorX, mirrorY, -angle, pos); }
    Pt place(Pt q) const { if (mirrorX) q.x = -q.x; if (mirrorY) q.y = -q.y; return rot(q, -angle) + pos; }
    Pt unplace(Pt q) const { q = rot(q - pos, angle); if (mirrorX) q.x = -q.x; if (mirrorY) q.y = -q.y; return q; }
    std::vector<std::string> layers() const;
    Box localBox() const { Box b; for (auto& c : contours) b.add(c.box()); return b; }
};

struct PathRule { Props p; std::string cls() const { return p.str("Class"); } bool enabled() const { return p.flag("Enabled", true); } };
struct RuleSet { std::string name; std::vector<PathRule> rules; };

struct Variable { std::string name, expr; int units = 0; };

struct Job {
    std::string path;
    std::vector<Part> parts;
    std::vector<Tool> tools;
    std::vector<RuleSet> ruleSets;
    int globalRule = -1;
    std::vector<Variable> variables;
    std::vector<int> manualOrder;     // flattened (part * 1000 + op) list for manual ordering
    Props misc, table, work, toolChange, cutoff, cutoffCustom, keepout;
    Ini unknown;

    Job();
    double thickness() const { return work.num("Thickness", 1); }
    double safeZ() const { return work.num("Clearance", 10); }
    Tool* tool(int number);
    const Tool* tool(int number) const { return const_cast<Job*>(this)->tool(number); }
    const Part& source(const Part& p) const { return p.copyOf >= 0 && p.copyOf < (int)parts.size() ? parts[p.copyOf] : p; }
    Part& source(Part& p) { return const_cast<Part&>(static_cast<const Job*>(this)->source(p)); }
    Box partBox(const Part& p) const;
    Box box() const;
    Box material() const { return {work.num("X1"), work.num("Y1"), work.num("X2", 1000), work.num("Y2", 1000)}; }
    Box machine() const { return {table.num("X1"), table.num("Y1"), table.num("X2", 1000), table.num("Y2", 1000)}; }
    std::map<std::string, double, NoCaseLess> variableValues() const;
    int nextToolNumber(bool snippet = false) const;
    int nextOpId(const Part& p) const;
    void removePart(int index);       // keeps duplicate links valid
};

Tool newTool(const std::string& type);
Operation newOperation(const std::string& type);
std::string autoToolName(const Tool& t, bool inch);
std::string autoOpName(const Job& j, const Operation& o);

// Files. Errors are reported through err and leave the target untouched.
bool loadJob(const std::string& path, Job& job, std::string& err);
bool parseJob(const std::string& data, Job& job, std::string& err);
std::string serialiseJob(const Job& job);
bool saveJob(const std::string& path, const Job& job, std::string& err);
bool loadTools(const std::string& path, Job& into, bool replace, std::string& err);
bool saveTools(const std::string& path, const Job& job, std::string& err);

struct ImportOptions {
    double scale = 1;               // extra scaling, 1 = as drawn
    int position = 1;               // 0 drawing origin, 1 centred on 0,0, 2 keep the current part position
    double linkTolerance = 0.01;    // snap ends closer than this
    double arcTolerance = 0.01;
    int arcMinSegments = 4;
    double curveTolerance = 0.005;
    bool removeDuplicates = true;
    bool svgColoursAsLayers = false;
    bool dxfPointsForDrilling = true;
    double dxfUnitScale = 0;        // mm per drawing unit, 0 = from the file header, else mm
};
struct Import { std::vector<Contour> contours; std::vector<std::string> warnings; double unitScale = 1; };
bool importDxf(const std::string& data, const ImportOptions& o, Import& out, std::string& err);
bool importSvg(const std::string& data, const ImportOptions& o, Import& out, std::string& err);
// Imports by file extension, links and cleans the geometry, and centres it into a part.
bool importDrawing(const std::string& path, const ImportOptions& o, Part& part, std::vector<std::string>& warnings, std::string& err);
void addPoly(std::vector<Pt>& pts, std::vector<Seg>& out);

}  // namespace kc
