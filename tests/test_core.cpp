// Tests for the parts of KerfCAM that do not need a window.
#include <cmath>
#include <cstdio>

#include "post.h"

using namespace kc;

static int g_bad = 0, g_run = 0;
static void check(bool ok, const char* what, int line) { g_run++; if (!ok) { g_bad++; std::printf("line %d failed: %s\n", line, what); } }
#define CHECK(x) check((x), #x, __LINE__)
static bool near(double a, double b, double tol = 1e-3) { return std::fabs(a - b) < tol; }

static Contour rect(double x1, double y1, double x2, double y2, const char* layer = "cut") {
    Contour c; c.layer = layer; Pt p[4] = {{x1, y1}, {x2, y1}, {x2, y2}, {x1, y2}}; for (int i = 0; i < 4; i++) c.segs.push_back(Seg::line(p[i], p[(i + 1) % 4])); return c;
}
static Contour circle(double x, double y, double r, const char* layer = "cut") { Contour c; c.layer = layer; c.segs.push_back(Seg::arcOf({x + r, y}, {x + r, y}, {x, y}, 2 * PI)); return c; }
static Job plate() {
    Job j; Tool t = newTool("PlasmaTool"); t.p.set("Name", "Torch"); j.tools.push_back(t); Part p; p.name = "plate"; p.pos = {60, 40}; p.contours = {rect(-50, -30, 50, 30), circle(-20, 0, 8), circle(20, 0, 8)};
    Operation o = newOperation("JetOperation"); o.p.set("Layer", "cut"); o.p.set("Lead in", 4); o.p.set("Lead in type", LEAD_ARC); o.p.set("Name", "Outside"); p.ops.push_back(o); j.parts.push_back(p); refreshAll(j); return j;
}

