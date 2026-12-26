// kerfcam-cli: convert a job to machine code, or describe a job or post, without the interface.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "../core/post.h"

using namespace kc;

static int usage() {
    std::puts("KerfCAM command line\n\n"
              "  kerfcam-cli post JOB POST [-o FILE] [--inch] [--name TEXT] [--date TEXT] [--crlf]\n"
              "  kerfcam-cli info JOB            parts, tools and operations in a job\n"
              "  kerfcam-cli about POST          description and settings of a post processor\n"
              "  kerfcam-cli import DRAWING OUT  make a job from a DXF or SVG drawing\n");
    return 2;
}
int main(int argc, char** argv) {
    std::vector<std::string> a(argv + 1, argv + argc), pos; std::string out, err; PostOptions po; bool named = false;
    po.programDir = std::filesystem::absolute(argv[0]).parent_path().u8string();
    for (size_t i = 0; i < a.size(); i++) {
        bool more = i + 1 < a.size();
        if (a[i] == "-o" && more) out = a[++i]; else if (a[i] == "--inch") po.inches = true; else if (a[i] == "--crlf") po.lineEnd = "\r\n";
        else if (a[i] == "--name" && more) { po.outputName = a[++i]; named = true; } else if (a[i] == "--date" && more) po.date = a[++i]; else if (a[i] == "--programdir" && more) po.programDir = a[++i];
        else pos.push_back(a[i]);
    }
    auto fail = [&] { std::fprintf(stderr, "Error: %s\n", err.c_str()); return 1; };
    if (pos.size() == 2 && pos[0] == "info") {
        Job j; if (!loadJob(pos[1], j, err)) return fail();
        Program p = buildProgram(j);
        for (auto& q : j.parts) { std::printf("Part %s: %zu contours, %zu start points, at %.3f, %.3f\n", q.name.c_str(), q.contours.size(), q.starts.size(), q.pos.x, q.pos.y); for (auto& o : q.ops) std::printf("  %s [%s]\n", o.name().c_str(), o.type().c_str()); }
        for (auto& t : j.tools) std::printf("Tool %s [%s]\n", t.label().c_str(), t.type().c_str());
        std::printf("Cut length %.1f mm, rapids %.1f mm, %d pierces, about %.0f s\n", p.cutLength(), p.rapidLength(), p.pierces(), p.seconds(j));
        for (auto& w : p.warnings) std::printf("Warning: %s\n", w.c_str());
        return 0;
    }
    if (pos.size() == 2 && pos[0] == "about") {
        PostInfo i; if (!inspectPost(pos[1], po, i, err)) return fail();
        std::printf("%s\n", i.about.c_str());
        for (auto& v : i.variables) std::printf("Variable %s\n", v.name.c_str());
        for (auto& v : i.toolParams) std::printf("Tool setting %s (%s), default %g\n", v.label.c_str(), v.name.c_str(), v.def);
        return 0;
    }
    if (pos.size() == 3 && pos[0] == "import") {
        Job j; Part p; std::vector<std::string> w; if (!importDrawing(pos[1], {}, p, w, err)) return fail();
        for (auto& s : w) std::printf("Warning: %s\n", s.c_str());
        Box b = p.localBox(); p.pos = {b.w() / 2 + 10, b.h() / 2 + 10}; j.parts.push_back(p); j.tools.push_back(newTool("PlasmaTool")); j.tools[0].p.set("Name", autoToolName(j.tools[0], false));
        // A layer whose outlines all lie inside another layer holds holes, so it is cut on the inside.
        auto holes = [&](const std::string& l) {
            bool any = false;
            for (auto& c : p.contours) if (c.layer == l && c.closed()) {
                bool in = false; for (auto& q : p.contours) in |= q.layer != l && q.closed() && q.contains(c.segs[0].a);
                if (!in) return false;
                any = true;
            }
            return any;
        };
        auto layers = p.layers(); std::stable_partition(layers.begin(), layers.end(), holes);   // holes before outlines
        for (auto& l : layers) { Operation o = newOperation("JetOperation"); o.p.set("ID", j.nextOpId(j.parts[0])); o.p.set("Layer", l); o.p.set("Contour method", holes(l) ? INSIDE_OFFSET : OUTSIDE_OFFSET); o.p.set("Lead in", 5); o.p.set("Lead in type", LEAD_ARC); o.p.set("Name", autoOpName(j, o)); j.parts[0].ops.push_back(o); }
        refreshAll(j); if (!saveJob(pos[2], j, err)) return fail();
        return 0;
    }
    if (pos.size() == 3 && pos[0] == "post") {
        Job j; if (!loadJob(pos[1], j, err)) return fail();
        if (!named) po.outputName = out.empty() ? stem(pos[1]) + ".tap" : baseName(out);
        PostResult r; if (!runPost(pos[2], j, buildProgram(j), po, r, err)) return fail();
        for (auto& w : r.warnings) std::fprintf(stderr, "Warning: %s\n", w.c_str());
        if (out.empty()) { std::fwrite(r.code.data(), 1, r.code.size(), stdout); return 0; }
        if (!writeFile(out, r.code)) { err = "Cannot write " + out; return fail(); }
        return 0;
    }
    return usage();
}
