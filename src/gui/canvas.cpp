#include "canvas.h"

#include <wx/dcbuffer.h>

#include <algorithm>
#include <cmath>

#include "dialogs.h"

using namespace kc;

enum { ID_MENU = 20000 };

Canvas::Canvas(wxWindow* parent, Host& host) : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxWANTS_CHARS), m_host(host) {
    SetBackgroundStyle(wxBG_STYLE_PAINT); SetMinSize({200, 150});
    Bind(wxEVT_PAINT, &Canvas::onPaint, this);
    Bind(wxEVT_SIZE, [this](wxSizeEvent& e) { Refresh(); e.Skip(); });
    for (auto t : {wxEVT_LEFT_DOWN, wxEVT_LEFT_UP, wxEVT_MIDDLE_DOWN, wxEVT_MIDDLE_UP, wxEVT_RIGHT_UP, wxEVT_MOTION, wxEVT_LEFT_DCLICK}) Bind(t, &Canvas::onMouse, this);
    Bind(wxEVT_MOUSEWHEEL, &Canvas::onWheel, this);
    Bind(wxEVT_KEY_DOWN, &Canvas::onKey, this);
    Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) { m_drag = D_NONE; Refresh(); });
}

// ---------------------------------------------------------------- view

wxPoint2DDouble Canvas::toScreen(Pt p, double z) const {
    double x = p.x - view.centre.x, y = p.y - view.centre.y;
    if (view.yaw != 0 || view.pitch != 0) { Pt r = rot({x, y}, view.yaw); x = r.x; y = r.y * std::cos(view.pitch) + z * std::sin(view.pitch); }
    wxSize s = GetClientSize(); return {s.x / 2.0 + x * view.scale, s.y / 2.0 - y * view.scale};
}
Pt Canvas::toWorld(wxPoint p) const {
    wxSize s = GetClientSize(); Pt q{(p.x - s.x / 2.0) / view.scale, (s.y / 2.0 - p.y) / view.scale};
    if (view.yaw != 0 || view.pitch != 0) { q.y /= std::max(0.05, std::cos(view.pitch)); q = rot(q, -view.yaw); }
    return q + view.centre;
}
void Canvas::zoomBox(Box b) {
    if (!b.valid()) return;
    wxSize s = GetClientSize(); double w = std::max(b.w(), 1.0), h = std::max(b.h(), 1.0);
    view.scale = std::clamp(std::min(std::max(50, s.x - 40) / w, std::max(50, s.y - 40) / h), 1e-4, 1e4); view.centre = b.centre(); Refresh();
}
void Canvas::zoomTo(ZoomTarget t) {
    Job& j = m_host.job(); int c = m_host.currentPart();
    if (t == Z_PART && c >= 0) zoomBox(j.partBox(j.parts[c]).grown(5)); else if (t == Z_MATERIAL) zoomBox(j.material()); else if (t == Z_MACHINE) zoomBox(j.machine()); else { Box b = j.box(); zoomBox(b.valid() ? b.grown(5) : j.material()); }
}
void Canvas::zoomBy(double f, wxPoint at) {
    if (at == wxDefaultPosition) at = wxPoint(GetClientSize().x / 2, GetClientSize().y / 2);
    Pt before = toWorld(at); view.scale = std::clamp(view.scale * f, 1e-4, 1e4); view.centre = view.centre + (before - toWorld(at)); Refresh();
}
void Canvas::planView() { view.yaw = view.pitch = 0; Refresh(); }
void Canvas::startZoomWindow() { m_zoomWindow = true; m_measure = false; m_host.hint("Drag a box around the area to zoom to."); }
void Canvas::startMeasure() { m_measure = true; m_measuring = false; m_zoomWindow = false; m_host.hint("Click the point to measure from. Press Escape to stop."); }
void Canvas::cancelTool() { m_zoomWindow = m_measure = m_measuring = false; quickSequence = -1; m_alignStep = 0; m_hoverOk = false; m_host.hint(""); Refresh(); }
void Canvas::setMode(Mode m) {
    m_mode = m; cancelTool(); if (m != M_CONTOURS && !selContours.empty()) { selContours.clear(); rebuildShapes(); } if (m != M_NEST) selParts.clear();
    static const char* h[] = {"Drag to move the view. Shift and drag to tilt it, double-click for the plan view.", "Click an outline to place its cut start. Right-click for options.", "Click an outline to add a holding tab to the selected operation.",
        "Click outlines to select them, Ctrl-click for several. Right-click to move them to another layer.", "Drag parts to place them on the sheet. Right-click to copy, duplicate or array.", "Click a point on the part, then enter where it is on the machine."};
    m_host.hint(h[m]); SetCursor(m == M_PAN ? wxCursor(wxCURSOR_ARROW) : m == M_NEST ? wxCursor(wxCURSOR_SIZING) : wxCursor(wxCURSOR_CROSS)); Refresh();
}
bool Canvas::isLayerHidden(int p, const std::string& l) const { const Job& j = m_host.job(); auto& h = j.source(j.parts[p]).hiddenLayers; return std::find(h.begin(), h.end(), l) != h.end(); }

// ---------------------------------------------------------------- drawing

void Canvas::rebuildShapes() {
    m_shapes.clear(); m_tracks.clear(); m_rapids.clear(); const Job& j = m_host.job(); int cur = m_host.currentPart();
    const Part* curSrc = cur >= 0 ? &j.source(j.parts[cur]) : nullptr;
    for (size_t i = 0; i < j.parts.size(); i++) {
        const Part& p = j.parts[i]; const Part& s = j.source(p);
        for (size_t k = 0; k < s.contours.size(); k++) {
            if (isLayerHidden((int)i, s.contours[k].layer)) continue;
            Contour c = p.place(s.contours[k]); Shape h{(int)i, (int)k, !c.closed(), &s == curSrc && selContours.count((int)k) > 0, {}, {}, c.layer};
            for (auto& g : c.segs) { flatten(g, 0.02, h.pts); h.ends.push_back(g.a); }
            if (h.open && !c.segs.empty()) h.ends.push_back(c.segs.back().b);
            m_shapes.push_back(std::move(h));
        }
    }
    Pt at{0, 0}; int cn = 0;
    for (size_t o = 0; o < program.ops.size(); o++) {
        auto& op = program.ops[o];
        for (auto& c : op.cuts) {
            if (c.path.empty()) continue;
            if (!c.chained) m_rapids.push_back({at, c.first()});
            Track t{op.op, op.part, cn, false, c.kerf, {}}; bool lead = false;
            for (auto& g : c.path) { bool l = g.role == R_LEADIN || g.role == R_LEADOUT || g.role == R_CHAIN; if (l != lead && !t.pts.empty()) { t.lead = lead; m_tracks.push_back(t); t.pts.clear(); } lead = l; flatten(g.seg, 0.02, t.pts); }
            t.lead = lead; m_tracks.push_back(t); at = c.last(); cn++;
        }
        for (auto& h : op.holes) { m_rapids.push_back({at, h.pos}); at = h.pos; }
    }
}
wxBitmap Canvas::snapshotBitmap(int w, int h) {
    wxSize s = GetClientSize(); if (w <= 0) w = s.x; if (h <= 0) h = s.y; wxBitmap b(std::max(1, w), std::max(1, h), 24); wxMemoryDC dc(b); paint(dc, {w, h}); dc.SelectObject(wxNullBitmap); return b;
}
void Canvas::onPaint(wxPaintEvent&) { wxAutoBufferedPaintDC dc(this); paint(dc, GetClientSize()); }

