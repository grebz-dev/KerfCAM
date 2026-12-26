#include "dialogs.h"

#include <wx/checklst.h>
#include <wx/colordlg.h>
#include <wx/clrpicker.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/dir.h>
#include <wx/filepicker.h>
#include <wx/grid.h>
#include <wx/html/htmlwin.h>
#include <wx/html/htmprint.h>
#include <wx/listctrl.h>
#include <wx/notebook.h>
#include <wx/spinctrl.h>
#include <wx/textdlg.h>

#include <algorithm>
#include <cmath>

#include "form.h"

using namespace kc;

FormDialog::FormDialog(wxWindow* parent, const wxString& title, bool tabs) : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER) {
    m_main = new wxBoxSizer(wxVERTICAL); SetSizer(m_main); if (tabs) { m_book = new wxNotebook(this, wxID_ANY); m_main->Add(m_book, 1, wxEXPAND | wxALL, 6); }
    Bind(wxEVT_BUTTON, [this](wxCommandEvent& e) { if (storeAll()) e.Skip(); }, wxID_OK);
}
Form& FormDialog::page(const wxString& name, Props* p, const Job* job) {
    auto* w = new wxPanel(m_book ? (wxWindow*)m_book : this); if (m_book) m_book->AddPage(w, name); else m_main->Add(w, 1, wxEXPAND);
    m_forms.push_back(std::make_unique<Form>(w, p, job)); return *m_forms.back();
}
void FormDialog::select(int i) { if (m_book && i >= 0 && i < (int)m_book->GetPageCount()) m_book->ChangeSelection(i); }
bool FormDialog::storeAll() {
    for (size_t i = 0; i < m_forms.size(); i++) { wxString err; if (!m_forms[i]->store(err)) { select((int)i); wxMessageBox(err, GetTitle(), wxOK | wxICON_WARNING, this); return false; } }
    return true;
}
bool FormDialog::run() {
    m_main->Add(CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, 6); if (m_book && m_book->GetPageCount() > 5) m_book->SetMinSize(FromDIP(wxSize(680, -1))); GetSizer()->SetSizeHints(this); CentreOnParent(); return ShowModal() == wxID_OK;
}
static wxArrayString items(std::initializer_list<const char*> l) { wxArrayString a; for (auto s : l) a.Add(s); return a; }
static UnitKind unitOf(int sc) { switch (sc) { case 0: return U_LINEAR; case 1: return U_FEED; case 2: return U_ANGLE; case 3: return U_TIME; case 5: return U_PERCENT; case 7: return U_INT; default: return U_NONE; } }

bool askValue(wxWindow* parent, const wxString& title, const wxString& label, UnitKind u, const Job* job, double& v) { Props p; p.set("v", v); FormDialog d(parent, title, false); auto* t = d.page("", &p, job).value(label, "v", u); t->SetFocus(); t->SelectAll(); if (!d.run()) return false; v = p.num("v"); return true; }
bool askPoint(wxWindow* parent, const wxString& title, const wxString& text, const Job* job, Pt& q) { Props p; p.set("x", q.x); p.set("y", q.y); FormDialog d(parent, title, false); auto& f = d.page("", &p, job); f.note(text); f.value("X", "x", U_LINEAR); f.value("Y", "y", U_LINEAR); if (!d.run()) return false; q = {p.num("x"), p.num("y")}; return true; }

bool editArray(wxWindow* parent, const Job& job, const Box& b, ArraySpec& a) {
    Props p; p.set("cols", a.cols); p.set("rows", a.rows); p.set("mode", 0); p.set("x", a.x); p.set("y", a.y); p.set("off", 0); p.set("ox", b.w() / 2); p.set("oy", 0); Box m = job.material(); p.set("X1", m.x1); p.set("Y1", m.y1); p.set("X2", m.x2); p.set("Y2", m.y2);
    FormDialog d(parent, "Array parts", false); auto& f = d.page("", &p, &job); auto* cols = f.value("Columns", "cols", U_INT); auto* rows = f.value("Rows", "rows", U_INT);
    f.heading("Spacing"); auto* mode = f.choice("Measured as", "mode", items({"Gap between parts", "Grid spacing"})); auto* gx = f.value("X spacing", "x", U_LINEAR); auto* gy = f.value("Y spacing", "y", U_LINEAR); f.check("Offset even rows", "off"); f.value("X offset", "ox", U_LINEAR); f.value("Y offset", "oy", U_LINEAR);
    f.heading("Area to fill"); auto* x1 = f.value("X1", "X1", U_LINEAR); auto* y1 = f.value("Y1", "Y1", U_LINEAR); auto* x2 = f.value("X2", "X2", U_LINEAR); auto* y2 = f.value("Y2", "Y2", U_LINEAR);
    mode->Bind(wxEVT_CHOICE, [&](wxCommandEvent&) { double x = 0, y = 0; parseValue(gx->GetValue(), U_LINEAR, &job, x); parseValue(gy->GetValue(), U_LINEAR, &job, y); int s = mode->GetSelection() ? 1 : -1; gx->SetValue(formatValue(x + s * b.w(), U_LINEAR)); gy->SetValue(formatValue(y + s * b.h(), U_LINEAR)); });
    f.button("Fit to area", [&] { double v[6] = {}; wxTextCtrl* c[6] = {gx, gy, x1, y1, x2, y2}; for (int i = 0; i < 6; i++) if (!parseValue(c[i]->GetValue(), U_LINEAR, &job, v[i])) return; double sx = mode->GetSelection() ? v[0] : v[0] + b.w(), sy = mode->GetSelection() ? v[1] : v[1] + b.h(); if (sx <= 0 || sy <= 0) return;
        cols->SetValue(wxString::Format("%d", std::max(1, (int)std::floor((v[4] - std::max(v[2], b.x1) - b.w()) / sx + 1e-6) + 1))); rows->SetValue(wxString::Format("%d", std::max(1, (int)std::floor((v[5] - std::max(v[3], b.y1) - b.h()) / sy + 1e-6) + 1))); });
    if (!d.run()) return false;
    a.cols = std::clamp(p.integer("cols"), 1, 500); a.rows = std::clamp(p.integer("rows"), 1, 500); a.grid = p.integer("mode") == 1; a.x = p.num("x"); a.y = p.num("y"); a.offsetRows = p.flag("off"); a.ox = p.num("ox"); a.oy = p.num("oy"); return true;
}
static const wxArrayString& leadNames() { static wxArrayString a = items({"None", "Arc", "Tangent", "Perpendicular"}); return a; }
static std::vector<std::pair<wxString, std::string>> snippets(const Job& j, const wxString& none = "None") { std::vector<std::pair<wxString, std::string>> r{{none, "-1"}}; for (auto& t : j.tools) if (t.isSnippet()) r.push_back({U(t.name()), std::to_string(t.number())}); return r; }