static void geometry() {
    auto out = offset(rect(0, 0, 100, 50), -2); CHECK(out.size() == 1);
    if (!out.empty()) { Box b = out[0].box(); CHECK(near(b.w(), 104) && near(b.h(), 54)); CHECK(near(std::fabs(out[0].area()), 100 * 50 + 2 * 2 * 150 + PI * 4, 0.01)); }
    auto in = offset(rect(0, 0, 100, 50), 2); CHECK(in.size() == 1 && near(std::fabs(in[0].area()), 96 * 46, 0.01));
    CHECK(offset(rect(0, 0, 100, 3), 2).empty());                      // too narrow for the kerf
    auto hole = offset(circle(0, 0, 10), 1); double r = 0; CHECK(hole.size() == 1 && hole[0].isCircle(nullptr, &r) && near(r, 9));
    std::vector<Contour> loose; for (auto& s : rect(0, 0, 10, 10).segs) { Contour c; c.layer = "cut"; c.segs = {s}; loose.push_back(c); } std::swap(loose[0], loose[2]); auto one = chain(loose, 0.01, true); CHECK(one.size() == 1 && one[0].closed());
    auto d = nestingDepth({rect(0, 0, 100, 100), rect(10, 10, 90, 90), circle(50, 50, 5)}); CHECK(d[0] == 0 && d[1] == 1 && d[2] == 2);
}
static void toolpaths() {
    Job j = plate(); Program p = buildProgram(j); CHECK(p.ops.size() == 1); if (p.ops.empty()) return; auto& c = p.ops[0].cuts; CHECK(c.size() == 3); if (c.size() != 3) return;
    CHECK(c[0].depth == 1 && c[1].depth == 1 && c[2].depth == 0);      // holes come before the outline
    double kerf = j.tools[0].kerf(); for (auto& x : c) { CHECK(x.path.front().role == R_LEADIN); double area = 0; for (auto& s : x.path) if (s.role == R_CUT) { area += cross(s.seg.a, s.seg.b) / 2; if (s.seg.arc) { double r = s.seg.radius(), w = s.seg.sweep; area += r * r * (w - std::sin(w)) / 2; } } CHECK(x.depth ? area > 0 : area < 0); }
    const Seg& l = c[0].path.front().seg; CHECK(l.arc && near(l.radius(), 4 * 0.64)); CHECK(near(dist(c[0].last(), {40, 40}), 8 - kerf / 2) || near(dist(c[0].last(), {80, 40}), 8 - kerf / 2));
    // No point of a cut may come closer to a finished edge than half the kerf.
    std::vector<Contour> edges; for (auto& e : j.parts[0].contours) edges.push_back(j.parts[0].place(e)); bool clear = true; for (auto& x : c) for (auto& s : x.path) for (int k = 0; k <= 10; k++) for (auto& e : edges) if (e.nearest(s.seg.at(k / 10.0)) < kerf / 2 - 1e-3) clear = false; CHECK(clear);
    // Tabs leave the edge uncut for the stated length.
    double before = p.cutLength(); Job t = j; t.parts[0].ops[0].p.set("Tab length", 2); t.parts[0].tabs.push_back({{50, 0}, 0}); Program q = buildProgram(t); CHECK(q.pierces() == 4 && q.cutLength() < before);
    // A linked copy follows its source, and takes over when the source goes.
    Part dup; dup.name = "copy"; dup.copyOf = 0; dup.pos = {200, 40}; j.parts.push_back(dup); CHECK(buildProgram(j).pierces() == 6); j.removePart(0); CHECK(j.parts.size() == 1 && j.parts[0].copyOf < 0 && buildProgram(j).pierces() == 3);
    // Path rules slow the end of a cut.
    Job r = plate(); RuleSet rs; rs.name = "slow end"; PathRule pr; pr.p.set("Class", "PathRuleBeforeEnd"); pr.p.set("Enabled", 1); pr.p.set("Feed rate", 0.5); pr.p.set("Distance", 3); rs.rules.push_back(pr); r.ruleSets.push_back(rs); r.parts[0].ops[0].p.set("Path rules", "slow end"); Program s = buildProgram(r); auto& e = s.ops[0].cuts[0].path; CHECK(near(e.back().feed, 1000) && near(e.back().seg.length(), 3) && near(e[0].feed, 2000));
}
static void jobFiles() {
    Job j = plate(); j.parts[0].angle = 0.3; j.parts[0].mirrorX = true; j.work.set("Notes", "First line\nSecond, 100% \\ done"); j.variables.push_back({"gap", "MaterialThickness * 2", 0}); j.parts[0].tabs.push_back({{50, 0}, 0}); std::string s = serialiseJob(j), err; Job k; CHECK(parseJob(s, k, err)); CHECK(k.parts.size() == 1);
    if (k.parts.size() != 1) return; auto &a = j.parts[0], &b = k.parts[0]; CHECK(b.contours.size() == 3 && b.starts.size() == a.starts.size() && b.tabs.size() == 1 && b.mirrorX && near(b.angle, 0.3, 1e-12)); CHECK(k.work.str("Notes") == j.work.str("Notes")); CHECK(serialiseJob(k) == s);
    CHECK(near(buildProgram(j).cutLength(), buildProgram(k).cutLength(), 1e-6)); CHECK(near(k.variableValues()["gap"], k.thickness() * 2)); Job z; CHECK(!parseJob("not a job", z, err)); CHECK(!parseJob(s.substr(0, s.size() - 9), z, err) || z.parts.size() <= 1);
}
static void drawings() {
    std::string dxf = "0\nSECTION\n2\nHEADER\n9\n$INSUNITS\n70\n1\n0\nENDSEC\n0\nSECTION\n2\nENTITIES\n0\nLWPOLYLINE\n8\nouter\n90\n4\n70\n1\n10\n0\n20\n0\n10\n4\n20\n0\n42\n1\n10\n4\n20\n2\n10\n0\n20\n2\n0\nCIRCLE\n8\nholes\n10\n1\n20\n1\n40\n0.25\n0\nLINE\n8\nmark\n10\n0\n20\n0\n11\n1\n21\n1\n0\nENDSEC\n0\nEOF\n";
    Import im; std::string err; CHECK(importDxf(dxf, {}, im, err)); Box b; for (auto& c : im.contours) b.add(c.box()); CHECK(near(b.w(), 5 * 25.4, 0.01) && near(b.h(), 2 * 25.4, 0.01));
    std::string svg = "<?xml version=\"1.0\"?><svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100mm\" height=\"50mm\" viewBox=\"0 0 200 100\"><g id=\"a\" transform=\"translate(20,10)\"><rect width=\"40\" height=\"20\"/><circle cx=\"80\" cy=\"40\" r=\"10\"/></g></svg>"; Import sv; CHECK(importSvg(svg, {}, sv, err)); Box s; for (auto& c : sv.contours) s.add(c.box()); CHECK(near(s.x1, 10, 0.01) && near(s.y2, 45, 0.01) && near(s.w(), 45, 0.02)); int circles = 0; for (auto& c : sv.contours) circles += c.isCircle(); CHECK(circles == 1);
    Import bad; CHECK(!importSvg("<html/>", {}, bad, err)); CHECK(!importDxf("rubbish", {}, bad, err) || bad.contours.empty());
}
static void numbers() {
    CHECK(formatNumber(1.5, "0.0000") == "1.5000"); CHECK(formatNumber(1.5, "0.0###") == "1.5"); CHECK(formatNumber(2, "0.###") == "2"); CHECK(formatNumber(20, "0000") == "0020"); double v; CHECK(evaluate("1/8 in", {}, 1, v) && near(v, 3.175)); CHECK(evaluate("2*(3+4)", {}, 1, v) && near(v, 14)); CHECK(evaluate("6/2", {}, 25.4, v) && near(v, 76.2)); CHECK(evaluate("1/4 in + 1 mm", {}, 1, v) && near(v, 7.35)); CHECK(!evaluate("2*", {}, 1, v));
}
static void posts() {
    PostOptions o; o.programDir = KERF_SOURCE_DIR; o.date = "01/02/2026"; o.outputName = "plate.tap"; std::string err; PostResult r; Job j = plate();
    for (auto n : {"Mach3-plasma.scpost", "LinuxCNC-plasma.scpost"}) { PostInfo i; std::string p = std::string(KERF_SOURCE_DIR) + "/posts/" + n; CHECK(inspectPost(p, o, i, err)); CHECK(!i.about.empty()); CHECK(runPost(p, j, buildProgram(j), o, r, err)); if (!err.empty()) std::printf("%s\n", err.c_str()); }
    // The last post probes the plate before each of the three pierces.
    auto countOf = [&](const char* t) { size_t c = 0, i = 0; while ((i = r.code.find(t, i)) != std::string::npos) { c++; i++; } return c; };
    CHECK(countOf("G38.2") == 3 && countOf("M3") == 3 && countOf("M5") >= 3);
    // Event order, modal output and the arc splitting rule, on a post small enough to read.
    std::string post = "function OnInit() post.Text('start\\n') end\nfunction OnRapid() post.ModalText('G0') post.ModalNumber(' X', endX, '0.0##') post.ModalNumber(' Z', endZ, '0.0##') post.Eol() end\nfunction OnPenDown() post.Text('on\\n') end\nfunction OnPenUp() post.Text('off\\n') end\nfunction OnFinish() post.Text('end\\n') end\nfunction OnMove() moves = (moves or 0) + 1 end\nfunction OnArc() end\nfunction OnNewPart() post.Text('part ', partName, '\\n') end\n", path = "kerf_test.scpost";
    CHECK(writeFile(path, post)); CHECK(runPost(path, j, buildProgram(j), o, r, err)); CHECK(r.code.rfind("start\nG0 Z10.0\npart plate\nG0 X", 0) == 0); CHECK(r.code.size() > 4 && r.code.substr(r.code.size() - 4) == "end\n"); size_t on = 0, at = 0; while ((at = r.code.find("on\n", at)) != std::string::npos) { on++; at++; } CHECK(on == 3);
    writeFile(path, "function OnInit() error('stop here') end"); CHECK(!runPost(path, j, buildProgram(j), o, r, err) && err.find("stop here") != std::string::npos); std::remove(path.c_str());
}
int main() { geometry(); toolpaths(); jobFiles(); drawings(); numbers(); posts(); std::printf("%d checks, %d failed\n", g_run, g_bad); return g_bad ? 1 : 0; }