void Canvas::paint(wxDC& dc, wxSize size) {
    Settings& st = settings(); dc.SetBackground(wxBrush(st.colour("ColBackground"))); dc.Clear(); Job& j = m_host.job(); int cur = m_host.currentPart();
    auto pt = [&](Pt p, double z = 0) { auto q = toScreen(p, z); return wxPoint((int)std::lround(std::clamp(q.m_x, -1e6, 1e6)), (int)std::lround(std::clamp(q.m_y, -1e6, 1e6))); };
    std::vector<wxPoint> buf; auto draw = [&](const std::vector<Pt>& v) { buf.clear(); for (auto& p : v) { wxPoint q = pt(p); if (buf.empty() || buf.back() != q) buf.push_back(q); } if (buf.size() == 1) buf.push_back(buf[0]); if (buf.size() > 1) dc.DrawLines((int)buf.size(), buf.data()); };
    auto rect = [&](Box b) { wxPoint q[4] = {pt({b.x1, b.y1}), pt({b.x2, b.y1}), pt({b.x2, b.y2}), pt({b.x1, b.y2})}; dc.DrawPolygon(4, q); };
    if (st.p.flag("ShowMachine")) {
        dc.SetPen(*wxTRANSPARENT_PEN); dc.SetBrush(wxBrush(st.colour("ColMachine"))); rect(j.machine());
        dc.SetBrush(wxBrush(st.colour("ColMachine").ChangeLightness(107))); dc.SetPen(wxPen(st.colour("ColMaterial"), 1)); rect(j.material());
        dc.SetPen(wxPen(wxColour(255, 70, 70), 2)); dc.DrawLine(pt({0, 0}), pt({40 / view.scale, 0})); dc.SetPen(wxPen(wxColour(70, 255, 70), 2)); dc.DrawLine(pt({0, 0}), pt({0, 40 / view.scale}));
    }
    int op = m_host.currentOp(); const Part* src = cur >= 0 ? &j.source(j.parts[cur]) : nullptr;
    auto hot = [&](const Track& t) { return op < 0 || (t.part >= 0 && t.part < (int)j.parts.size() && &j.source(j.parts[t.part]) == src && t.op == op); };
    if (st.p.flag("ShowTrueWidth")) for (auto& t : m_tracks) { wxPen p(st.colour("ColWidth"), std::max(1, (int)std::lround(t.width * view.scale))); p.SetCap(wxCAP_ROUND); p.SetJoin(wxJOIN_ROUND); dc.SetPen(p); draw(t.pts); }
    if (st.p.flag("ShowInput")) for (auto& s : m_shapes) {
        bool en = j.parts[s.part].enabled; wxColour c = !en ? st.colour("ColOther") : s.selected ? st.colour("ColSelected") : s.open ? st.colour("ColOpen") : st.colour("ColClosed");
        bool picked = m_mode == M_NEST && selParts.count(s.part); dc.SetPen(wxPen(picked ? st.colour("ColSelected") : c, s.selected || picked ? 2 : 1));
        if (s.pts.size() == 1 || (s.pts.size() == 2 && dist(s.pts[0], s.pts[1]) < 1e-6)) { wxPoint q = pt(s.pts[0]); dc.DrawLine(q.x - 5, q.y, q.x + 6, q.y); dc.DrawLine(q.x, q.y - 5, q.x, q.y + 6); } else draw(s.pts);
    }
    dc.SetPen(*wxTRANSPARENT_PEN); dc.SetBrush(*wxWHITE_BRUSH);
    if (st.p.flag("ShowSegEnds")) for (auto& s : m_shapes) for (auto& e : s.ends) { wxPoint q = pt(e); dc.DrawRectangle(q.x - 1, q.y - 1, 3, 3); }
    if (st.p.flag("ShowPathEnds")) for (auto& s : m_shapes) if (s.open && s.ends.size() > 1) for (auto& e : {s.ends.front(), s.ends.back()}) dc.DrawCircle(pt(e), 3);
    if (st.p.flag("ShowRapids")) { dc.SetPen(wxPen(st.colour("ColRapid"), 1, wxPENSTYLE_SHORT_DASH)); for (auto& r : m_rapids) dc.DrawLine(pt(r.first), pt(r.second)); }
    if (st.p.flag("ShowToolPaths")) {
        for (auto& t : m_tracks) { wxColour c = st.colour(t.lead ? "ColLead" : "ColToolPath"); if (!hot(t)) c = c.ChangeLightness(55); dc.SetPen(wxPen(c, 1)); draw(t.pts); }
        for (auto& o : program.ops) for (auto& h : o.holes) { dc.SetPen(wxPen(st.colour("ColToolPath"), 1)); dc.SetBrush(*wxTRANSPARENT_BRUSH); wxPoint q = pt(h.pos); dc.DrawCircle(q, 4); dc.DrawLine(q.x - 7, q.y, q.x + 8, q.y); dc.DrawLine(q.x, q.y - 7, q.x, q.y + 8); }
    }
    if (st.p.flag("ShowDirections")) {
        dc.SetPen(*wxTRANSPARENT_PEN); double gap = std::max(20.0, st.p.num("ArrowSpacing", 90)) / view.scale, sz = st.p.num("ArrowSize", 9);
        for (auto& t : m_tracks) { dc.SetBrush(wxBrush(st.colour("ColLead"))); double acc = gap / 2;
            for (size_t i = 1; i < t.pts.size(); i++) { Pt a = t.pts[i - 1], b = t.pts[i]; double L = dist(a, b); while (acc < L) { auto m = toScreen(a + (b - a) * (acc / L)); auto q0 = toScreen(a), q1 = toScreen(b); Pt d = unit(Pt{q1.m_x - q0.m_x, q1.m_y - q0.m_y}), nn = leftOf(d); wxPoint tri[3] = {wxPoint((int)(m.m_x + d.x * sz), (int)(m.m_y + d.y * sz)), wxPoint((int)(m.m_x + nn.x * sz / 2), (int)(m.m_y + nn.y * sz / 2)), wxPoint((int)(m.m_x - nn.x * sz / 2), (int)(m.m_y - nn.y * sz / 2))}; dc.DrawPolygon(3, tri); acc += gap; } acc -= L; } }
    }
    if (st.p.flag("ShowStarts")) {
        int r = std::max(2, st.p.integer("StartSize", 8) / 2); dc.SetFont(wxFontInfo(8)); dc.SetTextForeground(st.colour("ColStart"));
        for (auto& o : program.ops) { int n = 0; for (auto& c : o.cuts) { n++; if (c.path.empty()) continue; bool act = op < 0 || (o.op == op && o.part >= 0 && o.part < (int)j.parts.size() && &j.source(j.parts[o.part]) == src); if (!act) continue; wxPoint q = pt(c.first()); dc.SetPen(*wxTRANSPARENT_PEN); dc.SetBrush(wxBrush(st.colour("ColStart"))); if (!c.chained) dc.DrawCircle(q, r); if (m_mode == M_STARTS) dc.DrawText(wxString::Format("%d", n), q.x + r + 2, q.y - r - 9); } }
    }
    if (src) { dc.SetPen(wxPen(wxColour(255, 180, 60), 3)); dc.SetBrush(*wxTRANSPARENT_BRUSH); for (auto& t : src->tabs) if (op < 0 || (op < (int)src->ops.size() && src->ops[op].id() == t.opId)) dc.DrawCircle(pt(j.parts[cur].place(t.pos)), 5); }
    if (simSeconds >= 0) { Pt p; bool cutting; int c; double total; if (simPosition(simSeconds, p, cutting, c, total)) {
            wxPen dn(wxColour(255, 140, 40), 3); dc.SetPen(dn); for (auto& t : m_tracks) if (t.cut < c) draw(t.pts);
            dc.SetPen(wxPen(*wxWHITE, 1)); dc.SetBrush(wxBrush(cutting ? wxColour(255, 200, 60) : wxColour(120, 120, 140))); wxPoint q = pt(p); dc.DrawCircle(q, 6); dc.DrawLine(q.x - 12, q.y, q.x + 13, q.y); dc.DrawLine(q.x, q.y - 12, q.x, q.y + 13); } }
    if (m_drag == D_BOX || m_drag == D_ZOOM) { dc.SetPen(wxPen(*wxWHITE, 1, wxPENSTYLE_DOT)); dc.SetBrush(*wxTRANSPARENT_BRUSH); dc.DrawRectangle(wxRect(m_down, m_last)); }
    if (m_hoverOk && (m_mode == M_STARTS || m_mode == M_TABS) && !m_measure) { wxPoint q = pt(m_hover); dc.SetPen(wxPen(*wxWHITE, 2)); dc.SetBrush(*wxTRANSPARENT_BRUSH); dc.DrawCircle(q, 5); dc.SetFont(wxFontInfo(10).Bold()); dc.SetTextForeground(*wxWHITE); dc.DrawText(m_mode == M_STARTS ? "S" : "T", m_mouse.x + 12, m_mouse.y + 6); }
    if (m_measure && m_measuring) { Pt b = snapMeasure(toWorld(m_mouse)); dc.SetPen(wxPen(wxColour(255, 230, 90), 1)); dc.DrawLine(pt(m_measureFrom), pt(b)); dc.SetFont(wxFontInfo(10).Bold()); dc.SetTextForeground(wxColour(255, 230, 90)); dc.DrawText(formatValue(dist(m_measureFrom, b), U_LINEAR), m_mouse.x + 14, m_mouse.y + 8); }
    if (j.parts.empty()) { dc.SetFont(wxFontInfo(12)); dc.SetTextForeground(wxColour(205, 180, 180)); wxString s = "Open a DXF or SVG drawing with File > Import drawing"; wxSize e = dc.GetTextExtent(s); dc.DrawText(s, (size.x - e.x) / 2, (size.y - e.y) / 2); }
}