bool editStart(wxWindow* parent, const Job& job, StartPoint& sp, bool noOffset) {
    Props p; p.set("own", !sp.useOpLeads); p.set("lit", sp.leadInType); p.set("li", sp.leadIn); p.set("lot", sp.leadOutType); p.set("lo", sp.leadOut); p.set("rd", sp.reverseDir); p.set("rs", sp.reverseSide); p.set("no", sp.noOvercut); p.set("sn", std::to_string(sp.snippet)); p.set("ord", sp.order + 1); p.set("x", sp.pos.x); p.set("y", sp.pos.y);
    FormDialog d(parent, "Start point properties", false); auto& f = d.page("", &p, &job); f.heading("Leads"); auto* own = f.check("Use different leads from the operation", "own"); std::vector<wxWindow*> w{f.choice("Lead in", "lit", leadNames()), f.value("Lead in size", "li", U_LINEAR), f.choice("Lead out", "lot", leadNames()), f.value("Lead out size", "lo", U_LINEAR), f.pick("Code snippet", "sn", snippets(job))};
    auto upd = [&] { for (auto* x : w) x->Enable(own->GetValue()); }; upd(); own->Bind(wxEVT_CHECKBOX, [&](wxCommandEvent&) { upd(); });
    f.heading("Cut"); f.check("Reverse cut direction", "rd"); f.check("Reverse cut side", "rs")->Enable(noOffset); f.check("No overcut here", "no"); f.value("Position in the cutting order", "ord", U_INT); if (!d.run()) return false;
    sp.useOpLeads = !p.flag("own"); sp.leadInType = p.integer("lit"); sp.leadIn = p.num("li"); sp.leadOutType = p.integer("lot"); sp.leadOut = p.num("lo"); sp.reverseDir = p.flag("rd"); sp.reverseSide = p.flag("rs"); sp.noOvercut = p.flag("no"); sp.snippet = p.integer("sn", -1); sp.order = std::max(0, p.integer("ord") - 1); return true;
}
bool editGrid(wxWindow* parent, const Job& job) { Props p = settings().p; FormDialog d(parent, "Grid options", false); auto& f = d.page("", &p, &job); f.check("Snap to grid", "SnapGrid"); f.value("Grid size", "GridSize", U_LINEAR); f.value("Arrow key movement", "Bump", U_LINEAR, 1); if (!d.run()) return false; settings().p = p; settings().save(); return true; }

const PostInfo& currentPostInfo(bool reload) {
    static PostInfo info; static std::string was = "\n"; std::string p = settings().postPath();
    if (reload || p != was) { was = p; info = {}; if (!p.empty()) { PostOptions o; o.programDir = settings().programDir(); std::string err; if (!inspectPost(p, o, info, err)) info.about = "This post processor cannot be read:\n" + err; } }
    return info;
}

// ---------------------------------------------------------------- tools

static const std::vector<std::pair<wxString, std::string>> kToolTypes{{"Plasma cutter", "PlasmaTool"}, {"Oxy-fuel torch", "FlameTool"}, {"Waterjet", "WaterTool"}, {"Laser", "LaserTool"}, {"Plate marker", "MarkerTool"}};

static bool toolDialog(wxWindow* parent, Job& job, Tool& t, bool isNew, int self) {
    for (;;) {
        std::string ty = t.type(); FormDialog d(parent, isNew ? "New tool" : "Edit tool", !t.isSnippet()); bool again = false;
        if (t.isSnippet()) { auto& f = d.page("", &t.p, &job); f.text("Name", "Name"); f.memo("Code to insert", "Code", true, 180); return d.run(); }
        bool autoName = isNew || t.name() == autoToolName(t, settings().inch()); Props ex; ex.set("auto", autoName); wxChoice* type; std::vector<std::pair<std::string, wxCheckBox*>> push;
        {
            auto& f = d.page("Tool", &t.p, &job); type = f.pick("Type", "Type", kToolTypes); auto* name = f.text("Name", "Name"); f.use(&ex); auto* an = f.check("Name the tool automatically", "auto"); f.use(&t.p); name->Enable(!autoName); an->Bind(wxEVT_CHECKBOX, [=](wxCommandEvent&) { name->Enable(!an->GetValue()); });
            f.value("Tool number", "Tool number", U_INT); f.heading("Cutting");
            if (ty == "MarkerTool") f.value("Diameter", "Diameter", U_LINEAR); else f.value("Kerf width", "Kerf width", U_LINEAR);
            f.value("Feed rate", "Feed rate", U_FEED); if (ty == "MarkerTool") f.value("Start delay", "Start delay", U_TIME); else { if (ty == "FlameTool") f.value("Preheat time", "Preheat time", U_TIME); f.value("Pierce delay", "Pierce delay", U_TIME); f.value("Pierce height", "Pierce height", U_LINEAR); }
            f.value("Plunge rate", "Plunge rate", U_FEED); f.value(ty == "MarkerTool" ? "Marking height" : "Cut height", "Cut height", U_LINEAR); f.value("Pause at end of cut", "Pause at end of cut", U_TIME); if (ty == "WaterTool" || ty == "LaserTool") f.value("Power", "Power", U_NONE, 100);
            bool head = false; for (auto& q : currentPostInfo().toolParams) if (q.toolType == ty) { if (!head) f.heading("Settings used by the post processor"); head = true; f.use(&t.custom); if (!t.custom.count(q.name)) t.custom.set(q.name, q.def); f.value(U(q.label), q.name, unitOf(q.unit), q.def); } f.use(&t.p);
            if (!isNew) { f.heading("When this tool changes"); int used = 0; for (auto& p : job.parts) for (auto& o : p.ops) used += o.p.count("Tool") && o.p.integer("Tool") == t.number(); Props* e = &ex; f.use(e); e->set("upd", 0); auto* c = f.check(wxString::Format("Also set the feed rate of the %d operations that use it", used), "upd"); c->Enable(used > 0); f.use(&t.p); }
        }
        if (ty != "MarkerTool") { auto& f = d.page("Piercing", &t.p, &job); f.choice("Lead in type", "Pierce type", items({"Normal", "Wiggle", "Moving pierce"})); f.value("Wiggle length", "Wiggle length", U_LINEAR); f.note("The pierce type is kept in the job file. The .tap output does not use it yet."); }
        d.page("Notes", &t.p, &job).memo("", "Comment", false, 200);
        type->Bind(wxEVT_CHOICE, [&](wxCommandEvent&) { if (d.storeAll()) { again = true; d.EndModal(wxID_RETRY); } });
        bool ok = d.run(); if (again) { Tool n = newTool(t.type()); for (auto& kv : n.p) if (!t.p.count(kv.first)) t.p[kv.first] = kv.second; if (ex.flag("auto")) t.p.set("Name", autoToolName(t, settings().inch())); continue; }
        if (!ok) return false;
        if (ex.flag("auto")) t.p.set("Name", autoToolName(t, settings().inch()));
        for (size_t i = 0; i < job.tools.size(); i++) if ((int)i != self && job.tools[i].number() == t.number()) { wxMessageBox(wxString::Format("Tool number %d is already used by another tool.", t.number()), "Tool", wxOK | wxICON_WARNING, parent); t.p.set("Tool number", job.nextToolNumber()); again = true; }
        if (t.kerf() < 0 || t.p.num("Feed rate") <= 0) { wxMessageBox("The kerf width cannot be negative and the feed rate must be above zero.", "Tool", wxOK | wxICON_WARNING, parent); again = true; }
        if (again) continue;
        if (ex.flag("upd") && self >= 0) { int was = job.tools[self].number(); for (auto& p : job.parts) for (auto& o : p.ops) if (o.p.count("Tool") && o.p.integer("Tool") == was) { o.p.set("Feed rate", t.p.num("Feed rate")); o.p.set("Plunge rate", t.p.num("Plunge rate")); } }
        return true;
    }
}
bool editTool(wxWindow* parent, Job& job, int i) {
    if (i < 0 || i >= (int)job.tools.size()) return false; Tool t = job.tools[i]; if (!toolDialog(parent, job, t, false, i)) return false; int was = job.tools[i].number(); std::vector<std::pair<Operation*, bool>> autoNamed; for (auto& p : job.parts) for (auto& o : p.ops) autoNamed.push_back({&o, o.name() == autoOpName(job, o)});
    job.tools[i] = t; if (t.number() != was) for (auto& p : job.parts) for (auto& o : p.ops) if (o.p.count("Tool") && o.p.integer("Tool") == was) o.p.set("Tool", t.number()); for (auto& a : autoNamed) if (a.second) a.first->p.set("Name", autoOpName(job, *a.first)); return true;
}
int addTool(wxWindow* parent, Job& job, bool snippet) { Tool t = newTool(snippet ? "CodeTool" : "PlasmaTool"); t.p.set("Tool number", job.nextToolNumber(snippet)); if (snippet) t.p.set("Name", "Code snippet"); if (!toolDialog(parent, job, t, true, -1)) return -1; job.tools.push_back(t); return (int)job.tools.size() - 1; }

