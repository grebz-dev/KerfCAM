// Turns operations into cut paths and puts them in cutting order.
#pragma once
#include "model.h"

namespace kc {

enum Role { R_LEADIN, R_CUT, R_OVERCUT, R_LEADOUT, R_CHAIN };

struct PathSeg {
    Seg seg;
    double feed = 0;
    Role role = R_CUT;
    std::vector<int> code;       // snippet tool numbers to run before this segment
};

struct Cut {
    int part = 0, op = 0;        // part is the placed part, op indexes the source part's list
    int contour = -1;            // index into the source part's contours
    int start = -1;              // index into the source part's start points
    int order = 0;
    int depth = 0;               // how many contours enclose this one
    int group = 0;               // outermost contour this one belongs to
    bool closed = false;
    bool chained = false;        // continues from the previous cut without piercing
    double kerf = 0;
    int snippet = -1;            // run just before the plunge
    std::vector<PathSeg> path;
    std::vector<int> endCode;    // snippets to run after the last move, before the torch goes off
    std::vector<std::string> ruleNames;
    Pt first() const { return path.empty() ? Pt{} : path.front().seg.a; }
    Pt last() const { return path.empty() ? Pt{} : path.back().seg.b; }
    double length() const { double l = 0; for (auto& p : path) l += p.seg.length(); return l; }
};
struct Hole { int part, op; Pt pos; double diameter; };

struct OpPath {
    int part = 0, op = 0;        // op -1 is the remnant cutoff
    std::vector<Cut> cuts;
    std::vector<Hole> holes;
};
struct Program {
    std::vector<OpPath> ops;
    std::vector<std::string> warnings;
    double cutLength() const;
    double rapidLength() const;
    int pierces() const;
    double seconds(const Job& j) const;   // estimate: cutting, rapids, pierce and end delays
};

struct PathSettings { double pierceClearance = 1.0; double startStep = 1.0; };

// Contour nesting depth (0 = outermost) for the contours of one layer.
std::vector<int> nestingDepth(const std::vector<Contour>& cs, std::vector<int>* outer = nullptr);

// Makes sure every contour cut by the operation has a start point, and drops stale ones.
// Call after the drawing, the layer or the operation list changes.
void refreshStarts(Job& job, int part, int op, const PathSettings& s = {});
// Reorders the start points of an operation for the shortest travel within its cutting rule.
void optimiseOrder(Job& job, int part, int op, const PathSettings& s = {});
void refreshAll(Job& job, const PathSettings& s = {});

OpPath operationPath(const Job& job, int part, int op, const PathSettings& s = {}, std::vector<std::string>* warnings = nullptr);
Program buildProgram(const Job& job, const PathSettings& s = {}, int onlyPart = -1);

}  // namespace kc