bool Canvas::simPosition(double sec, Pt& p, bool& cutting, int& cut, double& total) const {
    const Job& j = m_host.job(); double t = 0, rapid = std::max(1.0, j.table.num("RapidSpeed", 2000)) / 60; Pt at{0, 0}; bool got = false; int n = 0; cutting = false; cut = 0; p = at;
    auto step = [&](Pt a, std::function<Pt(double)> f, double dur, bool c) { (void)a; if (!got && t + dur >= sec) { p = f(dur > 0 ? (sec - t) / dur : 1); cutting = c; cut = n; got = true; } t += dur; };
    for (auto& o : program.ops) {
        const Tool* tool = o.op >= 0 ? j.tool(j.source(j.parts[o.part]).ops[o.op].p.integer("Tool")) : j.tool(j.cutoff.integer("Tool")); double wait = tool ? tool->p.num("Pierce delay") + tool->p.num("Start delay") + tool->p.num("Preheat time") : 0, end = tool ? tool->p.num("Pause at end of cut") : 0;
        for (auto& c : o.cuts) { if (c.path.empty()) continue; Pt q = c.first(); if (!c.chained) { step(at, [&](double k) { return at + (q - at) * k; }, dist(at, q) / rapid, false); step(q, [&](double) { return q; }, wait, true); }
            for (auto& g : c.path) step(g.seg.a, [&](double k) { return g.seg.at(k); }, g.feed > 0 ? g.seg.length() / g.feed * 60 : 0, true); at = c.last(); if (!c.chained) step(at, [&](double) { return at; }, end, true); n++; }
        for (auto& h : o.holes) { step(at, [&](double k) { return at + (h.pos - at) * k; }, dist(at, h.pos) / rapid, false); at = h.pos; step(at, [&](double) { return at; }, wait + end, true); }
    }
    if (!got) { p = at; cut = n; } total = t; return t > 0;
}