bool editToolTable(wxWindow* parent, Job& job) {
    struct Col { const char* label; const char* key; UnitKind u; }; static const std::vector<Col> cols{{"Number", "Tool number", U_INT}, {"Name", "Name", U_NONE}, {"Type", "Type", U_NONE}, {"Kerf width", "Kerf width", U_LINEAR}, {"Feed rate", "Feed rate", U_FEED}, {"Pierce delay", "Pierce delay", U_TIME}, {"Pierce height", "Pierce height", U_LINEAR}, {"Plunge rate", "Plunge rate", U_FEED}, {"Cut height", "Cut height", U_LINEAR}, {"End pause", "Pause at end of cut", U_TIME}};
    std::vector<int> rows; for (size_t i = 0; i < job.tools.size(); i++) if (!job.tools[i].isSnippet()) rows.push_back((int)i);
    wxDialog d(parent, wxID_ANY, "Tool table", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER); auto* s = new wxBoxSizer(wxVERTICAL); auto* g = new wxGrid(&d, wxID_ANY, wxDefaultPosition, d.FromDIP(wxSize(900, 340))); g->CreateGrid((int)rows.size(), (int)cols.size()); g->HideRowLabels();
    auto keyFor = [&](const Tool& t, const Col& c) { return std::string(t.isMarker() && std::string(c.key) == "Kerf width" ? "Diameter" : c.key); };
    for (size_t c = 0; c < cols.size(); c++) { g->SetColLabelValue((int)c, cols[c].label); for (size_t r = 0; r < rows.size(); r++) { auto& t = job.tools[rows[r]]; std::string k = keyFor(t, cols[c]); if (c == 2) { wxString n = U(t.type()); for (auto& x : kToolTypes) if (x.second == t.type()) n = x.first; g->SetCellValue((int)r, (int)c, n); g->SetReadOnly((int)r, (int)c); } else if (c == 1) g->SetCellValue((int)r, (int)c, U(t.name())); else if (t.p.count(k)) g->SetCellValue((int)r, (int)c, formatValue(t.p.num(k), cols[c].u)); else g->SetReadOnly((int)r, (int)c); } }
    g->AutoSizeColumns(); s->Add(g, 1, wxEXPAND | wxALL, 6); s->Add(d.CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, 6); d.SetSizerAndFit(s);
    std::vector<Tool> out; d.Bind(wxEVT_BUTTON, [&](wxCommandEvent& e) { g->SaveEditControlValue(); out = job.tools; for (size_t r = 0; r < rows.size(); r++) for (size_t c = 0; c < cols.size(); c++) { if (c == 2 || g->IsReadOnly((int)r, (int)c)) continue; auto& t = out[rows[r]]; wxString v = g->GetCellValue((int)r, (int)c); std::string k = keyFor(t, cols[c]); if (c == 1) { t.p.set("Name", S(v)); continue; } double x; wxString err; if (!parseValue(v, cols[c].u, &job, x, &err)) { g->GoToCell((int)r, (int)c); wxMessageBox(err, "Tool table", wxOK | wxICON_WARNING, &d); return; } if (v != formatValue(t.p.num(k), cols[c].u)) t.p.set(k, x); }
        for (size_t a = 0; a < out.size(); a++) for (size_t b = a + 1; b < out.size(); b++) if (out[a].number() == out[b].number()) { wxMessageBox(wxString::Format("Two tools are numbered %d.", out[a].number()), "Tool table", wxOK | wxICON_WARNING, &d); return; } e.Skip(); }, wxID_OK);
    if (d.ShowModal() != wxID_OK) return false;
    std::map<int, int> ren; for (size_t i = 0; i < out.size(); i++) ren[job.tools[i].number()] = out[i].number(); for (auto& p : job.parts) for (auto& o : p.ops) if (o.p.count("Tool")) { auto r = ren.find(o.p.integer("Tool")); if (r != ren.end()) o.p.set("Tool", r->second); } job.tools = out; return true;
}

// ---------------------------------------------------------------- operations

static std::vector<std::pair<wxString, std::string>> toolChoices(const Job& j) { std::vector<std::pair<wxString, std::string>> r; for (auto& t : j.tools) if (!t.isSnippet()) r.push_back({U(t.label()), std::to_string(t.number())}); return r; }
static std::vector<std::pair<wxString, std::string>> ruleChoices(const Job& j) { std::vector<std::pair<wxString, std::string>> r{{"None", ""}}; for (auto& s : j.ruleSets) r.push_back({U(s.name), s.name}); return r; }

