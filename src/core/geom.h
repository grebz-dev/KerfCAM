// 2D geometry used throughout KerfCAM. All lengths are millimetres, angles radians.
// Arc sweeps are counter-clockwise positive here; SheetCam files and posts use
// clockwise positive, so the sign flips in jobfile.cpp and post.cpp only.
#pragma once
#include <cmath>
#include <string>
#include <vector>

namespace kc {

constexpr double PI = 3.14159265358979323846;
constexpr double EPS = 1e-6;

struct Pt {
    double x = 0, y = 0;
    Pt operator+(Pt o) const { return {x + o.x, y + o.y}; }
    Pt operator-(Pt o) const { return {x - o.x, y - o.y}; }
    Pt operator*(double k) const { return {x * k, y * k}; }
};
inline double dot(Pt a, Pt b) { return a.x * b.x + a.y * b.y; }
inline double cross(Pt a, Pt b) { return a.x * b.y - a.y * b.x; }
inline double len(Pt a) { return std::hypot(a.x, a.y); }
inline double dist(Pt a, Pt b) { return std::hypot(a.x - b.x, a.y - b.y); }
inline Pt unit(Pt a) { double l = len(a); return l > 0 ? a * (1 / l) : Pt{1, 0}; }
inline Pt leftOf(Pt t) { return {-t.y, t.x}; }
inline Pt rot(Pt p, double a) { double c = std::cos(a), s = std::sin(a); return {p.x * c - p.y * s, p.x * s + p.y * c}; }

struct Box {
    double x1 = 1e300, y1 = 1e300, x2 = -1e300, y2 = -1e300;
    bool valid() const { return x2 >= x1 && y2 >= y1; }
    void add(Pt p) { x1 = std::fmin(x1, p.x); y1 = std::fmin(y1, p.y); x2 = std::fmax(x2, p.x); y2 = std::fmax(y2, p.y); }
    void add(const Box& b) { if (b.valid()) { add(Pt{b.x1, b.y1}); add(Pt{b.x2, b.y2}); } }
    Box grown(double d) const { return {x1 - d, y1 - d, x2 + d, y2 + d}; }
    bool hits(const Box& o) const { return x1 <= o.x2 && o.x1 <= x2 && y1 <= o.y2 && o.y1 <= y2; }
    bool contains(const Box& o) const { return x1 <= o.x1 && y1 <= o.y1 && x2 >= o.x2 && y2 >= o.y2; }
    Pt centre() const { return {(x1 + x2) / 2, (y1 + y2) / 2}; }
    double w() const { return x2 - x1; }
    double h() const { return y2 - y1; }
};

struct Seg {
    Pt a, b;
    bool arc = false;
    Pt c;              // arc centre
    double sweep = 0;  // arc sweep, CCW positive
    int src = -1;      // index of the originating segment after offsetting, -1 for corner arcs

    static Seg line(Pt a, Pt b) { Seg s; s.a = a; s.b = b; return s; }
    static Seg arcOf(Pt a, Pt b, Pt c, double sweep) { Seg s; s.a = a; s.b = b; s.arc = true; s.c = c; s.sweep = sweep; return s; }
    // Arc from centre/start with an exact sweep.
    static Seg arcSweep(Pt a, Pt c, double sweep) { return arcOf(a, c + rot(a - c, sweep), c, sweep); }

    double radius() const { return dist(a, c); }
    double length() const { return arc ? std::fabs(sweep) * radius() : dist(a, b); }
    Pt at(double t) const;                 // t in 0..1
    Pt tangent(double t) const;            // unit direction of travel
    Seg reversed() const;
    Seg sub(double t0, double t1) const;   // portion between two parameters
    Box box() const;
    double nearest(Pt p, double* t = nullptr) const;  // distance, optionally the parameter
};

struct Contour {
    std::string layer;
    std::vector<Seg> segs;
    bool selected = false;

    bool isPoint() const { return segs.size() == 1 && !segs[0].arc && dist(segs[0].a, segs[0].b) < EPS; }
    bool closed(double tol = 1e-3) const { return !segs.empty() && !isPoint() && dist(segs.front().a, segs.back().b) < tol; }
    double length() const;
    double area() const;  // signed, CCW positive
    Box box() const;
    bool contains(Pt p) const;
    bool isCircle(Pt* c = nullptr, double* r = nullptr) const;
    double nearest(Pt p, int* seg = nullptr, double* t = nullptr) const;
    Contour reversed() const;
    Contour transformed(bool mirrorX, bool mirrorY, double angleCcw, Pt move) const;
};

// Parameters along s1/s2 where they cross or touch.
std::vector<std::pair<double, double>> intersect(const Seg& s1, const Seg& s2);

// Offset a contour. d > 0 offsets to the left of travel. Every result keeps src tags.
std::vector<Contour> offset(const Contour& c, double d);

// Joins consecutive arcs that share centre and radius, and consecutive collinear pieces of one source.
void mergeSegs(std::vector<Seg>& segs, bool closed);

// Rotates a closed contour so that it starts at segment i, parameter t.
Contour startAt(const Contour& c, int i, double t);

// Chains loose segments into contours, snapping ends closer than tol.
std::vector<Contour> chain(std::vector<Contour> loose, double tol, bool removeDuplicates = true);

// Replaces runs of short line segments with arcs where they fit within tol.
void fitArcs(Contour& c, double tol, int minSegs);

// Flattens to points for display.
void flatten(const Seg& s, double tol, std::vector<Pt>& out);

}  // namespace kc