// ---------------------------------------------------------------- picking

int Canvas::partAt(Pt p) const {
    const Job& j = m_host.job(); int best = -1; double area = 1e300;
    for (size_t i = 0; i < j.parts.size(); i++) { Box b = j.partBox(j.parts[i]).grown(3 / view.scale); if (!b.valid() || p.x < b.x1 || p.x > b.x2 || p.y < b.y1 || p.y > b.y2) continue; bool in = false; const Part& s = j.source(j.parts[i]); Pt q = j.parts[i].unplace(p);
        for (auto& c : s.contours) if ((c.closed() && c.contains(q)) || c.nearest(q) < 6 / view.scale) { in = true; break; } double a = b.w() * b.h() * (in ? 1 : 1e6); if (a < area) { area = a; best = (int)i; } }
    return best;
}
int Canvas::contourAt(Pt p, double* dOut) const {
    int cur = m_host.currentPart(); if (cur < 0) return -1; const Job& j = m_host.job(); const Part& s = j.source(j.parts[cur]); Pt q = j.parts[cur].unplace(p); int best = -1; double bd = 8 / view.scale;
    for (size_t i = 0; i < s.contours.size(); i++) { if (isLayerHidden(cur, s.contours[i].layer)) continue; double d = s.contours[i].nearest(q); if (d < bd) { bd = d; best = (int)i; } }
    if (dOut) *dOut = bd;
    return best;
}
int Canvas::startAt(Pt p) const {
    int cur = m_host.currentPart(), op = m_host.currentOp(); double bd = 10 / view.scale; int best = -1; if (cur < 0) return -1; const Job& j = m_host.job();
    for (auto& o : program.ops) { if (o.part < 0 || &j.source(j.parts[o.part]) != &j.source(j.parts[cur]) || o.op != op) continue; for (auto& c : o.cuts) { if (c.start < 0 || c.path.empty()) continue; double d = dist(p, c.first()); const Part& s = j.source(j.parts[cur]); if (c.start < (int)s.starts.size()) d = std::min(d, dist(p, j.parts[o.part].place(s.starts[c.start].pos))); if (d < bd) { bd = d; best = c.start; } } }
    return best;
}
bool Canvas::hoverPoint(Pt p, Pt& local, int& contour, bool corners) const {
    int cur = m_host.currentPart(), op = m_host.currentOp(); if (cur < 0 || op < 0) return false; const Job& j = m_host.job(); const Part& s = j.source(j.parts[cur]); if (op >= (int)s.ops.size() || s.ops[op].type() != "JetOperation") return false;
    std::string layer = s.ops[op].p.str("Layer"); Pt q = j.parts[cur].unplace(p); double bd = 14 / view.scale; int bs = 0; double bt = 0; contour = -1;
    for (size_t i = 0; i < s.contours.size(); i++) { if (s.contours[i].layer != layer || s.contours[i].isPoint()) continue; int k; double t, d = s.contours[i].nearest(q, &k, &t); if (d < bd) { bd = d; contour = (int)i; bs = k; bt = t; } }
    if (contour < 0) return false;
    const Seg& g = s.contours[contour].segs[bs]; local = g.at(bt);
    if (corners) { double snap = settings().p.num("CornerSnap", 2); auto corner = [&](const Seg& a, const Seg& b) { Pt u = a.tangent(1), v = b.tangent(0); return std::fabs(std::atan2(cross(u, v), dot(u, v))) > 0.05; }; auto& sg = s.contours[contour].segs; size_t n = sg.size(); if (n > 1) { if (dist(local, g.a) < snap && corner(sg[(bs + n - 1) % n], g)) local = g.a; else if (dist(local, g.b) < snap && corner(g, sg[(bs + 1) % n])) local = g.b; } }
    return true;
}
Pt Canvas::snapMeasure(Pt p) const {
    double bd = 8 / view.scale; Pt r = p; const Job& j = m_host.job();
    for (auto& part : j.parts) for (auto& c0 : j.source(part).contours) { Contour c = part.place(c0); auto t = [&](Pt q) { double d = dist(p, q); if (d < bd) { bd = d; r = q; } }; for (auto& s : c.segs) { t(s.a); t(s.b); } Pt o; if (c.isCircle(&o)) t(o); }
    return r;
}

// ---------------------------------------------------------------- mouse and keys

void Canvas::onWheel(wxMouseEvent& e) { double n = (double)e.GetWheelRotation() / std::max(1, e.GetWheelDelta()); if (settings().p.flag("ReverseWheel")) n = -n; zoomBy(std::pow(1.2, n), e.GetPosition()); }