bool editOperation(wxWindow* parent, Job& job, int partIdx, Operation& op, bool isNew, std::function<void()> tabs) {
    const Part& part = job.source(job.parts[partIdx]); Operation o = op; std::string ty = o.type(); bool wasAuto = isNew || o.name().empty() || o.name() == autoOpName(job, o); Props ex; ex.set("auto", wasAuto);
    std::vector<std::pair<wxString, std::string>> layers; for (auto& l : part.layers()) layers.push_back({U(l), l});
    auto naming = [&](Form& f) { f.use(&ex); auto* a = f.check("Name the operation automatically", "auto"); f.use(&o.p); auto* n = f.text("Name", "Name"); n->Enable(!wasAuto); a->Bind(wxEVT_CHECKBOX, [=](wxCommandEvent&) { n->Enable(!a->GetValue()); }); };
    auto finish = [&](FormDialog& d) { if (!d.run()) return false; if (ex.flag("auto")) o.p.set("Name", autoOpName(job, o)); op = o; return true; };
    if (ty == "JetOperation") {
        FormDialog d(parent, "Jet cut", true);
        auto& f = d.page("Basic", &o.p, &job); f.choice("Contour method", "Contour method", items({"Inside offset", "Outside offset", "No offset"})); f.pick("Layer", "Layer", layers);
        auto tc = toolChoices(job); auto* tool = new wxChoice(f.page(), wxID_ANY); auto fill = [tool, &job](int n) { tool->Clear(); for (auto& t : job.tools) if (!t.isSnippet()) { tool->Append(U(t.label()), (void*)(intptr_t)t.number()); if (t.number() == n) tool->SetSelection(tool->GetCount() - 1); } if (tool->GetSelection() < 0 && tool->GetCount()) tool->SetSelection(0); }; fill(o.p.integer("Tool"));
        auto* more = new wxButton(f.page(), wxID_ANY, "...", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT); more->SetToolTip("Edit this tool"); f.add("Tool", tool, more); auto num = [tool] { return tool->GetSelection() < 0 ? 0 : (int)(intptr_t)tool->GetClientData(tool->GetSelection()); };
        auto* feed = f.value("Feed rate", "Feed rate", U_FEED); auto setFeed = [&job, feed, num] { if (auto* t = job.tool(num())) feed->SetValue(formatValue(t->p.num("Feed rate"), U_FEED)); }; if (isNew) setFeed();
        tool->Bind(wxEVT_CHOICE, [=](wxCommandEvent&) { setFeed(); }); more->Bind(wxEVT_BUTTON, [&, num, fill, setFeed](wxCommandEvent&) { for (size_t i = 0; i < job.tools.size(); i++) if (job.tools[i].number() == num()) { if (editTool(&d, job, (int)i)) { fill(job.tools[i].number()); setFeed(); } return; } });
        f.onStore([&, num](wxString& e) { if (!num()) { e = "Add a tool first."; return false; } o.p.set("Tool", num()); if (auto* t = job.tool(num())) o.p.set("Plunge rate", t->p.num("Plunge rate")); return true; });
        f.value("Max chain length", "Max chain length", U_LINEAR); f.value("Overcut", "Overcut", U_LINEAR); f.check("Offset open paths", "Offset open paths"); f.use(&ex); ex.set("rev", !o.p.flag("Reverse cut direction", true)); f.check("Reverse cut direction", "rev"); f.onStore([&](wxString&) { o.p.set("Reverse cut direction", !ex.flag("rev")); return true; }); f.use(&o.p);
        f.heading("Leads"); f.choice("Lead in", "Lead in type", leadNames()); f.value("Lead in size", "Lead in", U_LINEAR); f.choice("Lead out", "Lead out type", leadNames()); f.value("Lead out size", "Lead out", U_LINEAR); f.check("Leads on open paths", "Leadins on open paths"); f.pick("Use code snippet", "CodeSnip", snippets(job));
        auto& g = d.page("Cut path", &o.p, &job); g.heading("Order of cuts"); g.choice("Optimise", "Optimisation", items({"By hand", "Automatically"}), 1); g.choice("Start position", "Start position", items({"Bottom left", "Bottom right", "Top left", "Top right", "Centre"})); g.choice("Cutting rules", "Cutting rules", items({"All inside first", "Shortest path", "Keep parts together", "Minimise thermal distortion"})); g.value("Preferred distance between cuts", "Preferred distance", U_LINEAR, 50); g.slider("Cut direction", "Cut direction", "Vertical", "Horizontal");
        g.onStore([&](wxString&) { o.p.set("Minimise thermal distortion", o.p.integer("Cutting rules") == MINIMISE_DISTORTION); return true; });
        g.heading("Corners"); g.choice("Loop sharp corners", "Loop corners", items({"None", "Triangle", "Arc"})); g.slider("Loop size", "Loop size", "Small", "Large", 1, 4); g.value("Only corners sharper than", "Angle threshold", U_ANGLE, 0.9);
        g.heading("Extras"); g.pick("Path rules", "Path rules", ruleChoices(job)); g.value("Holding tab length", "Tab length", U_LINEAR, 0);
        if (tabs) g.button("Place holding tabs", [&] { if (d.storeAll()) { d.EndModal(wxID_APPLY); } });
        auto& n = d.page("Notes", &o.p, &job); naming(n); n.memo("Comment written to the output", "Comment", false, 160);
        bool ok = finish(d); if (!ok && d.GetReturnCode() == wxID_APPLY) { if (ex.flag("auto")) o.p.set("Name", autoOpName(job, o)); op = o; ok = true; tabs(); }
        return ok;
    }
    FormDialog d(parent, ty == "DrillOperation" ? "Drill" : ty == "CodeOperation" ? "Insert code" : ty == "PostVarOperation" ? "Set post variable" : "Move to", false); auto& f = d.page("", &o.p, &job);
    if (ty == "DrillOperation") { f.pick("Layer", "Layer", layers); f.pick("Tool", "Tool", toolChoices(job)); f.value("Smallest hole to drill", "Min hole size", U_LINEAR); f.value("Largest hole to drill", "Max hole size", U_LINEAR); f.choice("Start position", "Start position", items({"Bottom left", "Bottom right", "Top left", "Top right", "Centre"})); f.slider("Path direction", "Cut direction", "Vertical", "Horizontal"); f.note("Points and circles in this size range are pierced at their centre."); }
    else if (ty == "CodeOperation") { f.pick("Code snippet", "CodeSnip", snippets(job, "Use the code below")); f.memo("Code", "Code", true, 160); }
    else if (ty == "PostVarOperation") { auto& v = currentPostInfo().variables; wxArrayString n; for (auto& x : v) n.Add(U(x.name)); auto* c = new wxComboBox(f.page(), wxID_ANY, U(o.p.str("Variable")), wxDefaultPosition, f.page()->FromDIP(wxSize(200, -1)), n); f.add("Variable", c); f.onStore([&, c](wxString& e) { if (c->GetValue().empty()) { e = "Choose a variable."; return false; } o.p.set("Variable", S(c->GetValue())); return true; }); f.text("Value", "Value"); f.note("The variables listed are the ones the current post processor offers. Values are in millimetres unless you add a unit."); }
    else { f.heading("Position"); for (auto a : {"X", "Y", "Z"}) { f.check(wxString("Move ") + a, std::string("Use") + a); f.value(a, a, U_LINEAR); } f.check("Relative to the current position", "Relative"); f.choice("Move Z", "Z order", items({"Before X and Y", "After X and Y", "At the same time"})); f.heading("Speed"); f.check("Move at a feed rate instead of rapid", "Use feed"); f.value("Feed rate", "Feed rate", U_FEED); }
    f.heading("Name"); naming(f); return finish(d);
}

// ---------------------------------------------------------------- path rules

static const std::vector<std::pair<wxString, std::string>> kRules{{"At the start of a cut", "PathRuleOnStart"}, {"Before the end of a cut", "PathRuleBeforeEnd"}, {"On the lead in", "PathRuleLeadIn"}, {"On the lead out", "PathRuleLeadOut"}, {"On small circles", "PathRuleOnCircle"}, {"On small shapes", "PathRuleOnShape"}, {"On small arcs", "PathRuleOnArc"}, {"Near inside corners", "PathRuleInsideCorner"}, {"Near outside corners", "PathRuleOutsideCorner"}, {"Near any corner", "PathRuleCorner"}};
static wxString ruleName(const std::string& c) { for (auto& r : kRules) if (r.second == c) return r.first; return U(c); }
static bool editRule(wxWindow* parent, const Job& job, PathRule& r) {
    PathRule x = r; x.p.set("pct", x.p.num("Feed rate", 1)); FormDialog d(parent, "Path rule", false); auto& f = d.page("", &x.p, &job); f.pick("Applies", "Class", kRules); f.check("Enabled", "Enabled", true); f.value("Distance", "Distance", U_LINEAR); f.value("Smaller than", "Smaller than", U_LINEAR); f.check("Include the lead out", "Include leadout"); f.heading("What to do"); f.value("Feed rate, percent of normal", "pct", U_PERCENT, 1); f.pick("Code at the start", "Start code", snippets(job)); f.pick("Code at the end", "End code", snippets(job));
    if (!d.run()) return false; x.p.set("Feed rate", x.p.num("pct")); x.p.erase("pct"); r = x; return true;
}
bool editPathRules(wxWindow* parent, Job& job) {
    std::vector<RuleSet> sets = job.ruleSets; wxDialog d(parent, wxID_ANY, "Path rules", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER); auto* v = new wxBoxSizer(wxVERTICAL); auto* h = new wxBoxSizer(wxHORIZONTAL); auto* ls = new wxListBox(&d, wxID_ANY, wxDefaultPosition, d.FromDIP(wxSize(180, 240))); auto* lr = new wxListBox(&d, wxID_ANY, wxDefaultPosition, d.FromDIP(wxSize(330, 240))); h->Add(ls, 1, wxEXPAND | wxALL, 6); h->Add(lr, 2, wxEXPAND | wxALL, 6); v->Add(h, 1, wxEXPAND);
    auto rules = [&] { lr->Clear(); int s = ls->GetSelection(); if (s >= 0) for (auto& r : sets[s].rules) lr->Append(ruleName(r.cls()) + ": " + formatValue(r.p.num("Feed rate", 1), U_PERCENT) + (r.enabled() ? "" : " (off)")); }; auto all = [&](int s) { ls->Clear(); for (auto& x : sets) ls->Append(U(x.name)); if (s >= 0 && s < (int)sets.size()) ls->SetSelection(s); rules(); };
    auto* b = new wxBoxSizer(wxHORIZONTAL); auto btn = [&](const wxString& t, std::function<void()> f) { auto* x = new wxButton(&d, wxID_ANY, t); b->Add(x, 0, wxALL, 4); x->Bind(wxEVT_BUTTON, [f](wxCommandEvent&) { f(); }); };
    auto rename = [&](std::map<std::string, std::string> m) { for (auto& p : job.parts) for (auto& o : p.ops) if (m.count(o.p.str("Path rules"))) o.p.set("Path rules", m[o.p.str("Path rules")]); }; std::map<std::string, std::string> renamed;
    btn("New set", [&] { wxString n = wxGetTextFromUser("Name for the set of rules", "Path rules", "", &d); if (!n.empty()) { sets.push_back({S(n), {}}); all((int)sets.size() - 1); } }); btn("Delete set", [&] { int s = ls->GetSelection(); if (s >= 0) { sets.erase(sets.begin() + s); all(0); } });
    btn("Add rule", [&] { int s = ls->GetSelection(); if (s < 0) return; PathRule r; r.p.set("Class", "PathRuleBeforeEnd"); r.p.set("Enabled", 1); r.p.set("Feed rate", 0.6); r.p.set("Distance", 5); r.p.set("Smaller than", 10); r.p.set("Start code", -1); r.p.set("End code", -1); if (editRule(&d, job, r)) { sets[s].rules.push_back(r); rules(); } });
    auto edit = [&] { int s = ls->GetSelection(), r = lr->GetSelection(); if (s >= 0 && r >= 0 && editRule(&d, job, sets[s].rules[r])) rules(); }; btn("Edit rule", edit); btn("Delete rule", [&] { int s = ls->GetSelection(), r = lr->GetSelection(); if (s >= 0 && r >= 0) { sets[s].rules.erase(sets[s].rules.begin() + r); rules(); } });
    ls->Bind(wxEVT_LISTBOX, [&](wxCommandEvent&) { rules(); }); lr->Bind(wxEVT_LISTBOX_DCLICK, [&](wxCommandEvent&) { edit(); }); v->Add(b); v->Add(d.CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, 6); d.SetSizerAndFit(v); all(0); (void)rename;
    if (d.ShowModal() != wxID_OK) return false; job.ruleSets = sets; if (job.globalRule >= (int)sets.size()) job.globalRule = -1; return true;
}