void Canvas::onMouse(wxMouseEvent& e) {
    wxPoint p = e.GetPosition(); Pt w = toWorld(p); m_mouse = p; Job& j = m_host.job();
    if (e.LeftDClick()) { planView(); return; }
    if (e.LeftDown() || e.MiddleDown()) {
        SetFocus(); m_down = m_last = p; m_downWorld = w; m_dragged = false;
        if (e.MiddleDown()) m_drag = e.ShiftDown() ? D_ROTATE : D_PAN; else if (m_zoomWindow) m_drag = D_ZOOM; else if (m_measure) { m_measureFrom = snapMeasure(w); m_measuring = true; Refresh(); return; }
        else if (m_mode == M_PAN) m_drag = e.ShiftDown() ? D_ROTATE : D_PAN; else if (e.ShiftDown()) m_drag = D_PAN;
        else if (m_mode == M_NEST) {
            int k = partAt(w);
            if (k < 0) m_drag = D_BOX; else {
                if (e.ControlDown()) { if (!selParts.insert(k).second) selParts.erase(k); } else if (!selParts.count(k)) selParts = {k};
                m_host.selectPart(k); m_dragFrom.clear(); for (int i : selParts) if (!j.parts[i].locked) m_dragFrom.push_back({i, j.parts[i].pos}); m_drag = m_dragFrom.empty() ? D_NONE : D_PARTS;
            }
        } else if (m_mode == M_CONTOURS) m_drag = D_BOX; else m_drag = D_NONE;
        if (!HasCapture()) CaptureMouse();
        Refresh(); return;
    }
    if (e.LeftUp() || e.MiddleUp()) {
        if (HasCapture()) ReleaseMouse(); Drag d = m_drag; m_drag = D_NONE;
        if (d == D_ZOOM) { m_zoomWindow = false; Box b; b.add(m_downWorld); b.add(w); if (m_dragged) zoomBox(b); m_host.hint(""); }
        else if (d == D_PARTS && m_dragged) m_host.jobChanged();
        else if (d == D_BOX && m_dragged) {
            Box b; b.add(m_downWorld); b.add(w);
            if (m_mode == M_NEST) { if (!e.ControlDown()) selParts.clear(); for (size_t i = 0; i < j.parts.size(); i++) if (b.contains(j.partBox(j.parts[i]))) selParts.insert((int)i); }
            else { if (!e.ControlDown()) selContours.clear(); int c = m_host.currentPart(); if (c >= 0) { auto& s = j.source(j.parts[c]); for (size_t i = 0; i < s.contours.size(); i++) if (!isLayerHidden(c, s.contours[i].layer) && b.contains(j.parts[c].place(s.contours[i]).box())) selContours.insert((int)i); } rebuildShapes(); }
        } else if (!m_dragged && e.LeftUp() && d != D_PAN && d != D_ROTATE) click(p, e.ControlDown());
        Refresh(); return;
    }
    if (e.RightUp()) { m_mouse = p; contextMenu(); return; }
    if (e.Dragging() && m_drag != D_NONE) {
        if (!m_dragged && std::abs(p.x - m_down.x) + std::abs(p.y - m_down.y) < 4) return;
        if (m_drag == D_PAN) { Pt a = toWorld(m_last); view.centre = view.centre + (a - w); }
        else if (m_drag == D_ROTATE) { view.yaw += (p.x - m_last.x) * 0.008; view.pitch = std::clamp(view.pitch + (m_last.y - p.y) * -0.008, 0.0, 1.45); }
        else if (m_drag == D_PARTS) {
            if (!m_dragged) m_host.snapshot("Move parts");
            Pt mv = w - m_downWorld; double g = settings().p.flag("SnapGrid") ? settings().p.num("GridSize") : 0;
            if (g > 0) { Pt a = m_dragFrom[0].second + mv; mv = Pt{std::round(a.x / g) * g, std::round(a.y / g) * g} - m_dragFrom[0].second; }
            for (auto& f : m_dragFrom) j.parts[f.first].pos = f.second + mv;
            rebuildShapes(); m_host.moved();
        }
        m_dragged = true; m_last = p; Refresh();
    }
    wxString ex;
    if (m_measure && m_measuring) { Pt b = snapMeasure(w); ex = "Measured " + formatValue(b.x - m_measureFrom.x, U_LINEAR) + ", " + formatValue(b.y - m_measureFrom.y, U_LINEAR); Refresh(); }
    if ((m_mode == M_STARTS || m_mode == M_TABS) && m_drag == D_NONE) { Pt l; int c; bool was = m_hoverOk; m_hoverOk = hoverPoint(w, l, c, m_mode == M_STARTS); if (m_hoverOk) m_hover = j.parts[m_host.currentPart()].place(l); if (was || m_hoverOk) Refresh(); }
    m_host.showCursor(w, ex);
}

void Canvas::click(wxPoint p, bool ctrl) {
    Pt w = toWorld(p); Job& j = m_host.job(); int cur = m_host.currentPart();
    if (m_mode == M_CONTOURS) { int c = contourAt(w); if (!ctrl) selContours.clear(); if (c >= 0 && !selContours.insert(c).second) selContours.erase(c); rebuildShapes(); m_host.hint(wxString::Format("%zu selected", selContours.size())); return; }
    if (m_mode == M_NEST) { if (partAt(w) < 0) selParts.clear(); return; }
    if (m_mode == M_ALIGN) { alignClick(w); return; }
    if (cur < 0 || (m_mode != M_STARTS && m_mode != M_TABS)) return;
    int op = m_host.currentOp(); Part& s = j.source(j.parts[cur]); if (op < 0 || op >= (int)s.ops.size()) { m_host.hint("Select an operation in the Operations list first."); return; }
    if (m_mode == M_STARTS && quickSequence >= 0) {
        int k = startAt(w); if (k < 0) return; m_host.snapshot("Set cut sequence"); std::vector<int> v; int id = s.ops[op].id(); for (size_t i = 0; i < s.starts.size(); i++) if (s.starts[i].opId == id && (int)i != k) v.push_back((int)i);
        std::stable_sort(v.begin(), v.end(), [&](int a, int b) { return s.starts[a].order < s.starts[b].order; }); quickSequence = std::min<int>(quickSequence, (int)v.size()); v.insert(v.begin() + quickSequence, k); for (size_t i = 0; i < v.size(); i++) s.starts[v[i]].order = (int)i;
        s.ops[op].p.set("Optimisation", 0); quickSequence = (quickSequence + 1) % (int)v.size(); m_host.jobChanged(); m_host.hint(wxString::Format("Click start %d of %zu. Press Escape to finish.", quickSequence + 1, v.size())); return;
    }
    Pt l; int c; if (!hoverPoint(w, l, c, m_mode == M_STARTS)) return; int id = s.ops[op].id();
    if (m_mode == M_TABS) {
        if (s.ops[op].p.num("Tab length") <= 0) { double len = 1; if (!askValue(this, "Holding tabs", "Tab length (the uncut gap)", U_LINEAR, &j, len) || len <= 0) return; m_host.snapshot("Add tab"); s.ops[op].p.set("Tab length", len); } else m_host.snapshot("Add tab");
        s.tabs.push_back({l, id}); m_host.jobChanged(); return;
    }
    m_host.snapshot("Move cut start"); StartPoint* sp = nullptr;
    for (auto& x : s.starts) if (x.opId == id) { double bd = 1e300; int bi = -1; for (size_t i = 0; i < s.contours.size(); i++) if (s.contours[i].layer == s.ops[op].p.str("Layer")) { double d = s.contours[i].nearest(x.pos); if (d < bd - 1e-9) { bd = d; bi = (int)i; } } if (bi == c) sp = &x; }
    if (!sp) { StartPoint n; n.opId = id; n.order = (int)s.starts.size(); s.starts.push_back(n); sp = &s.starts.back(); }
    sp->pos = l; m_host.jobChanged();
}