// ---------------------------------------------------------------- job, machine and program options

static void saveLoad(Form& f, const wxString& what, std::function<std::string()> get, std::function<bool(const std::string&)> set, FormDialog& d) {
    f.heading("Save and load"); f.button("Save " + what + "...", [=, &d] { if (!d.storeAll()) return; wxFileDialog x(&d, "Save " + what, "", "", "Settings (*.ini)|*.ini", wxFD_SAVE | wxFD_OVERWRITE_PROMPT); if (x.ShowModal() == wxID_OK && !writeFile(S(x.GetPath()), get())) wxMessageBox("That file could not be written.", what, wxOK | wxICON_ERROR, &d); });
    f.button("Load " + what + "...", [=, &d] { wxFileDialog x(&d, "Load " + what, "", "", "Settings (*.ini)|*.ini", wxFD_OPEN | wxFD_FILE_MUST_EXIST); std::string t; if (x.ShowModal() != wxID_OK) return; if (!readFile(S(x.GetPath()), t) || !set(t)) { wxMessageBox("That file does not hold these settings.", what, wxOK | wxICON_ERROR, &d); return; } d.EndModal(wxID_RETRY); });
}
bool editJobOptions(wxWindow* parent, Job& job, int page) {
    Job j = job;
    for (;;) {
        FormDialog d(parent, "Job options", true); Props mat; Box m = j.material(); mat.set("w", m.w()); mat.set("h", m.h()); mat.set("x", m.x1); mat.set("y", m.y1);
        { auto& f = d.page("Material", &mat, &j); f.heading("Sheet"); auto* w = f.value("Width (X)", "w", U_LINEAR); auto* h = f.value("Height (Y)", "h", U_LINEAR); auto* x = f.value("Left edge X", "x", U_LINEAR); auto* y = f.value("Bottom edge Y", "y", U_LINEAR);
          f.button("Fit to the parts", [=, &j] { Box b = j.box(); if (!b.valid()) return; b = b.grown(10); w->SetValue(formatValue(b.w(), U_LINEAR)); h->SetValue(formatValue(b.h(), U_LINEAR)); x->SetValue(formatValue(b.x1, U_LINEAR)); y->SetValue(formatValue(b.y1, U_LINEAR)); });
          f.onStore([&](wxString& e) { if (mat.num("w") <= 0 || mat.num("h") <= 0) { e = "The sheet needs a width and a height."; return false; } j.work.set("X1", mat.num("x")); j.work.set("Y1", mat.num("y")); j.work.set("X2", mat.num("x") + mat.num("w")); j.work.set("Y2", mat.num("y") + mat.num("h")); return true; });
          f.use(&j.work); f.heading("Heights"); f.value("Thickness", "Thickness", U_LINEAR); f.value("Rapid clearance", "Clearance", U_LINEAR); f.value("Height above the table", "Bottom", U_LINEAR); f.value("Plunge safety clearance", "PlungeSafety", U_LINEAR);
          saveLoad(f, "material", [&] { Ini i; i["Work"] = j.work; return writeIni(i, true); }, [&](const std::string& t) { Ini i = parseIni(t, true); if (!i.count("Work")) return false; std::string n = j.work.str("Notes"); j.work = i["Work"]; j.work.set("Notes", n); return true; }, d); }
        { auto& f = d.page("Parking", &j.work, &j); f.note("Where the torch goes when the job ends."); for (auto a : {"X", "Y", "Z"}) { f.check(wxString("Park ") + a, std::string("ParkUse") + a); f.value(a, std::string("Park") + a, U_LINEAR); } }
        { auto& f = d.page("Nesting", &j.misc, &j); f.choice("Order of work", "Optimisation", items({"Minimise tool changes", "Keep parts together", "By hand, operation by operation", "By hand, part by part"})); f.slider("Path direction", "optBias", "Vertical", "Horizontal");
          auto* l = new wxListBox(f.page(), wxID_ANY, wxDefaultPosition, f.page()->FromDIP(wxSize(360, 150))); auto ids = std::make_shared<std::vector<int>>(j.manualOrder); std::vector<int> all; for (size_t p = 0; p < j.parts.size(); p++) for (size_t o = 0; o < j.source(j.parts[p]).ops.size(); o++) all.push_back((int)(p * 1000 + o)); ids->erase(std::remove_if(ids->begin(), ids->end(), [&](int i) { return std::find(all.begin(), all.end(), i) == all.end(); }), ids->end()); for (int i : all) if (std::find(ids->begin(), ids->end(), i) == ids->end()) ids->push_back(i);
          auto show = [l, ids, &j](int s) { l->Clear(); for (int i : *ids) l->Append(U(j.parts[i / 1000].name + ": " + j.source(j.parts[i / 1000]).ops[i % 1000].name())); if (s >= 0 && s < (int)ids->size()) l->SetSelection(s); }; show(0); f.note("Order used by the two manual settings:"); f.wide(l, 1); auto mv = [=](int dl) { int s = l->GetSelection(), t = s + dl; if (s < 0 || t < 0 || t >= (int)ids->size()) return; std::swap((*ids)[s], (*ids)[t]); show(t); }; f.button("Move up", [=] { mv(-1); }); f.button("Move down", [=] { mv(1); }); f.onStore([ids, &j](wxString&) { j.manualOrder = *ids; return true; }); }
        { Props* g = &mat; auto& f = d.page("Path rules", g, &j); g->set("global", j.globalRule); std::vector<std::pair<wxString, std::string>> c{{"As set in each operation", "-1"}}; for (size_t i = 0; i < j.ruleSets.size(); i++) c.push_back({U(j.ruleSets[i].name), std::to_string(i)}); auto* ch = f.pick("Rules for the whole job", "global", c); f.onStore([&, g](wxString&) { j.globalRule = g->integer("global", -1); return true; }); f.button("Edit path rules...", [&, ch] { if (editPathRules(&d, j)) { ch->Clear(); ch->Append("As set in each operation"); for (auto& r : j.ruleSets) ch->Append(U(r.name)); ch->SetSelection(0); d.storeAll(); page = 3; d.EndModal(wxID_RETRY); } }); }
        { auto& f = d.page("Remnant cutoff", &j.cutoff, &j); f.check("Cut the remnant free at the end of the job", "Enabled"); f.pick("Tool", "Tool", toolChoices(j)); f.value("Feed rate", "Feed rate", U_FEED); f.value("Edge overlap", "Edge overlap", U_LINEAR); f.value("Grid size", "Grid size", U_LINEAR); f.check("Remnants must be rectangular", "Remnants must be rectangular"); f.value("Smallest remnant X", "Minimum X size", U_LINEAR); f.value("Smallest remnant Y", "Minimum Y size", U_LINEAR); f.value("Largest remnant X", "Maximum X size", U_LINEAR); f.value("Largest remnant Y", "Maximum Y size", U_LINEAR); }
        { auto& f = d.page("Tool change", &j.toolChange, &j); for (auto a : {"X", "Y", "Z"}) { f.check(wxString("Go to ") + a, std::string("Use") + a); f.value(a, a, U_LINEAR); } f.check("Do not move to safe Z after a tool change", "noSafeZ"); f.memo("Code before the tool change", "BeforeCode", true, 60); f.memo("Code after the tool change", "Code", true, 60); }
        { auto& f = d.page("Variables", &j.work, &j); auto* g = new wxGrid(f.page(), wxID_ANY, wxDefaultPosition, f.page()->FromDIP(wxSize(400, 240))); g->CreateGrid((int)j.variables.size() + 12, 2); g->SetColLabelValue(0, "Name"); g->SetColLabelValue(1, "Value or formula"); g->SetColSize(0, 170); g->SetColSize(1, 180); g->HideRowLabels(); for (size_t i = 0; i < j.variables.size(); i++) { g->SetCellValue((int)i, 0, U(j.variables[i].name)); g->SetCellValue((int)i, 1, U(j.variables[i].expr)); } f.note("Use these names in any number box. Values are in millimetres unless you add a unit. MaterialThickness and RapidClearance are always available."); f.wide(g, 1);
          f.onStore([g, &j](wxString& e) { g->SaveEditControlValue(); std::vector<Variable> v; for (int r = 0; r < g->GetNumberRows(); r++) { wxString n = g->GetCellValue(r, 0).Trim().Trim(false); if (n.empty()) continue; Variable x; x.name = S(n); x.expr = S(g->GetCellValue(r, 1)); for (auto& o : j.variables) if (o.name == x.name) x.units = o.units; v.push_back(x); } auto was = j.variables; j.variables = v; auto val = j.variableValues(); for (auto& x : v) if (!val.count(x.name)) { e = "The value of " + U(x.name) + " cannot be worked out."; j.variables = was; return false; } return true; }); }
        d.page("Notes", &j.work, &j).memo("Written to the output if the post processor supports comments", "Notes", false, 220);
        d.select(page); if (d.run()) { job = j; return true; } if (d.GetReturnCode() != wxID_RETRY) return false;
    }
}