void Canvas::onKey(wxKeyEvent& e) {
    int k = e.GetKeyCode();
    if (k == WXK_ESCAPE) { cancelTool(); return; }
    if (k == WXK_PAGEUP) { zoomBy(1.25); return; } if (k == WXK_PAGEDOWN) { zoomBy(0.8); return; }
    if (k == WXK_DELETE) { if (m_mode == M_CONTOURS) { deleteContours(); return; } if (m_mode == M_NEST) { deleteParts(); return; } }
    if (m_mode == M_NEST) { if (k == WXK_LEFT) { bump(-1, 0); return; } if (k == WXK_RIGHT) { bump(1, 0); return; } if (k == WXK_UP) { bump(0, 1); return; } if (k == WXK_DOWN) { bump(0, -1); return; } }
    if (k == WXK_LEFT || k == WXK_RIGHT || k == WXK_UP || k == WXK_DOWN) { double s = 60 / view.scale; view.centre = view.centre + Pt{k == WXK_LEFT ? -s : k == WXK_RIGHT ? s : 0, k == WXK_DOWN ? -s : k == WXK_UP ? s : 0}; Refresh(); return; }
    e.Skip();
}
void Canvas::bump(int dx, int dy) { if (selParts.empty()) return; Job& j = m_host.job(); m_host.snapshot("Move parts"); double b = settings().p.num("Bump", 1); for (int i : selParts) if (!j.parts[i].locked) j.parts[i].pos = j.parts[i].pos + Pt{dx * b, dy * b}; m_host.jobChanged(); }

// ---------------------------------------------------------------- commands

void Canvas::moveContours(const std::string& layer, bool copy) {
    int cur = m_host.currentPart(); if (cur < 0 || selContours.empty() || layer.empty()) return; m_host.snapshot(copy ? "Copy to layer" : "Move to layer"); Part& s = m_host.job().source(m_host.job().parts[cur]); std::set<int> n;
    for (int i : selContours) if (copy) { Contour c = s.contours[i]; c.layer = layer; n.insert((int)s.contours.size()); s.contours.push_back(c); } else { s.contours[i].layer = layer; n.insert(i); }
    selContours = n; m_host.jobChanged();
}
void Canvas::deleteContours() {
    int cur = m_host.currentPart(); if (cur < 0 || selContours.empty()) return; m_host.snapshot("Delete contours"); Part& s = m_host.job().source(m_host.job().parts[cur]); std::vector<Contour> keep; for (size_t i = 0; i < s.contours.size(); i++) if (!selContours.count((int)i)) keep.push_back(s.contours[i]); s.contours = keep; selContours.clear(); m_host.jobChanged();
}
void Canvas::joinContours(double gap) {
    int cur = m_host.currentPart(); if (cur < 0) return; Part& s = m_host.job().source(m_host.job().parts[cur]); std::vector<Contour> keep, open; for (size_t i = 0; i < s.contours.size(); i++) { bool pick = selContours.empty() || selContours.count((int)i); if (pick && !s.contours[i].closed() && !s.contours[i].isPoint()) open.push_back(s.contours[i]); else keep.push_back(s.contours[i]); }
    if (open.empty()) { wxMessageBox("There are no open contours to join.", "Join open ends", wxOK | wxICON_INFORMATION, this); return; }
    m_host.snapshot("Join open ends"); size_t was = open.size(); auto r = chain(open, gap, false); int closed = 0; for (auto& c : r) closed += c.closed(); keep.insert(keep.end(), r.begin(), r.end()); s.contours = keep; selContours.clear(); m_host.jobChanged();
    m_host.hint(wxString::Format("%zu open contours became %zu, %d of them closed.", was, r.size(), closed));
}
void Canvas::reverseContours() { int cur = m_host.currentPart(); if (cur < 0 || selContours.empty()) return; m_host.snapshot("Reverse contours"); Part& s = m_host.job().source(m_host.job().parts[cur]); for (int i : selContours) s.contours[i] = s.contours[i].reversed(); m_host.jobChanged(); }