static wxArrayString postList() { wxArrayString a; for (auto& d : settings().postDirs()) { wxArrayString f; if (wxDirExists(U(d))) { wxDir::GetAllFiles(U(d), &f, "*.scpost", wxDIR_FILES); wxDir::GetAllFiles(U(d), &f, "*.post", wxDIR_FILES); } for (auto& x : f) { wxString n = wxFileNameFromPath(x); if (a.Index(n) == wxNOT_FOUND) a.Add(n); } } a.Sort(); return a; }
bool editMachine(wxWindow* parent, Job& job, int page) {
    Job j = job; Props s = settings().p;
    for (;;) {
        FormDialog d(parent, "Machine options", true);
        { auto& f = d.page("Post processor", &s, &j); auto* c = new wxChoice(f.page(), wxID_ANY, wxDefaultPosition, wxSize(f.page()->FromDIP(300), -1), postList()); c->SetStringSelection(U(baseName(s.str("Post")))); f.add("Post processor", c); f.onStore([c, &s](wxString&) { if (c->GetSelection() >= 0) s.set("Post", S(c->GetStringSelection())); return true; });
          f.button("Import post...", [&, c] { wxFileDialog x(&d, "Import a post processor", "", "", "Post processors (*.scpost;*.post)|*.scpost;*.post|All files|*", wxFD_OPEN | wxFD_FILE_MUST_EXIST); if (x.ShowModal() != wxID_OK) return; wxString dir = U(settings().userDir() + "/posts"); if (!wxDirExists(dir)) wxMkdir(dir); wxString to = dir + "/" + wxFileNameFromPath(x.GetPath()); if (wxFileExists(to) && wxMessageBox("Replace the copy of " + wxFileNameFromPath(to) + " that is already here?", "Import post", wxYES_NO | wxICON_QUESTION, &d) != wxYES) return; if (!wxCopyFile(x.GetPath(), to)) { wxMessageBox("The post could not be copied.", "Import post", wxOK | wxICON_ERROR, &d); return; }
              PostOptions o; o.programDir = settings().programDir(); PostInfo i; std::string err; if (!inspectPost(S(to), o, i, err)) wxMessageBox("The post was imported, but it reports a problem:\n\n" + U(err), "Import post", wxOK | wxICON_WARNING, &d); c->Clear(); c->Append(postList()); c->SetStringSelection(wxFileNameFromPath(to)); });
          auto path = [c] { std::string n = S(c->GetStringSelection()); for (auto& q : settings().postDirs()) if (!n.empty() && wxFileExists(U(q + "/" + n))) return q + "/" + n; return std::string(); };
          f.button("Edit post...", [&, path] { std::string p = path(), t; if (p.empty()) return; std::string own = settings().userDir() + "/posts/" + baseName(p); if (p != own) { if (wxMessageBox("This post came with KerfCAM. Make your own copy to edit?", "Edit post", wxYES_NO, &d) != wxYES) return; wxString dir = U(settings().userDir() + "/posts"); if (!wxDirExists(dir)) wxMkdir(dir); wxCopyFile(U(p), U(own)); p = own; } if (readFile(p, t)) showCode(&d, U(p), t, true); });
          f.button("Documentation", [&, path] { std::string p = path(); if (p.empty()) return; PostOptions o; o.programDir = settings().programDir(); PostInfo i; std::string err; if (!inspectPost(p, o, i, err)) i.about = err; wxString v = i.about.empty() ? wxString("This post has no description.") : U(i.about); if (!i.variables.empty()) { v += "\n\nVariables you can set from an operation:\n"; for (auto& x : i.variables) v += "  " + U(x.name) + "\n"; } wxMessageBox(v, U(baseName(p)), wxOK, &d); });
          f.heading("Output"); f.choice("Units", "PostInches", items({"Metric", "Inches"})); f.text("File name extension", "PostExt", 80); f.check("Always save to this folder", "PostFolderFixed"); auto* dp = new wxDirPickerCtrl(f.page(), wxID_ANY, U(s.str("PostFolder")), "Output folder", wxDefaultPosition, wxSize(f.page()->FromDIP(300), -1)); f.add("Folder", dp); f.onStore([dp, &s](wxString&) { s.set("PostFolder", S(dp->GetPath())); return true; }); f.choice("Line endings", "PostCrlf", items({"Linux", "Windows"}), 1); f.check("Write path rule names as comments", "PostRuleNames"); }
        { auto& f = d.page("Working envelope", &j.table, &j); for (auto k : {"X1", "Y1", "X2", "Y2"}) f.value(k, k, U_LINEAR); f.value("Maximum height", "MaxHeight", U_LINEAR); f.value("Rapid speed, for time estimates", "RapidSpeed", U_FEED); f.value("Tool change time", "ToolTime", U_TIME); }
        { auto& f = d.page("Table display", &j.table, &j); f.note("The table as drawn on the screen. It can be larger than the area the torch reaches."); for (auto k : {"X1", "Y1", "X2", "Y2"}) f.value(k, std::string("Table") + k, U_LINEAR);
          saveLoad(f, "machine", [&] { Ini i; i["Table"] = j.table; for (auto k : {"Post", "PostInches", "PostExt", "PostFolderFixed", "PostFolder", "PostCrlf", "PostRuleNames"}) i["Post"].set(k, s.str(k)); return writeIni(i, true); }, [&](const std::string& t) { Ini i = parseIni(t, true); if (!i.count("Table")) return false; j.table = i["Table"]; for (auto& kv : i["Post"]) s[kv.first] = kv.second; return true; }, d); }
        d.select(page); if (d.run()) { job.table = j.table; settings().p = s; settings().save(); currentPostInfo(true); return true; } if (d.GetReturnCode() != wxID_RETRY) return false;
    }
}
bool editApplicationOptions(wxWindow* parent) {
    Props s = settings().p; FormDialog d(parent, "Application options", true);
    { auto& f = d.page("Units", &s, nullptr); f.choice("Lengths", "Inches", items({"Millimetres", "Inches"})); f.choice("Feed rates", "FeedInches", items({"Millimetres", "Inches"})); f.choice("Per", "FeedPerSecond", items({"Minute", "Second"})); f.choice("Angles", "Radians", items({"Degrees", "Radians"})); f.note("You can type any unit in a number box, such as 1/8 in or 3 mm."); }
    { auto& f = d.page("Display", &s, nullptr); f.value("Start point size, pixels", "StartSize", U_INT); f.value("Direction arrow size, pixels", "ArrowSize", U_INT); f.value("Direction arrow spacing, pixels", "ArrowSpacing", U_INT); f.check("Reverse the mouse wheel", "ReverseWheel"); f.heading("Colours");
      for (auto& c : std::vector<std::pair<const char*, const char*>>{{"Background", "ColBackground"}, {"Machine", "ColMachine"}, {"Material edge", "ColMaterial"}, {"Closed paths", "ColClosed"}, {"Open paths", "ColOpen"}, {"Tool paths", "ColToolPath"}, {"Leads", "ColLead"}, {"Rapid moves", "ColRapid"}, {"Cut width", "ColWidth"}, {"Start points", "ColStart"}, {"Selection", "ColSelected"}, {"Disabled parts", "ColOther"}}) { std::string k = c.second; auto* p = new wxColourPickerCtrl(f.page(), wxID_ANY, wxColour(U(s.str(k)))); f.add(c.first, p); f.onStore([p, k, &s](wxString&) { s.set(k, S(p->GetColour().GetAsString(wxC2S_HTML_SYNTAX))); return true; }); } }
    { auto& f = d.page("Drawing import", &s, nullptr); f.value("Link tolerance", "LinkTolerance", U_LINEAR); f.value("Arc fitting tolerance", "ArcTolerance", U_LINEAR); f.value("Fewest segments to fit an arc", "ArcMinSegs", U_INT); f.check("Remove duplicate lines", "RemoveDuplicates"); f.heading("DXF"); f.choice("Units when the file does not say", "DxfUnits", items({"From the file, or millimetres", "Always millimetres", "Always inches"})); f.check("Import points for drilling", "DxfPoints"); f.heading("SVG"); f.check("Make a layer for each colour", "SvgColours"); }
    { auto& f = d.page("Working", &s, nullptr); f.check("Ask to save changes before closing", "AskSave"); f.check("Show warnings before writing code", "ShowWarnings"); f.value("Save a backup every, seconds (0 for never)", "BackupSeconds", U_INT); f.value("Corner snap distance", "CornerSnap", U_LINEAR); f.value("Clearance for the pierce, times the kerf radius", "PierceClearance", U_NONE); f.value("Rapid speed in simulation", "SimRapid", U_FEED); }
    if (!d.run()) return false; settings().p = s; settings().save(); return true;
}
bool askImport(wxWindow* parent, const wxString& file, bool hasPart, ImportOptions& o) {
    Props p; p.set("scale", o.scale); p.set("units", settings().p.integer("DxfUnits")); p.set("pos", o.position); p.set("lay", o.svgColoursAsLayers); FormDialog d(parent, "Import " + wxFileNameFromPath(file), false); auto& f = d.page("", &p, nullptr); bool svg = file.Lower().EndsWith(".svg");
    if (!svg) f.choice("Drawing units", "units", items({"From the file, or millimetres", "Millimetres", "Inches"})); f.value("Scale", "scale", U_NONE); f.choice("Position", "pos", hasPart ? items({"Drawing origin at 0, 0", "Bottom left corner at 0, 0", "Where the current part is"}) : items({"Drawing origin at 0, 0", "Bottom left corner at 0, 0"})); if (svg) f.check("Make a layer for each colour", "lay");
    if (!d.run()) return false; o.scale = p.num("scale") > 0 ? p.num("scale") : 1; int u = p.integer("units"); if (!svg) { o.dxfUnitScale = u == 1 ? 1 : u == 2 ? 25.4 : 0; settings().p.set("DxfUnits", u); } o.position = p.integer("pos"); o.svgColoursAsLayers = p.flag("lay"); settings().p.set("SvgColours", o.svgColoursAsLayers); return true;
}

// ---------------------------------------------------------------- viewers

class CodeFrame : public wxFrame {
public:
    CodeFrame(wxWindow* parent, const wxString& path, const std::string& code, bool script) : wxFrame(parent, wxID_ANY, wxFileNameFromPath(path), wxDefaultPosition, parent->FromDIP(wxSize(640, 620)), wxDEFAULT_FRAME_STYLE | wxFRAME_FLOAT_ON_PARENT), m_path(path), m_crlf(code.find("\r\n") != std::string::npos) {
        m_utf8 = validUtf8(code); std::string t; for (char c : code) if (c != '\r') t += c;
        m_text = new wxTextCtrl(this, wxID_ANY, U(t), wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE | wxTE_DONTWRAP | wxTE_RICH2 | wxTE_NOHIDESEL); m_text->SetFont(wxFontInfo(10).Family(wxFONTFAMILY_TELETYPE)); m_text->SetInsertionPoint(0); m_text->DiscardEdits();
        auto* f = new wxMenu; f->Append(wxID_SAVE, "&Save\tCtrl+S"); f->Append(wxID_SAVEAS, "Save &as..."); f->AppendSeparator(); f->Append(wxID_CLOSE, "&Close\tCtrl+W"); auto* e = new wxMenu; e->Append(wxID_FIND, "&Find...\tCtrl+F"); e->Append(wxID_FORWARD, "Find &next\tF3"); auto* mb = new wxMenuBar; mb->Append(f, "&File"); mb->Append(e, "&Edit"); SetMenuBar(mb); CreateStatusBar(); SetStatusText(path); if (script) SetTitle("Post: " + GetTitle());
        Bind(wxEVT_MENU, [this](wxCommandEvent&) { save(m_path); }, wxID_SAVE); Bind(wxEVT_MENU, [this](wxCommandEvent&) { wxFileDialog d(this, "Save as", wxPathOnly(m_path), wxFileNameFromPath(m_path), "All files|*", wxFD_SAVE | wxFD_OVERWRITE_PROMPT); if (d.ShowModal() == wxID_OK) save(d.GetPath()); }, wxID_SAVEAS); Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(); }, wxID_CLOSE);
        Bind(wxEVT_MENU, [this](wxCommandEvent&) { wxString s = wxGetTextFromUser("Find", "Find", m_find, this); if (!s.empty()) { m_find = s; next(); } }, wxID_FIND); Bind(wxEVT_MENU, [this](wxCommandEvent&) { next(); }, wxID_FORWARD);
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& e) { if (m_text->IsModified() && e.CanVeto()) { int r = wxMessageBox("Save the changes to " + wxFileNameFromPath(m_path) + "?", "Close", wxYES_NO | wxCANCEL | wxICON_QUESTION, this); if (r == wxCANCEL || (r == wxYES && !save(m_path))) { e.Veto(); return; } } e.Skip(); });
    }