void Canvas::copyParts(bool dup) {
    Job& j = m_host.job(); std::vector<int> v(selParts.begin(), selParts.end()); if (v.empty() && m_host.currentPart() >= 0) v = {m_host.currentPart()}; if (v.empty()) return; m_host.snapshot(dup ? "Duplicate" : "Copy"); selParts.clear();
    for (int i : v) { Part n; const Part& o = j.parts[i]; if (dup) { n.name = o.name; n.drawingFile = o.drawingFile; n.mirrorX = o.mirrorX; n.mirrorY = o.mirrorY; n.angle = o.angle; n.copyOf = o.copyOf >= 0 ? o.copyOf : i; } else { n = j.source(o); n.mirrorX = o.mirrorX; n.mirrorY = o.mirrorY; n.angle = o.angle; n.copyOf = -1; n.locked = false; n.name = o.name + " copy"; }
        Box b = j.partBox(o); n.pos = o.pos + Pt{(b.valid() ? b.w() : 0) + 10, 0}; j.parts.push_back(n); selParts.insert((int)j.parts.size() - 1); }
    m_host.selectPart((int)j.parts.size() - 1); m_host.jobChanged();
}
void Canvas::deleteParts() {
    Job& j = m_host.job(); std::vector<int> v(selParts.begin(), selParts.end()); if (v.empty() && m_host.currentPart() >= 0) v = {m_host.currentPart()}; if (v.empty()) return; m_host.snapshot("Delete parts"); for (auto i = v.rbegin(); i != v.rend(); ++i) j.removePart(*i); selParts.clear(); selContours.clear(); m_host.selectPart(std::min(v[0], (int)j.parts.size() - 1)); m_host.jobChanged();
}
void Canvas::arrayDialog() {
    Job& j = m_host.job(); std::vector<int> v(selParts.begin(), selParts.end()); if (v.empty() && m_host.currentPart() >= 0) v = {m_host.currentPart()}; if (v.empty()) return; Box b; for (int i : v) b.add(j.partBox(j.parts[i])); if (!b.valid()) return;
    ArraySpec a; if (!editArray(this, j, b, a)) return; m_host.snapshot("Array parts"); double sx = a.grid ? a.x : b.w() + a.x, sy = a.grid ? a.y : b.h() + a.y;
    for (int r = 0; r < a.rows; r++) for (int c = 0; c < a.cols; c++) { if (!r && !c) continue; Pt mv{c * sx, r * sy}; if (a.offsetRows && r % 2) mv = mv + Pt{a.ox, a.oy}; for (int i : v) { const Part& o = j.parts[i]; Part n; n.name = o.name; n.drawingFile = o.drawingFile; n.mirrorX = o.mirrorX; n.mirrorY = o.mirrorY; n.angle = o.angle; n.copyOf = o.copyOf >= 0 ? o.copyOf : i; n.pos = o.pos + mv; j.parts.push_back(n); } }
    m_host.jobChanged();
}
void Canvas::alignClick(Pt p) {
    int cur = m_host.currentPart(); if (cur < 0) return; Job& j = m_host.job(); Part& part = j.parts[cur]; Pt s = snapMeasure(p), t = s;
    if (!askPoint(this, m_alignStep ? "Second point" : "First point", "Where is this point on the machine?", &j, t)) { m_alignStep = 0; return; }
    if (!m_alignStep) { m_alignLocal = part.unplace(s); m_alignTarget = t; m_alignStep = 1; m_host.hint("Now click a second point, as far from the first as possible."); return; }
    Pt l2 = part.unplace(s), a = part.place(m_alignLocal), b = part.place(l2); if (dist(a, b) < 0.01 || dist(m_alignTarget, t) < 0.01) { wxMessageBox("The two points are too close together.", "Align", wxOK | wxICON_WARNING, this); return; }
    m_host.snapshot("Align"); Pt u = b - a, w = t - m_alignTarget; part.angle -= std::atan2(cross(u, w), dot(u, w)); part.pos = part.pos + (m_alignTarget - part.place(m_alignLocal)); double off = dist(part.place(l2), t); m_alignStep = 0; m_host.jobChanged();
    m_host.hint("Aligned. The second point is within " + formatValue(off, U_LINEAR) + " of where you measured it.");
}
void Canvas::startProperties(int k) {
    int cur = m_host.currentPart(); if (cur < 0) return; Part& s = m_host.job().source(m_host.job().parts[cur]); if (k < 0 || k >= (int)s.starts.size()) return; StartPoint sp = s.starts[k]; int op = m_host.currentOp(); bool noOff = op >= 0 && s.ops[op].p.integer("Contour method") == NO_OFFSET;
    if (!editStart(this, m_host.job(), sp, noOff)) return; m_host.snapshot("Start point properties"); if (sp.order != s.starts[k].order && op >= 0) { int id = sp.opId, from = s.starts[k].order; for (auto& x : s.starts) if (x.opId == id) { if (from < sp.order && x.order > from && x.order <= sp.order) x.order--; else if (from > sp.order && x.order >= sp.order && x.order < from) x.order++; } s.ops[op].p.set("Optimisation", 0); } s.starts[k] = sp; m_host.jobChanged();
}