private:
    bool save(const wxString& p) { std::string t = S(m_text->GetValue()), o; if (!m_utf8) t = utf8ToCp1252(t); for (char c : t) { if (c == '\n' && m_crlf) o += '\r'; o += c; } if (!writeFile(S(p), o)) { wxMessageBox("The file could not be written.", "Save", wxOK | wxICON_ERROR, this); return false; } m_path = p; m_text->DiscardEdits(); SetStatusText("Saved " + p); currentPostInfo(true); return true; }
    void next() { wxString t = m_text->GetValue().Lower(), f = m_find.Lower(); if (f.empty()) return; size_t i = t.find(f, m_text->GetInsertionPoint() + 1); if (i == wxString::npos) i = t.find(f); if (i == wxString::npos) { SetStatusText("Not found: " + m_find); return; } m_text->SetSelection((long)i, (long)(i + f.size())); m_text->ShowPosition((long)i); }
    wxString m_path, m_find; bool m_crlf, m_utf8; wxTextCtrl* m_text;
};
void showCode(wxWindow* parent, const wxString& path, const std::string& code, bool script) { (new CodeFrame(parent, path, code, script))->Show(); }

static wxString esc(const std::string& s) { wxString r = U(s); r.Replace("&", "&amp;"); r.Replace("<", "&lt;"); return r; }
void showReport(wxWindow* parent, const Job& job, const Program& prog) {
    wxString h = "<html><body><h2>" + (job.path.empty() ? wxString("Job report") : esc(stem(job.path))) + "</h2><table cellpadding=3>"; auto row = [&](const wxString& a, const wxString& b) { h += "<tr><td><b>" + a + "</b></td><td>" + b + "</td></tr>"; };
    Box m = job.material(); row("Material", formatValue(m.w(), U_LINEAR) + " x " + formatValue(m.h(), U_LINEAR) + ", " + formatValue(job.thickness(), U_LINEAR) + " thick"); row("Parts", wxString::Format("%zu", job.parts.size())); row("Cut length", formatValue(prog.cutLength(), U_LINEAR)); row("Rapid travel", formatValue(prog.rapidLength(), U_LINEAR)); row("Pierces", wxString::Format("%d", prog.pierces())); row("Estimated time", postTime(prog.seconds(job))); h += "</table>";
    h += "<h3>Parts</h3><table border=1 cellspacing=0 cellpadding=3><tr><th>Part</th><th>Count</th><th>Size</th></tr>"; std::map<int, int> n; for (size_t i = 0; i < job.parts.size(); i++) if (job.parts[i].enabled) n[job.parts[i].copyOf >= 0 ? job.parts[i].copyOf : (int)i]++; for (auto& x : n) { Box b = job.parts[x.first].localBox(); h += "<tr><td>" + esc(job.parts[x.first].name) + wxString::Format("</td><td>%d</td><td>", x.second) + (b.valid() ? formatValue(b.w(), U_LINEAR) + " x " + formatValue(b.h(), U_LINEAR) : wxString()) + "</td></tr>"; } h += "</table>";
    h += "<h3>Tools used</h3><table border=1 cellspacing=0 cellpadding=3><tr><th>Tool</th><th>Cut length</th><th>Pierces</th></tr>"; std::map<int, std::pair<double, int>> tl; for (auto& o : prog.ops) { int t = o.op >= 0 ? job.source(job.parts[o.part]).ops[o.op].p.integer("Tool") : job.cutoff.integer("Tool"); for (auto& c : o.cuts) { tl[t].first += c.length(); tl[t].second += !c.chained; } tl[t].second += (int)o.holes.size(); } for (auto& t : tl) if (auto* x = job.tool(t.first)) h += "<tr><td>" + esc(x->label()) + "</td><td>" + formatValue(t.second.first, U_LINEAR) + wxString::Format("</td><td>%d</td></tr>", t.second.second); h += "</table>";
    if (!job.work.str("Notes").empty()) { wxString t = esc(job.work.str("Notes")); t.Replace("\n", "<br>"); h += "<h3>Notes</h3><p>" + t + "</p>"; } if (!prog.warnings.empty()) { h += "<h3>Warnings</h3><ul>"; for (auto& w : prog.warnings) h += "<li>" + esc(w) + "</li>"; h += "</ul>"; } h += "</body></html>";
    auto* f = new wxFrame(parent, wxID_ANY, "Job report", wxDefaultPosition, parent->FromDIP(wxSize(560, 620)), wxDEFAULT_FRAME_STYLE | wxFRAME_FLOAT_ON_PARENT); auto* p = new wxPanel(f); auto* s = new wxBoxSizer(wxVERTICAL); auto* w = new wxHtmlWindow(p); w->SetPage(h); s->Add(w, 1, wxEXPAND); auto* b = new wxBoxSizer(wxHORIZONTAL); auto* pr = new wxButton(p, wxID_ANY, "Print..."); auto* sv = new wxButton(p, wxID_ANY, "Save as HTML..."); b->Add(pr, 0, wxALL, 5); b->Add(sv, 0, wxALL, 5); s->Add(b); p->SetSizer(s);
    pr->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { wxHtmlEasyPrinting e("Job report", f); e.PrintText(h); }); sv->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { wxFileDialog d(f, "Save report", "", "report.html", "HTML (*.html)|*.html", wxFD_SAVE | wxFD_OVERWRITE_PROMPT); if (d.ShowModal() == wxID_OK) { wxString full = h; full.Replace("<html>", "<!DOCTYPE html><html><head><meta charset=\"utf-8\"></head>"); if (!writeFile(S(d.GetPath()), S(full))) wxMessageBox("The report could not be written.", "Job report", wxOK | wxICON_ERROR, f); } }); f->Show();
}
void showCalculator(wxWindow* parent, const Job* job) {
    auto* d = new wxDialog(parent, wxID_ANY, "Calculator", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER); auto* s = new wxBoxSizer(wxVERTICAL); auto* in = new wxTextCtrl(d, wxID_ANY, "", wxDefaultPosition, d->FromDIP(wxSize(300, -1))); auto* out = new wxStaticText(d, wxID_ANY, "Type a sum, such as 1/8 in + 3 mm"); s->Add(in, 0, wxEXPAND | wxALL, 8); s->Add(out, 0, wxEXPAND | wxALL, 8); d->SetSizerAndFit(s);
    auto vars = job->variableValues(); in->Bind(wxEVT_TEXT, [=](wxCommandEvent&) { double v; std::string err; if (in->GetValue().empty()) out->SetLabel(""); else if (evaluate(S(in->GetValue()), vars, 1, v, &err)) out->SetLabel(U(formatNumber(v, "0.######")) + " mm = " + U(formatNumber(v / 25.4, "0.######")) + " in"); else out->SetLabel(U(err)); }); d->Bind(wxEVT_CLOSE_WINDOW, [d](wxCloseEvent&) { d->Destroy(); }); d->Show();
}