void Canvas::contextMenu() {
    wxMenu m; Job& j = m_host.job(); int cur = m_host.currentPart(), op = m_host.currentOp(); Pt w = toWorld(m_mouse); Part* s = cur >= 0 ? &j.source(j.parts[cur]) : nullptr; std::vector<std::function<void()>> acts;
    auto add = [&](wxMenu& mm, const wxString& t, bool en, std::function<void()> f, int check = -1) { int id = ID_MENU + (int)acts.size(); acts.push_back(f); auto* it = check >= 0 ? mm.AppendCheckItem(id, t) : mm.Append(id, t); it->Enable(en); if (check >= 0) it->Check(check != 0); };
    if (m_mode == M_STARTS) {
        int k = startAt(w); add(m, "Properties...", k >= 0, [=] { startProperties(k); });
        add(m, "Quick cut sequence", op >= 0, [=] { quickSequence = 0; m_host.hint("Click the starts in the order they should be cut. Press Escape to finish."); });
        add(m, "Reverse cut direction", k >= 0, [=] { m_host.snapshot("Reverse cut direction"); s->starts[k].reverseDir = !s->starts[k].reverseDir; m_host.jobChanged(); }, k >= 0 && s->starts[k].reverseDir);
        bool noOff = op >= 0 && s && s->ops[op].p.integer("Contour method") == NO_OFFSET; add(m, "Reverse cut side", k >= 0 && noOff, [=] { m_host.snapshot("Reverse cut side"); s->starts[k].reverseSide = !s->starts[k].reverseSide; m_host.jobChanged(); }, k >= 0 && s->starts[k].reverseSide);
        add(m, "Corner snap distance...", true, [=] { double v = settings().p.num("CornerSnap", 2); if (askValue(this, "Corner snap", "Snap to corners closer than", U_LINEAR, &m_host.job(), v)) settings().p.set("CornerSnap", v); });
        auto* sub = new wxMenu; int n = 0; if (s && op >= 0) for (size_t i = 0; i < s->ops.size(); i++) if ((int)i != op && s->ops[i].type() == "JetOperation" && s->ops[i].p.str("Layer") == s->ops[op].p.str("Layer")) { n++; add(*sub, U(s->ops[i].name()), true, [=] { m_host.snapshot("Copy start points"); int to = s->ops[op].id(), from = s->ops[i].id(); s->starts.erase(std::remove_if(s->starts.begin(), s->starts.end(), [&](const StartPoint& q) { return q.opId == to; }), s->starts.end()); auto c = s->starts; for (auto q : c) if (q.opId == from) { q.opId = to; s->starts.push_back(q); } m_host.jobChanged(); }); } auto* it = m.AppendSubMenu(sub, "Copy start points from"); it->Enable(n > 0); m.AppendSeparator();
    } else if (m_mode == M_TABS && s) {
        int hit = -1; for (size_t i = 0; i < s->tabs.size(); i++) if (dist(j.parts[cur].place(s->tabs[i].pos), w) < 10 / view.scale) hit = (int)i;
        add(m, "Delete", hit >= 0, [=] { m_host.snapshot("Delete tab"); s->tabs.erase(s->tabs.begin() + hit); m_host.jobChanged(); });
        int id = op >= 0 && op < (int)s->ops.size() ? s->ops[op].id() : -1;
        add(m, "Clear all", op >= 0 && !s->tabs.empty(), [=] { m_host.snapshot("Clear tabs"); s->tabs.erase(std::remove_if(s->tabs.begin(), s->tabs.end(), [&](const Tab& t) { return t.opId == id; }), s->tabs.end()); m_host.jobChanged(); });
        auto lineOf = [=](Pt d) { m_host.snapshot("Line of tabs"); Job& jj = m_host.job(); if (s->ops[op].p.num("Tab length") <= 0) s->ops[op].p.set("Tab length", 1); Seg l = Seg::line(w - d * 1e5, w + d * 1e5); for (auto& c : s->contours) if (c.layer == s->ops[op].p.str("Layer")) for (auto& g : jj.parts[cur].place(c).segs) for (auto& x : intersect(l, g)) s->tabs.push_back({jj.parts[cur].unplace(g.at(x.second)), id}); m_host.jobChanged(); };
        add(m, "Horizontal line", op >= 0, [=] { lineOf({1, 0}); }); add(m, "Vertical line", op >= 0, [=] { lineOf({0, 1}); });
        add(m, "Options...", op >= 0, [=] { double v = s->ops[op].p.num("Tab length", 1); if (askValue(this, "Holding tabs", "Tab length (the uncut gap)", U_LINEAR, &m_host.job(), v)) { m_host.snapshot("Tab length"); s->ops[op].p.set("Tab length", v); m_host.jobChanged(); } }); m.AppendSeparator();
    } else if (m_mode == M_CONTOURS && s) {
        if (selContours.empty()) { int c = contourAt(w); if (c >= 0) { selContours = {c}; rebuildShapes(); Refresh(); } } bool any = !selContours.empty(); auto layers = s->layers();
        for (bool copy : {false, true}) { auto* sub = new wxMenu; add(*sub, "New layer...", true, [=] { wxString n = wxGetTextFromUser("Name for the new layer", "New layer", "", this); if (!n.empty()) moveContours(S(n), copy); }); sub->AppendSeparator(); for (auto& l : layers) add(*sub, U(l), true, [=] { moveContours(l, copy); }); m.AppendSubMenu(sub, copy ? "Copy to layer" : "Move to layer")->Enable(any); }
        add(m, "Delete", any, [=] { deleteContours(); }); add(m, "Reverse direction", any, [=] { reverseContours(); }); add(m, "Join open ends...", true, [=] { double v = 0.1; if (askValue(this, "Join open ends", "Largest gap to close", U_LINEAR, &m_host.job(), v)) joinContours(v); });
        add(m, "Contour properties...", any, [=] { std::map<std::string, int> n; int open = 0; double L = 0; for (int i : selContours) { n[s->contours[i].layer]++; open += !s->contours[i].closed(); L += s->contours[i].length(); } wxString t = wxString::Format("%zu contours selected, %d of them open.\nTotal length ", selContours.size(), open) + formatValue(L, U_LINEAR) + "\n"; for (auto& x : n) t += "\nLayer " + U(x.first) + wxString::Format(": %d", x.second); wxMessageBox(t, "Contour properties", wxOK | wxICON_INFORMATION, this); });
        m.AppendSeparator(); auto sel = [=](std::function<bool(const Contour&)> f) { selContours.clear(); for (size_t i = 0; i < s->contours.size(); i++) if (!isLayerHidden(cur, s->contours[i].layer) && f(s->contours[i])) selContours.insert((int)i); rebuildShapes(); Refresh(); };
        struct Pick { const char* n; std::function<bool(const Contour&)> f; }; for (auto& k : {Pick{"Select all", [](const Contour&) { return true; }}, Pick{"Select all open contours", [](const Contour& c) { return !c.closed(); }}, Pick{"Select all closed contours", [](const Contour& c) { return c.closed(); }}, Pick{"Select all holes", [](const Contour& c) { return c.isPoint() || c.isCircle(); }}}) { auto f = k.f; bool have = std::any_of(s->contours.begin(), s->contours.end(), f); add(m, k.n, have, [=] { sel(f); }); }
        auto* sub = new wxMenu; for (auto& l : layers) add(*sub, U(l), true, [=] { sel([=](const Contour& c) { return c.layer == l; }); }); m.AppendSubMenu(sub, "Select layer"); m.AppendSeparator();
    } else if (m_mode == M_NEST) {
        int k = partAt(w); if (k >= 0 && !selParts.count(k)) { selParts = {k}; m_host.selectPart(k); Refresh(); } bool any = !selParts.empty(); int f = any ? *selParts.begin() : -1;
        add(m, "Copy", any, [=] { copyParts(false); }); add(m, "Duplicate", any, [=] { copyParts(true); }); add(m, "Delete", any, [=] { deleteParts(); }); add(m, "Array...", any, [=] { arrayDialog(); });
        bool en = any && j.parts[f].enabled, lk = any && j.parts[f].locked; add(m, en ? "Disable" : "Enable", any, [=] { m_host.snapshot("Enable parts"); for (int i : selParts) m_host.job().parts[i].enabled = !en; m_host.jobChanged(); }); add(m, lk ? "Unlock" : "Lock", any, [=] { m_host.snapshot("Lock parts"); for (int i : selParts) m_host.job().parts[i].locked = !lk; m_host.jobChanged(false); });
        m.AppendSeparator(); add(m, "Snap to grid", true, [=] { settings().p.set("SnapGrid", !settings().p.flag("SnapGrid")); }, settings().p.flag("SnapGrid")); add(m, "Grid options...", true, [=] { editGrid(this, m_host.job()); }); m.AppendSeparator();
    }
    add(m, m_measure ? "End measuring" : "Measure", true, [=] { if (m_measure) cancelTool(); else startMeasure(); }); m.AppendSeparator();
    add(m, "Zoom in", true, [=] { zoomBy(1.25); }); add(m, "Zoom out", true, [=] { zoomBy(0.8); }); add(m, "Zoom to fit current part", cur >= 0, [=] { zoomTo(Z_PART); }); add(m, "Zoom to fit job", true, [=] { zoomTo(Z_JOB); }); add(m, "Zoom to fit window", true, [=] { startZoomWindow(); }); add(m, "Zoom to fit material", true, [=] { zoomTo(Z_MATERIAL); }); add(m, "Zoom to fit machine", true, [=] { zoomTo(Z_MACHINE); });
    int id = GetPopupMenuSelectionFromUser(m); if (id >= ID_MENU && id - ID_MENU < (int)acts.size()) acts[id - ID_MENU](); Refresh();
}
