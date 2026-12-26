// KerfCAM main window: menus, toolbars, the Parts, Tools, Operations and Layers panes, and the drawing view.
#include <wx/aui/aui.h>
#include <wx/cmdline.h>
#include <wx/dnd.h>
#include <wx/filedlg.h>
#include <wx/filehistory.h>
#include <wx/fileconf.h>
#include <wx/filename.h>
#include <wx/aboutdlg.h>
#include <wx/checklst.h>
#include <wx/print.h>
#include <wx/printdlg.h>
#include <wx/stdpaths.h>

#include <algorithm>
#include <cmath>

#include "dialogs.h"
#include "plugins.h"

using namespace kc;

enum {
    ID_FIRST = 6000, ID_NEWPART, ID_IMPORT, ID_REPLACE, ID_RELOAD, ID_TEMPLATE_SAVE, ID_TEMPLATE_NEW, ID_POST, ID_REPORT,
    ID_TOOL_NEW, ID_SNIPPET_NEW, ID_TOOL_EDIT, ID_TOOL_DELETE, ID_TOOLS_LOAD, ID_TOOLS_ADD, ID_TOOLS_SAVE, ID_TOOLS_DEFAULT, ID_TOOL_TABLE,
    ID_OP_JET, ID_OP_DRILL, ID_OP_CODE, ID_OP_VAR, ID_OP_MOVE, ID_OP_EDIT, ID_OP_DELETE, ID_OP_COPY, ID_OP_UP, ID_OP_DOWN, ID_OP_OPT, ID_OP_TABS,
    ID_ZOOM_IN, ID_ZOOM_OUT, ID_ZOOM_PART, ID_ZOOM_JOB, ID_ZOOM_WINDOW, ID_ZOOM_MATERIAL, ID_ZOOM_MACHINE, ID_ZOOM_PLAN,
    ID_MODE_PAN, ID_MODE_STARTS, ID_MODE_TABS, ID_MODE_CONTOURS, ID_MODE_NEST, ID_MODE_ALIGN, ID_SIMULATE, ID_MEASURE, ID_CALC,
    ID_OPT_MACHINE, ID_OPT_JOB, ID_OPT_APP, ID_OPT_RULES, ID_PLUGINS,
    ID_PART_COPY, ID_PART_DUP, ID_PART_DELETE, ID_PART_ARRAY, ID_PART_RENAME, ID_PART_LOCK, ID_CONTOUR_JOIN, ID_ESTIMATE, ID_LAYOUT_RESET,
    ID_VIEW = 6500, ID_PLUGIN_FIRST = 8000
};
struct ViewToggle { const char* key; const char* icon; const char* label; };
static const ViewToggle kViews[] = {{"ShowInput", "input", "Input paths"}, {"ShowSegEnds", "segends", "Segment ends"}, {"ShowPathEnds", "pathends", "Path ends"}, {"ShowToolPaths", "toolpaths", "Tool paths"}, {"ShowRapids", "rapids", "Rapid moves"}, {"ShowDirections", "directions", "Path directions"}, {"ShowMachine", "machine", "Machine and work"}, {"ShowStarts", "starts", "Start points"}, {"ShowTrueWidth", "truewidth", "Show paths at true width"}};

class SimFrame;
class MainFrame : public wxFrame, public Host, public PluginHost {
public:
    MainFrame();
    ~MainFrame() override;
    void openPath(const wxString& p);
    void startPlugins();

    // Host
    Job& job() override { return m_job; }
    int currentPart() const override { return m_part >= 0 && m_part < (int)m_job.parts.size() ? m_part : -1; }
    void selectPart(int i) override { i = std::clamp(i, -1, (int)m_job.parts.size() - 1); if (i == m_part) return; m_part = i; m_canvas->selContours.clear(); m_op = -1; refreshPanes(); m_canvas->rebuildShapes(); m_canvas->Refresh(); }
    int currentOp() const override { int c = currentPart(); if (c < 0) return -1; int n = (int)m_job.source(m_job.parts[c]).ops.size(); return m_op >= 0 && m_op < n ? m_op : -1; }
    void snapshot(const wxString& what) override { if (m_undo.size() >= 60) m_undo.erase(m_undo.begin()); m_undo.push_back({what, m_job}); m_redo.clear(); }
    void jobChanged(bool paths = true) override { m_dirty = true; if (paths) recalc(); refreshPanes(); m_canvas->rebuildShapes(); m_canvas->Refresh(); }
    void moved() override { refreshPosition(); }
    void showCursor(Pt p, const wxString& extra) override { SetStatusText("X " + formatValue(p.x, U_LINEAR) + "   Y " + formatValue(p.y, U_LINEAR), 1); if (!extra.empty()) SetStatusText(extra, 0); }
    void hint(const wxString& s) override { SetStatusText(s, 0); }
    void setMode(Mode m) override { m_canvas->setMode(m); refreshChecks(); }
    // PluginHost
    int addPluginMenu(const wxString& section, const wxString& label, const wxString& help, int kind) override;
    void checkPluginMenu(int id, bool on) override { if (auto* i = m_plugMenu->FindItem(id)) if (i->IsCheckable()) i->Check(on); }
    void runAction(const std::string& a) override { if (a == "zoomJob") m_canvas->zoomTo(Z_JOB); else if (a == "zoomPart") m_canvas->zoomTo(Z_PART); else if (a == "zoomMaterial") m_canvas->zoomTo(Z_MATERIAL); else if (a == "zoomMachine") m_canvas->zoomTo(Z_MACHINE); else if (a == "estimate") estimate(); else if (a == "post") runPost(); }
    Host& host() override { return *this; }
    Canvas& canvas() override { return *m_canvas; }
    wxWindow* window() override { return this; }

private:
    struct Undo { wxString what; Job job; };
    Job m_job; int m_part = -1, m_op = -1; bool m_dirty = false, m_filling = false; std::vector<Undo> m_undo, m_redo;
    wxAuiManager m_mgr; wxString m_layout; Canvas* m_canvas; wxCheckListBox *m_parts, *m_ops, *m_layers; wxListBox* m_tools; wxTextCtrl *m_x, *m_y, *m_a; wxCheckBox *m_mx, *m_my; wxAuiToolBar *m_tb, *m_tbView, *m_tbMode;
    wxMenu* m_plugMenu = nullptr; int m_nextPlug = ID_PLUGIN_FIRST; wxFileHistory m_recent; wxTimer m_backup; std::unique_ptr<Plugins> m_plugins; wxFrame* m_sim = nullptr;

    void buildMenus(); void buildBars(); void buildPanes();
    void recalc() { refreshAll(m_job, settings().pathSettings()); m_canvas->program = buildProgram(m_job, settings().pathSettings()); showEstimate(); }
    void showEstimate() { auto& p = m_canvas->program; SetStatusText(m_job.parts.empty() ? wxString() : wxString::Format("%d pierces, cut %s, about %s", p.pierces(), formatValue(p.cutLength(), U_LINEAR), postTime(p.seconds(m_job))), 2); }
    void refreshPanes(); void refreshPosition(); void refreshChecks(); void refreshTitle();
    void on(int id, std::function<void()> f) { Bind(wxEVT_MENU, [f](wxCommandEvent&) { f(); }, id); }
    bool canDiscard(); bool save(bool as); void newJob(); void openJob(const wxString& p); void resetHistory() { m_undo.clear(); m_redo.clear(); }
    void importInto(bool replace, wxString path = ""); void reload();
    Part* srcPart() { int c = currentPart(); return c < 0 ? nullptr : &m_job.source(m_job.parts[c]); }
    void newOp(const std::string& type); void editOp(); void moveOp(int d); void estimate(); void runPost(); void applyPosition(int which); void simulate(); void print(); void undo(bool redo);
    int toolIndex() const { int s = m_tools->GetSelection(); return s >= 0 && s < (int)m_job.tools.size() ? s : -1; }
    void loadTools(bool replace); std::string defaultTools() const { return settings().userDir() + "/default.tools"; }
};

class Drop : public wxFileDropTarget { public: explicit Drop(MainFrame* f) : m_f(f) {} bool OnDropFiles(wxCoord, wxCoord, const wxArrayString& a) override { wxArrayString v = a; MainFrame* f = m_f; f->CallAfter([f, v] { for (auto& p : v) f->openPath(p); }); return true; } private: MainFrame* m_f; };

// ---------------------------------------------------------------- simulation

class SimFrame : public wxFrame {
public:
    SimFrame(wxWindow* parent, Canvas* c, std::function<void()> closed) : wxFrame(parent, wxID_ANY, "Simulation", wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX | wxFRAME_FLOAT_ON_PARENT | wxFRAME_TOOL_WINDOW), m_c(c), m_timer(this), m_closed(closed) {
        auto* p = new wxPanel(this); auto* s = new wxBoxSizer(wxVERTICAL); auto* h = new wxBoxSizer(wxHORIZONTAL); m_play = new wxButton(p, wxID_ANY, "Pause"); m_speed = new wxChoice(p, wxID_ANY); for (int v : {1, 2, 5, 10, 25, 50, 100}) m_speed->Append(wxString::Format("%d times speed", v), (void*)(intptr_t)v); m_speed->SetSelection(3); m_label = new wxStaticText(p, wxID_ANY, "", wxDefaultPosition, p->FromDIP(wxSize(290, -1)));
        h->Add(m_play, 0, wxALL, 4); h->Add(m_speed, 0, wxALL, 4); h->Add(m_label, 1, wxALL | wxALIGN_CENTRE_VERTICAL, 4); m_pos = new wxSlider(p, wxID_ANY, 0, 0, 1000, wxDefaultPosition, p->FromDIP(wxSize(520, -1))); s->Add(h); s->Add(m_pos, 0, wxEXPAND | wxALL, 4); p->SetSizerAndFit(s); Fit();
        m_play->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { if (m_timer.IsRunning()) m_timer.Stop(); else { if (m_c->simSeconds >= m_total) m_c->simSeconds = 0; start(); } m_play->SetLabel(m_timer.IsRunning() ? "Pause" : "Play"); });
        m_pos->Bind(wxEVT_SLIDER, [this](wxCommandEvent&) { m_c->simSeconds = m_total * m_pos->GetValue() / 1000; show(); }); Bind(wxEVT_TIMER, [this](wxTimerEvent&) { long t = m_watch.Time(); m_watch.Start(); m_c->simSeconds += t / 1000.0 * (int)(intptr_t)m_speed->GetClientData(m_speed->GetSelection()); if (m_c->simSeconds >= m_total) { m_c->simSeconds = m_total; m_timer.Stop(); m_play->SetLabel("Play"); } show(); });
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) { m_timer.Stop(); m_c->simSeconds = -1; m_c->Refresh(); m_closed(); Destroy(); }); m_c->simSeconds = 0; show(); start();
    }
private:
    void start() { m_watch.Start(); m_timer.Start(40); }
    void show() { Pt p; bool on; int cut; m_c->simPosition(m_c->simSeconds, p, on, cut, m_total); m_pos->SetValue(m_total > 0 ? (int)(m_c->simSeconds / m_total * 1000) : 0); m_label->SetLabel(postTime(m_c->simSeconds) + " of " + postTime(m_total) + wxString::Format(", cut %d", cut + (on ? 1 : 0))); m_c->Refresh(); }
    Canvas* m_c; wxTimer m_timer; std::function<void()> m_closed; wxButton* m_play; wxChoice* m_speed; wxSlider* m_pos; wxStaticText* m_label; wxStopWatch m_watch; double m_total = 1;
};

// ---------------------------------------------------------------- window

MainFrame::MainFrame() : wxFrame(nullptr, wxID_ANY, "KerfCAM", wxDefaultPosition, wxDefaultSize) {
    wxIconBundle ib; for (int s : {16, 32, 48, 64}) { wxIcon i; i.CopyFromBitmap(makeIcon("app", s)); ib.AddIcon(i); } SetIcons(ib);
    CreateStatusBar(3); int w[3] = {-3, FromDIP(230), -2}; SetStatusWidths(3, w); m_mgr.SetManagedWindow(this); auto* art = m_mgr.GetArtProvider(); art->SetColour(wxAUI_DOCKART_INACTIVE_CAPTION_COLOUR, wxColour(196, 202, 210)); art->SetColour(wxAUI_DOCKART_INACTIVE_CAPTION_GRADIENT_COLOUR, wxColour(222, 226, 231)); art->SetColour(wxAUI_DOCKART_INACTIVE_CAPTION_TEXT_COLOUR, wxColour(30, 34, 40)); m_canvas = new Canvas(this, *this); m_canvas->SetDropTarget(new Drop(this)); SetDropTarget(new Drop(this));
    buildMenus(); buildBars(); buildPanes(); m_mgr.Update(); m_layout = m_mgr.SavePerspective(); if (!settings().p.str("Layout").empty()) m_mgr.LoadPerspective(U(settings().p.str("Layout")));
    SetMinSize(FromDIP(wxSize(760, 520))); int ww = settings().p.integer("WinW", 1240), hh = settings().p.integer("WinH", 800); SetSize(FromDIP(wxSize(ww, hh))); Centre(); if (settings().p.flag("WinMax")) Maximize();
    m_backup.SetOwner(this); Bind(wxEVT_TIMER, [this](wxTimerEvent&) { if (m_dirty) { std::string e; saveJob(settings().userDir() + "/backup.job", m_job, e); } }, m_backup.GetId()); int b = settings().p.integer("BackupSeconds", 120); if (b > 0) m_backup.Start(std::max(10, b) * 1000);
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& e) {
        if (e.CanVeto() && !canDiscard()) { e.Veto(); return; }
        auto& p = settings().p; p.set("Layout", S(m_mgr.SavePerspective())); p.set("WinMax", IsMaximized()); if (!IsMaximized()) { wxSize s = ToDIP(GetSize()); p.set("WinW", s.x); p.set("WinH", s.y); }
        for (size_t i = 0; i < 9; i++) p.erase("Recent" + std::to_string(i)); for (size_t i = 0; i < m_recent.GetCount(); i++) p.set("Recent" + std::to_string(i), S(m_recent.GetHistoryFile(i)));
        settings().save(); m_backup.Stop(); if (m_sim) m_sim->Close(true); m_plugins.reset(); Destroy(); });
    newJob();
}
MainFrame::~MainFrame() { m_mgr.UnInit(); }
void MainFrame::startPlugins() { m_plugins = std::make_unique<Plugins>(*this); m_plugins->loadAll(); wxString bad; for (auto& p : m_plugins->list()) if (!p.error.empty()) bad += U(p.name) + ": " + U(p.error) + "\n"; if (!bad.empty()) wxMessageBox("Some plugins did not load.\n\n" + bad, "Plugins", wxOK | wxICON_WARNING, this); }

int MainFrame::addPluginMenu(const wxString& section, const wxString& label, const wxString& help, int kind) {
    int id = m_nextPlug++; (void)section; if (kind == wxITEM_SEPARATOR) m_plugMenu->AppendSeparator(); else m_plugMenu->Append(id, label, help, kind == 1 ? wxITEM_CHECK : wxITEM_NORMAL);
    Bind(wxEVT_MENU, [this, id](wxCommandEvent&) { if (m_plugins) m_plugins->handle(id); }, id); return id;
}

void MainFrame::buildMenus() {
    auto* mb = new wxMenuBar; auto menu = [&](const wxString& n) { auto* m = new wxMenu; mb->Append(m, n); return m; };
    auto item = [&](wxMenu* m, int id, const wxString& t, const wxString& help, std::function<void()> f, wxItemKind k = wxITEM_NORMAL) { m->Append(id, t, help, k); on(id, f); };
    auto* f = menu("&File");
    item(f, wxID_NEW, "&New job\tCtrl+N", "Start an empty job", [this] { if (canDiscard()) newJob(); });
    item(f, ID_NEWPART, "New &part", "Add an empty part to this job", [this] { snapshot("New part"); Part p; p.name = "Part " + std::to_string(m_job.parts.size() + 1); m_job.parts.push_back(p); m_part = -1; selectPart((int)m_job.parts.size() - 1); jobChanged(); }); f->AppendSeparator();
    item(f, wxID_OPEN, "&Open job...\tCtrl+O", "Open a job file", [this] { if (!canDiscard()) return; wxFileDialog d(this, "Open job", "", "", "Job files (*.job)|*.job|All files|*", wxFD_OPEN | wxFD_FILE_MUST_EXIST); if (d.ShowModal() == wxID_OK) openJob(d.GetPath()); });
    item(f, wxID_SAVE, "&Save job\tCtrl+S", "Save this job", [this] { save(false); }); item(f, wxID_SAVEAS, "Save job &as...", "Save this job under another name", [this] { save(true); }); f->AppendSeparator();
    item(f, ID_IMPORT, "&Import drawing...\tCtrl+I", "Add a DXF or SVG drawing as a new part", [this] { importInto(false); }); item(f, ID_REPLACE, "Repl&ace drawing...", "Use another drawing for the current part and keep its operations", [this] { importInto(true); }); item(f, ID_RELOAD, "&Reload drawing", "Read the drawing of the current part again", [this] { reload(); }); f->AppendSeparator();
    item(f, ID_TEMPLATE_NEW, "New job from &template...", "Start a job with saved tools and operations", [this] { if (!canDiscard()) return; wxFileDialog d(this, "New job from template", "", "", "Job templates (*.jobt)|*.jobt", wxFD_OPEN | wxFD_FILE_MUST_EXIST); if (d.ShowModal() != wxID_OK) return; openJob(d.GetPath()); m_job.path.clear(); m_job.misc.set("Template", 0); m_dirty = true; refreshTitle(); });
    item(f, ID_TEMPLATE_SAVE, "Save as template...", "Save tools, operations and settings without the drawing", [this] { wxFileDialog d(this, "Save template", "", "", "Job templates (*.jobt)|*.jobt", wxFD_SAVE | wxFD_OVERWRITE_PROMPT); if (d.ShowModal() != wxID_OK) return; Job t = m_job; for (auto& p : t.parts) { p.contours.clear(); p.starts.clear(); p.tabs.clear(); p.drawingFile.clear(); } t.misc.set("Template", 1); wxString p = d.GetPath(); if (!p.Lower().EndsWith(".jobt")) p += ".jobt"; std::string e; if (!saveJob(S(p), t, e)) wxMessageBox(U(e), "Save template", wxOK | wxICON_ERROR, this); }); f->AppendSeparator();
    item(f, ID_POST, "R&un post processor...\tCtrl+P", "Write the machine code", [this] { runPost(); }); item(f, ID_REPORT, "Job &report", "Show cut lengths, times and parts", [this] { showReport(this, m_job, m_canvas->program); }); item(f, wxID_PRINT, "Pri&nt...", "Print the drawing", [this] { print(); }); f->AppendSeparator();
    auto* rec = new wxMenu; f->AppendSubMenu(rec, "Recent &jobs"); m_recent.UseMenu(rec); for (int i = 8; i >= 0; i--) { std::string r = settings().p.str("Recent" + std::to_string(i)); if (!r.empty()) m_recent.AddFileToHistory(U(r)); } Bind(wxEVT_MENU, [this](wxCommandEvent& e) { wxString p = m_recent.GetHistoryFile(e.GetId() - m_recent.GetBaseId()); if (canDiscard()) openJob(p); }, m_recent.GetBaseId(), m_recent.GetBaseId() + 8); item(f, wxID_EXIT, "E&xit", "Close KerfCAM", [this] { Close(); });

    auto* e = menu("&Edit"); item(e, wxID_UNDO, "&Undo\tCtrl+Z", "Undo the last change", [this] { undo(false); }); item(e, wxID_REDO, "&Redo\tCtrl+Y", "Redo the last undone change", [this] { undo(true); }); e->AppendSeparator();
    item(e, ID_PART_COPY, "&Copy part", "Make a separate copy of the part", [this] { m_canvas->copyParts(false); }); item(e, ID_PART_DUP, "D&uplicate part\tCtrl+D", "Make a linked copy that shares its drawing and operations", [this] { m_canvas->copyParts(true); }); item(e, ID_PART_ARRAY, "&Array parts...", "Fill rows and columns with linked copies", [this] { m_canvas->arrayDialog(); });
    item(e, ID_PART_RENAME, "Re&name part...", "", [this] { int c = currentPart(); if (c < 0) return; wxString n = wxGetTextFromUser("Name of the part", "Rename part", U(m_job.parts[c].name), this); if (n.empty()) return; snapshot("Rename part"); m_job.parts[c].name = S(n); jobChanged(); }); item(e, ID_PART_LOCK, "&Lock or unlock part", "A locked part cannot be moved", [this] { int c = currentPart(); if (c < 0) return; snapshot("Lock part"); m_job.parts[c].locked = !m_job.parts[c].locked; jobChanged(false); }); item(e, ID_PART_DELETE, "&Delete part", "", [this] { m_canvas->deleteParts(); }); e->AppendSeparator();
    item(e, ID_CONTOUR_JOIN, "&Join open ends...", "Close gaps between open contours of the current part", [this] { double v = 0.1; if (askValue(this, "Join open ends", "Largest gap to close", U_LINEAR, &m_job, v)) m_canvas->joinContours(v); });

    auto* v = menu("&View"); for (size_t i = 0; i < std::size(kViews); i++) { std::string k = kViews[i].key; item(v, ID_VIEW + (int)i, kViews[i].label, "", [this, k] { settings().p.set(k, !settings().p.flag(k)); refreshChecks(); m_canvas->Refresh(); }, wxITEM_CHECK); } v->AppendSeparator(); item(v, ID_LAYOUT_RESET, "&Reset window layout", "", [this] { m_mgr.LoadPerspective(m_layout); });

    auto* t = menu("&Tools"); item(t, ID_TOOL_NEW, "New &cutting tool...", "", [this] { Job was = m_job; if (addTool(this, m_job, false) >= 0) { std::swap(was, m_job); snapshot("New tool"); std::swap(was, m_job); jobChanged(); } }); item(t, ID_SNIPPET_NEW, "New code &snippet...", "", [this] { Job was = m_job; if (addTool(this, m_job, true) >= 0) { std::swap(was, m_job); snapshot("New snippet"); std::swap(was, m_job); jobChanged(); } });
    item(t, ID_TOOL_EDIT, "&Edit tool...", "", [this] { int i = toolIndex(); if (i < 0) return; Job was = m_job; if (editTool(this, m_job, i)) { std::swap(was, m_job); snapshot("Edit tool"); std::swap(was, m_job); jobChanged(); } });
    item(t, ID_TOOL_DELETE, "&Delete tool", "", [this] { int i = toolIndex(); if (i < 0) return; int n = m_job.tools[i].number(), used = 0; for (auto& p : m_job.parts) for (auto& o : p.ops) used += (o.p.count("Tool") && o.p.integer("Tool") == n) || (o.p.count("CodeSnip") && o.p.integer("CodeSnip", -1) == n); if (used && wxMessageBox(wxString::Format("%d operations use this tool and will not be cut without it. Delete it?", used), "Delete tool", wxYES_NO | wxICON_WARNING, this) != wxYES) return; snapshot("Delete tool"); m_job.tools.erase(m_job.tools.begin() + i); jobChanged(); });
    item(t, ID_TOOL_TABLE, "Tool &table...", "Edit all tools in one table", [this] { Job was = m_job; if (editToolTable(this, m_job)) { std::swap(was, m_job); snapshot("Tool table"); std::swap(was, m_job); jobChanged(); } }); t->AppendSeparator();
    item(t, ID_TOOLS_LOAD, "&Load tool set...", "Replace all tools", [this] { loadTools(true); }); item(t, ID_TOOLS_ADD, "&Add tools from a set...", "", [this] { loadTools(false); }); item(t, ID_TOOLS_SAVE, "Sa&ve tool set...", "", [this] { wxFileDialog d(this, "Save tool set", "", "", "Tool sets (*.tools)|*.tools", wxFD_SAVE | wxFD_OVERWRITE_PROMPT); if (d.ShowModal() != wxID_OK) return; wxString p = d.GetPath(); if (!p.Lower().EndsWith(".tools")) p += ".tools"; std::string e; if (!saveTools(S(p), m_job, e)) wxMessageBox(U(e), "Save tool set", wxOK | wxICON_ERROR, this); }); item(t, ID_TOOLS_DEFAULT, "&Use these tools for new jobs", "", [this] { std::string e; if (saveTools(defaultTools(), m_job, e)) hint("New jobs will start with these tools."); else wxMessageBox(U(e), "Tools", wxOK | wxICON_ERROR, this); });

    auto* o = menu("&Operation"); item(o, ID_OP_JET, "New &jet cut...", "", [this] { newOp("JetOperation"); }); item(o, ID_OP_DRILL, "New &drill...", "", [this] { newOp("DrillOperation"); }); item(o, ID_OP_CODE, "&Insert code...", "", [this] { newOp("CodeOperation"); }); item(o, ID_OP_VAR, "Set post &variable...", "", [this] { newOp("PostVarOperation"); }); item(o, ID_OP_MOVE, "&Move to...", "", [this] { newOp("MoveOperation"); }); o->AppendSeparator();
    item(o, ID_OP_EDIT, "&Edit...", "", [this] { editOp(); }); item(o, ID_OP_COPY, "&Copy", "", [this] { Part* p = srcPart(); int i = currentOp(); if (i < 0) return; snapshot("Copy operation"); Operation c = p->ops[i]; c.p.set("ID", m_job.nextOpId(*p)); p->ops.insert(p->ops.begin() + i + 1, c); m_op = i + 1; m_job.manualOrder.clear(); jobChanged(); });
    item(o, ID_OP_DELETE, "De&lete", "", [this] { Part* p = srcPart(); int i = currentOp(); if (i < 0) return; snapshot("Delete operation"); int id = p->ops[i].id(); p->tabs.erase(std::remove_if(p->tabs.begin(), p->tabs.end(), [&](const Tab& t) { return t.opId == id; }), p->tabs.end()); p->ops.erase(p->ops.begin() + i); m_op = -1; m_job.manualOrder.clear(); jobChanged(); });
    item(o, ID_OP_UP, "Move &up", "", [this] { moveOp(-1); }); item(o, ID_OP_DOWN, "Move do&wn", "", [this] { moveOp(1); }); item(o, ID_OP_OPT, "&Optimise the cutting order now", "", [this] { int i = currentOp(), c = currentPart(); if (i < 0) return; snapshot("Optimise order"); int src = m_job.parts[c].copyOf >= 0 ? m_job.parts[c].copyOf : c; optimiseOrder(m_job, src, i, settings().pathSettings()); jobChanged(); });

    auto* z = menu("&Zoom"); item(z, ID_ZOOM_IN, "Zoom &in\tPgUp", "", [this] { m_canvas->zoomBy(1.25); }); item(z, ID_ZOOM_OUT, "Zoom &out\tPgDn", "", [this] { m_canvas->zoomBy(0.8); }); item(z, ID_ZOOM_PART, "Fit current &part", "", [this] { m_canvas->zoomTo(Z_PART); }); item(z, ID_ZOOM_JOB, "Fit &job\tCtrl+J", "", [this] { m_canvas->zoomTo(Z_JOB); }); item(z, ID_ZOOM_WINDOW, "Fit &window", "", [this] { m_canvas->startZoomWindow(); }); item(z, ID_ZOOM_MATERIAL, "Fit &material", "", [this] { m_canvas->zoomTo(Z_MATERIAL); }); item(z, ID_ZOOM_MACHINE, "Fit m&achine", "", [this] { m_canvas->zoomTo(Z_MACHINE); }); z->AppendSeparator(); item(z, ID_ZOOM_PLAN, "Plan &view", "", [this] { m_canvas->planView(); });
    auto* m = menu("&Mode"); int id = ID_MODE_PAN; for (auto n : {"&Pan and zoom", "Edit &start points", "Edit &tabs", "Edit &contours", "&Nesting", "&Align"}) { Mode md = (Mode)(id - ID_MODE_PAN); item(m, id++, n, "", [this, md] { setMode(md); }, wxITEM_RADIO); } m->AppendSeparator(); item(m, ID_MEASURE, "&Measure\tCtrl+M", "", [this] { m_canvas->startMeasure(); }); item(m, ID_SIMULATE, "S&imulate", "Watch the job being cut", [this] { simulate(); });
    auto* p = menu("O&ptions"); item(p, ID_OPT_MACHINE, "&Machine...", "", [this] { Job was = m_job; if (editMachine(this, m_job)) { std::swap(was, m_job); snapshot("Machine options"); std::swap(was, m_job); jobChanged(); } }); item(p, ID_OPT_JOB, "&Job options...", "", [this] { Job was = m_job; if (editJobOptions(this, m_job)) { std::swap(was, m_job); snapshot("Job options"); std::swap(was, m_job); jobChanged(); } }); item(p, ID_OPT_RULES, "&Path rules...", "", [this] { Job was = m_job; if (editPathRules(this, m_job)) { std::swap(was, m_job); snapshot("Path rules"); std::swap(was, m_job); jobChanged(); } }); item(p, ID_OPT_APP, "&Application options...", "", [this] { if (editApplicationOptions(this)) { recalc(); refreshPanes(); refreshChecks(); m_canvas->rebuildShapes(); m_canvas->Refresh(); } }); p->AppendSeparator(); item(p, ID_CALC, "&Calculator", "", [this] { showCalculator(this, &m_job); });
    m_plugMenu = menu("P&lugins"); item(m_plugMenu, ID_PLUGINS, "&Manage plugins...", "", [this] { if (m_plugins) m_plugins->showDialog(); }); m_plugMenu->AppendSeparator();
    auto* h = menu("&Help"); item(h, wxID_ABOUT, "&About KerfCAM", "", [this] { wxAboutDialogInfo i; i.SetName("KerfCAM"); i.SetVersion(KERFCAM_VERSION); i.SetDescription("Tool paths for plasma cutting. Works with SheetCam jobs, post processors and Lua plugins.\n\nKerfCAM is a separate program and is not connected with SheetCam.\nBuilt with wxWidgets, wxLua and Lua 5.1."); wxIcon ic; ic.CopyFromBitmap(makeIcon("app", 64)); i.SetIcon(ic); wxAboutBox(i, this); });
    SetMenuBar(mb);
}

void MainFrame::buildBars() {
    int sz = FromDIP(20); auto bar = [&](const char* name) { auto* t = new wxAuiToolBar(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxAUI_TB_DEFAULT_STYLE); t->SetToolBitmapSize(wxSize(sz, sz)); t->SetName(name); return t; };
    auto btn = [&](wxAuiToolBar* t, int id, const char* icon, const wxString& tip, wxItemKind k = wxITEM_NORMAL) { t->AddTool(id, tip, makeIcon(icon, sz), tip, k); };
    m_tb = bar("file"); btn(m_tb, wxID_OPEN, "open", "Open job"); btn(m_tb, wxID_SAVE, "save", "Save job"); btn(m_tb, ID_IMPORT, "import", "Import drawing"); btn(m_tb, wxID_UNDO, "undo", "Undo"); m_tb->AddSeparator(); btn(m_tb, ID_POST, "post", "Run post processor"); btn(m_tb, ID_REPORT, "report", "Job report"); btn(m_tb, wxID_PRINT, "print", "Print"); m_tb->Realize();
    m_tbView = bar("view"); for (size_t i = 0; i < std::size(kViews); i++) btn(m_tbView, ID_VIEW + (int)i, kViews[i].icon, kViews[i].label, wxITEM_CHECK); m_tbView->Realize();
    auto* z = bar("zoom"); btn(z, ID_ZOOM_IN, "zoomin", "Zoom in"); btn(z, ID_ZOOM_OUT, "zoomout", "Zoom out"); btn(z, ID_ZOOM_PART, "zoompart", "Fit current part"); btn(z, ID_ZOOM_JOB, "zoomjob", "Fit job"); btn(z, ID_ZOOM_WINDOW, "zoomwindow", "Fit window"); btn(z, ID_ZOOM_MATERIAL, "zoommaterial", "Fit material"); btn(z, ID_ZOOM_MACHINE, "zoommachine", "Fit machine"); z->Realize();
    m_tbMode = bar("mode"); const char* ic[] = {"pan", "startmode", "tabmode", "contourmode", "nest", "align"}; const char* tp[] = {"Pan and zoom", "Edit start points", "Edit tabs", "Edit contours", "Nesting", "Align"}; for (int i = 0; i < 6; i++) btn(m_tbMode, ID_MODE_PAN + i, ic[i], tp[i], wxITEM_CHECK); m_tbMode->AddSeparator(); btn(m_tbMode, ID_SIMULATE, "simulate", "Simulate"); btn(m_tbMode, ID_MEASURE, "measure", "Measure"); btn(m_tbMode, ID_CALC, "calculator", "Calculator"); m_tbMode->Realize();
    int pos = 0; for (auto* t : {m_tb, m_tbView, z, m_tbMode}) m_mgr.AddPane(t, wxAuiPaneInfo().Name(t->GetName()).ToolbarPane().Top().Position(pos++));
}

void MainFrame::buildPanes() {
    int sz = FromDIP(20); auto side = [&](const wxString& name, const wxString& title, int pos, std::vector<std::tuple<int, const char*, const char*>> tools, std::function<wxWindow*(wxWindow*)> make) {
        auto* p = new wxPanel(this); auto* h = new wxBoxSizer(wxHORIZONTAL); if (!tools.empty()) { auto* t = new wxAuiToolBar(p, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxAUI_TB_VERTICAL | wxAUI_TB_NO_AUTORESIZE); t->SetToolBitmapSize(wxSize(sz, sz)); for (auto& x : tools) t->AddTool(std::get<0>(x), std::get<2>(x), makeIcon(std::get<1>(x), sz), std::get<2>(x)); t->Realize(); h->Add(t, 0, wxEXPAND); } h->Add(make(p), 1, wxEXPAND); p->SetSizer(h);
        m_mgr.AddPane(p, wxAuiPaneInfo().Name(name).Caption(title).Left().Position(pos).BestSize(FromDIP(wxSize(270, 180))).MinSize(FromDIP(wxSize(250, tools.size() > 4 ? 165 : 100))).CloseButton(false).MaximizeButton(false)); };
    side("parts", "Parts", 0, {}, [&](wxWindow* p) { return m_parts = new wxCheckListBox(p, wxID_ANY); });
    side("tools", "Tools", 1, {{ID_TOOL_NEW, "newtool", "New cutting tool"}, {ID_SNIPPET_NEW, "snippet", "New code snippet"}, {ID_TOOL_TABLE, "tooltable", "Tool table"}}, [&](wxWindow* p) { return m_tools = new wxListBox(p, wxID_ANY); });
    side("ops", "Operations", 2, {{ID_OP_JET, "jetop", "New jet cut"}, {ID_OP_DRILL, "drillop", "New drill"}, {ID_OP_CODE, "snippet", "Insert code"}, {ID_OP_VAR, "varop", "Set post variable"}, {ID_OP_MOVE, "moveop", "Move to"}}, [&](wxWindow* p) { return m_ops = new wxCheckListBox(p, wxID_ANY); });
    side("layers", "Layers", 3, {}, [&](wxWindow* p) { return m_layers = new wxCheckListBox(p, wxID_ANY); });
    m_mgr.AddPane(m_canvas, wxAuiPaneInfo().Name("canvas").CenterPane());
    auto* b = new wxPanel(this); auto* h = new wxBoxSizer(wxHORIZONTAL); auto box = [&](const wxString& l, int which) { h->Add(new wxStaticText(b, wxID_ANY, l), 0, wxALIGN_CENTRE_VERTICAL | wxLEFT, 8); auto* t = new wxTextCtrl(b, wxID_ANY, "", wxDefaultPosition, b->FromDIP(wxSize(110, -1)), wxTE_PROCESS_ENTER); h->Add(t, 0, wxALIGN_CENTRE_VERTICAL | wxALL, 3); t->Bind(wxEVT_TEXT_ENTER, [=](wxCommandEvent&) { applyPosition(which); }); t->Bind(wxEVT_KILL_FOCUS, [=](wxFocusEvent& e) { if (t->IsModified()) CallAfter([=] { applyPosition(which); }); e.Skip(); }); return t; };
    m_x = box("Pos X", 0); m_y = box("Y", 1); m_a = box("Angle", 2); m_mx = new wxCheckBox(b, wxID_ANY, "Mirror X"); m_my = new wxCheckBox(b, wxID_ANY, "Mirror Y"); for (auto* c : {m_mx, m_my}) { h->Add(c, 0, wxALIGN_CENTRE_VERTICAL | wxLEFT, 10); c->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { applyPosition(3); }); } b->SetSizerAndFit(h);
    m_mgr.AddPane(b, wxAuiPaneInfo().Name("position").Bottom().CaptionVisible(false).CloseButton(false).DockFixed().BestSize(b->GetBestSize()));

    m_parts->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { if (m_filling) return; int s = m_parts->GetSelection(); if (s >= 0) { m_canvas->selParts = {s}; selectPart(s); } });
    m_parts->Bind(wxEVT_CHECKLISTBOX, [this](wxCommandEvent& e) { int i = e.GetInt(); if (i < 0 || i >= (int)m_job.parts.size()) return; snapshot("Enable part"); m_job.parts[i].enabled = m_parts->IsChecked(i); jobChanged(); });
    m_ops->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { if (m_filling) return; m_op = m_ops->GetSelection(); m_canvas->Refresh(); });
    m_ops->Bind(wxEVT_CHECKLISTBOX, [this](wxCommandEvent& e) { Part* p = srcPart(); int i = e.GetInt(); if (!p || i < 0 || i >= (int)p->ops.size()) return; snapshot("Enable operation"); p->ops[i].p.set("Enabled", m_ops->IsChecked(i)); jobChanged(); }); m_ops->Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) { m_op = m_ops->GetSelection(); editOp(); });
    m_layers->Bind(wxEVT_CHECKLISTBOX, [this](wxCommandEvent& e) { Part* p = srcPart(); if (!p) return; auto l = p->layers(); int i = e.GetInt(); if (i < 0 || i >= (int)l.size()) return; auto& h = p->hiddenLayers; h.erase(std::remove(h.begin(), h.end(), l[i]), h.end()); if (!m_layers->IsChecked(i)) h.push_back(l[i]); m_canvas->rebuildShapes(); m_canvas->Refresh(); });
    auto cmd = [this](int id) { wxCommandEvent e(wxEVT_MENU, id); ProcessWindowEvent(e); }; m_tools->Bind(wxEVT_LISTBOX_DCLICK, [cmd](wxCommandEvent&) { cmd(ID_TOOL_EDIT); });
    auto popup = [this](wxWindow* w, std::vector<std::pair<int, wxString>> v) { w->Bind(wxEVT_CONTEXT_MENU, [=](wxContextMenuEvent&) { wxMenu m; for (auto& x : v) if (x.first < 0) m.AppendSeparator(); else m.Append(x.first, x.second); w->PopupMenu(&m); }); };
    popup(m_parts, {{ID_PART_RENAME, "Rename..."}, {ID_PART_COPY, "Copy"}, {ID_PART_DUP, "Duplicate"}, {ID_PART_ARRAY, "Array..."}, {ID_PART_LOCK, "Lock or unlock"}, {ID_PART_DELETE, "Delete"}, {-1, ""}, {ID_REPLACE, "Replace drawing..."}, {ID_RELOAD, "Reload drawing"}}); popup(m_tools, {{ID_TOOL_EDIT, "Edit..."}, {ID_TOOL_DELETE, "Delete"}, {-1, ""}, {ID_TOOL_NEW, "New cutting tool..."}, {ID_SNIPPET_NEW, "New code snippet..."}, {ID_TOOL_TABLE, "Tool table..."}}); popup(m_ops, {{ID_OP_EDIT, "Edit..."}, {ID_OP_COPY, "Copy"}, {ID_OP_DELETE, "Delete"}, {-1, ""}, {ID_OP_UP, "Move up"}, {ID_OP_DOWN, "Move down"}, {ID_OP_OPT, "Optimise the cutting order now"}});
    m_layers->Bind(wxEVT_CONTEXT_MENU, [this](wxContextMenuEvent&) {
        Part* p = srcPart(); int i = m_layers->GetSelection(); if (!p || i < 0) return; std::string l = p->layers()[i]; wxMenu m; m.Append(1, "Rename..."); m.Append(2, "Delete layer and its contours"); m.Append(3, "Select its contours");
        int r = GetPopupMenuSelectionFromUser(m); if (r == 1) { wxString n = wxGetTextFromUser("New name for the layer. An existing name merges the two.", "Rename layer", U(l), this); if (n.empty() || S(n) == l) return; snapshot("Rename layer"); for (auto& c : p->contours) if (c.layer == l) c.layer = S(n); for (auto& o : p->ops) if (o.p.count("Layer") && o.p.str("Layer") == l) { bool a = o.name() == autoOpName(m_job, o); o.p.set("Layer", S(n)); if (a) o.p.set("Name", autoOpName(m_job, o)); } jobChanged(); }
        else if (r == 2) { snapshot("Delete layer"); p->contours.erase(std::remove_if(p->contours.begin(), p->contours.end(), [&](const Contour& c) { return c.layer == l; }), p->contours.end()); m_canvas->selContours.clear(); jobChanged(); } else if (r == 3) { setMode(M_CONTOURS); m_canvas->selContours.clear(); for (size_t k = 0; k < p->contours.size(); k++) if (p->contours[k].layer == l) m_canvas->selContours.insert((int)k); m_canvas->rebuildShapes(); m_canvas->Refresh(); } });
}

void MainFrame::refreshPanes() {
    m_filling = true; int c = currentPart(); auto fill = [](wxCheckListBox* l, const wxArrayString& a, const std::vector<bool>& on, int sel) { l->Freeze(); int top = l->GetTopItem(); if (l->GetStrings() != a) l->Set(a); for (size_t i = 0; i < on.size(); i++) if (l->IsChecked((unsigned)i) != on[i]) l->Check((unsigned)i, on[i]); if (sel >= 0 && sel < (int)a.size()) l->SetSelection(sel); else l->SetSelection(wxNOT_FOUND); if (top > 0 && top < (int)a.size()) l->SetFirstItem(top); l->Thaw(); };
    wxArrayString n; std::vector<bool> on; for (auto& p : m_job.parts) { n.Add((p.copyOf >= 0 ? "    " : "") + U(p.name) + (p.locked ? "  (locked)" : "")); on.push_back(p.enabled); } fill(m_parts, n, on, c);
    int t = m_tools->GetSelection(); n.clear(); for (auto& x : m_job.tools) n.Add(U(x.label())); m_tools->Set(n); if (t >= 0 && t < (int)n.size()) m_tools->SetSelection(t);
    n.clear(); on.clear(); Part* s = srcPart(); if (s && m_op < 0 && !s->ops.empty()) m_op = 0; if (s) for (auto& o : s->ops) { n.Add(U(o.name().empty() ? autoOpName(m_job, o) : o.name())); on.push_back(o.enabled()); } fill(m_ops, n, on, currentOp());
    n.clear(); on.clear(); int ls = m_layers->GetSelection(); if (s) for (auto& l : s->layers()) { int k = 0; for (auto& q : s->contours) k += q.layer == l; n.Add(U(l) + wxString::Format("  (%d)", k)); on.push_back(std::find(s->hiddenLayers.begin(), s->hiddenLayers.end(), l) == s->hiddenLayers.end()); } fill(m_layers, n, on, ls);
    m_filling = false; refreshPosition(); refreshTitle(); refreshChecks();
}
void MainFrame::refreshPosition() {
    int c = currentPart(); for (auto* w : std::initializer_list<wxWindow*>{m_x, m_y, m_a, m_mx, m_my}) w->Enable(c >= 0); if (c < 0) { for (auto* t : {m_x, m_y, m_a}) t->ChangeValue(""); return; }
    // The boxes give the position of the part's origin, which starts at its middle.
    auto& p = m_job.parts[c]; m_x->ChangeValue(formatValue(p.pos.x, U_LINEAR)); m_y->ChangeValue(formatValue(p.pos.y, U_LINEAR)); m_a->ChangeValue(formatValue(p.angle, U_ANGLE)); m_mx->SetValue(p.mirrorX); m_my->SetValue(p.mirrorY);
}
void MainFrame::applyPosition(int which) {
    int c = currentPart(); if (c < 0) return; Part p = m_job.parts[c]; if (p.locked) { hint("This part is locked."); refreshPosition(); return; } wxString err; bool ok = true; double v;
    if (which == 0) { if ((ok = parseValue(m_x->GetValue(), U_LINEAR, &m_job, v, &err))) p.pos.x = v; } else if (which == 1) { if ((ok = parseValue(m_y->GetValue(), U_LINEAR, &m_job, v, &err))) p.pos.y = v; } else if (which == 2) { if ((ok = parseValue(m_a->GetValue(), U_ANGLE, &m_job, v, &err))) p.angle = v; } else { p.mirrorX = m_mx->GetValue(); p.mirrorY = m_my->GetValue(); }
    if (!ok) { hint(err); refreshPosition(); return; } auto& q = m_job.parts[c]; if (dist(p.pos, q.pos) < 1e-4 && std::fabs(p.angle - q.angle) < 1e-7 && p.mirrorX == q.mirrorX && p.mirrorY == q.mirrorY) { refreshPosition(); return; } snapshot("Position"); q = p; jobChanged();
}
void MainFrame::refreshChecks() {
    auto* mb = GetMenuBar(); for (size_t i = 0; i < std::size(kViews); i++) { bool v = settings().p.flag(kViews[i].key); mb->Check(ID_VIEW + (int)i, v); m_tbView->ToggleTool(ID_VIEW + (int)i, v); } m_tbView->Refresh();
    for (int i = 0; i < 6; i++) m_tbMode->ToggleTool(ID_MODE_PAN + i, m_canvas->mode() == i); mb->Check(ID_MODE_PAN + m_canvas->mode(), true); m_tbMode->Refresh();
    mb->Enable(wxID_UNDO, !m_undo.empty()); mb->Enable(wxID_REDO, !m_redo.empty()); mb->SetLabel(wxID_UNDO, (m_undo.empty() ? wxString("&Undo") : "&Undo " + m_undo.back().what.Lower()) + "\tCtrl+Z"); m_tb->EnableTool(wxID_UNDO, !m_undo.empty()); m_tb->Refresh();
    bool part = currentPart() >= 0, op = currentOp() >= 0; for (int i : {ID_OP_JET, ID_OP_DRILL, ID_OP_CODE, ID_OP_VAR, ID_OP_MOVE, ID_REPLACE, ID_RELOAD, ID_PART_COPY, ID_PART_DUP, ID_PART_ARRAY, ID_PART_RENAME, ID_PART_LOCK, ID_PART_DELETE, ID_CONTOUR_JOIN}) mb->Enable(i, part); for (int i : {ID_OP_EDIT, ID_OP_COPY, ID_OP_DELETE, ID_OP_UP, ID_OP_DOWN, ID_OP_OPT}) mb->Enable(i, op);
}
void MainFrame::refreshTitle() { SetTitle((m_dirty ? "*" : "") + (m_job.path.empty() ? wxString("Untitled job") : wxFileNameFromPath(U(m_job.path))) + " - KerfCAM"); }

// ---------------------------------------------------------------- files

bool MainFrame::canDiscard() { if (!m_dirty || !settings().p.flag("AskSave", true)) return true; int r = wxMessageBox("Save the changes to this job?", "KerfCAM", wxYES_NO | wxCANCEL | wxICON_QUESTION, this); return r == wxNO || (r == wxYES && save(false)); }
bool MainFrame::save(bool as) {
    wxString p = U(m_job.path); if (as || p.empty()) { wxFileDialog d(this, "Save job", p.empty() ? wxString() : wxPathOnly(p), p.empty() ? (m_job.parts.empty() ? wxString("untitled") : U(m_job.parts[0].name)) + ".job" : wxFileNameFromPath(p), "Job files (*.job)|*.job", wxFD_SAVE | wxFD_OVERWRITE_PROMPT); if (d.ShowModal() != wxID_OK) return false; p = d.GetPath(); if (!p.Lower().EndsWith(".job")) p += ".job"; }
    std::string e; if (!saveJob(S(p), m_job, e)) { wxMessageBox(U(e), "Save job", wxOK | wxICON_ERROR, this); return false; } m_job.path = S(p); m_dirty = false; m_recent.AddFileToHistory(p); refreshTitle(); hint("Saved " + p); return true;
}
void MainFrame::newJob() {
    m_job = Job(); std::string e; if (!wxFileExists(U(defaultTools())) || !kc::loadTools(defaultTools(), m_job, true, e)) { Tool t = newTool("PlasmaTool"); t.p.set("Name", autoToolName(t, settings().inch())); m_job.tools = {t}; }
    m_part = m_op = -1; m_dirty = false; resetHistory(); m_canvas->selContours.clear(); m_canvas->selParts.clear(); recalc(); refreshPanes(); m_canvas->rebuildShapes(); m_canvas->zoomTo(Z_MATERIAL);
}
void MainFrame::openJob(const wxString& p) {
    Job j; std::string e; if (!loadJob(S(p), j, e)) { wxMessageBox(U(e), "Open job", wxOK | wxICON_ERROR, this); return; } m_job = j; m_job.path = S(p); m_part = m_job.parts.empty() ? -1 : 0; m_op = -1; m_dirty = false; resetHistory(); m_canvas->selContours.clear(); m_canvas->selParts.clear(); recalc(); refreshPanes(); m_canvas->rebuildShapes(); m_canvas->zoomTo(m_job.parts.empty() ? Z_MATERIAL : Z_JOB); m_recent.AddFileToHistory(p); hint("Opened " + p);
}
void MainFrame::openPath(const wxString& p) { wxString l = p.Lower(); if (l.EndsWith(".dxf") || l.EndsWith(".svg")) importInto(false, p); else if (l.EndsWith(".tools")) { snapshot("Load tools"); std::string e; if (!kc::loadTools(S(p), m_job, false, e)) wxMessageBox(U(e), "Tools", wxOK | wxICON_ERROR, this); jobChanged(); } else if (canDiscard()) openJob(p); }
void MainFrame::importInto(bool replace, wxString path) {
    int c = currentPart(); if (replace && c < 0) return; if (path.empty()) { wxFileDialog d(this, replace ? "Replace drawing" : "Import drawing", "", "", "Drawings (*.dxf;*.svg)|*.dxf;*.svg;*.DXF;*.SVG|All files|*", wxFD_OPEN | wxFD_FILE_MUST_EXIST); if (d.ShowModal() != wxID_OK) return; path = d.GetPath(); }
    bool empty = c >= 0 && m_job.parts[c].copyOf < 0 && m_job.parts[c].contours.empty(); bool into = replace || empty; ImportOptions o = settings().importOptions(); if (replace) o.position = 2; if (!askImport(this, path, replace, o)) return; settings().p.set("ImportPosition", o.position == 2 ? 1 : o.position);
    Part p; std::vector<std::string> w; std::string e; { wxBusyCursor b; if (!importDrawing(S(path), o, p, w, e)) { wxMessageBox(U(e), "Import drawing", wxOK | wxICON_ERROR, this); return; } }
    Box b = p.localBox(); Pt pos = o.position == 0 ? p.pos : Pt{b.w() / 2 - b.centre().x, b.h() / 2 - b.centre().y}; snapshot("Import drawing");
    if (into) { Part& d = m_job.source(m_job.parts[c]); d.contours = p.contours; d.drawingFile = p.drawingFile; d.drawingOrigin = p.drawingOrigin; if (o.position != 2) m_job.parts[c].pos = pos; if (empty && d.name.rfind("Part ", 0) == 0) d.name = p.name; m_canvas->selContours.clear(); }
    else { p.pos = pos; m_job.parts.push_back(p); m_part = -1; selectPart((int)m_job.parts.size() - 1); }
    jobChanged(); m_canvas->zoomTo(Z_JOB); int open = 0; for (auto& q : srcPart()->contours) open += !q.closed() && !q.isPoint(); hint(wxString::Format("Imported %zu contours, %d of them open.", srcPart()->contours.size(), open)); if (!w.empty()) { wxString t; for (auto& x : w) t += U(x) + "\n"; wxMessageBox(t, "Import drawing", wxOK | wxICON_INFORMATION, this); }
}
void MainFrame::reload() {
    Part* p = srcPart(); if (!p) return; wxString f = U(p->drawingFile); if (!wxFileExists(f) && !m_job.path.empty()) f = wxPathOnly(U(m_job.path)) + "/" + U(baseName(p->drawingFile)); if (!wxFileExists(f)) { wxMessageBox("The drawing file was not found:\n" + U(p->drawingFile), "Reload drawing", wxOK | wxICON_WARNING, this); return; }
    Part n; std::vector<std::string> w; std::string e; ImportOptions o = settings().importOptions(); o.position = 2; if (!importDrawing(S(f), o, n, w, e)) { wxMessageBox(U(e), "Reload drawing", wxOK | wxICON_ERROR, this); return; } snapshot("Reload drawing"); p = srcPart(); p->contours = n.contours; p->drawingOrigin = n.drawingOrigin; p->drawingFile = S(f); m_canvas->selContours.clear(); jobChanged(); hint("Reloaded " + f);
}
void MainFrame::loadTools(bool replace) { wxFileDialog d(this, "Load tool set", "", "", "Tool sets (*.tools)|*.tools|All files|*", wxFD_OPEN | wxFD_FILE_MUST_EXIST); if (d.ShowModal() != wxID_OK) return; Job j = m_job; std::string e; if (!kc::loadTools(S(d.GetPath()), j, replace, e)) { wxMessageBox(U(e), "Load tool set", wxOK | wxICON_ERROR, this); return; } snapshot("Load tools"); m_job = j; jobChanged(); }
void MainFrame::undo(bool redo) { auto& from = redo ? m_redo : m_undo; auto& to = redo ? m_undo : m_redo; if (from.empty()) return; Undo u = std::move(from.back()); from.pop_back(); std::string path = m_job.path; to.push_back({u.what, std::move(m_job)}); m_job = std::move(u.job); m_job.path = path; m_part = std::min(m_part, (int)m_job.parts.size() - 1); if (m_part < 0 && !m_job.parts.empty()) m_part = 0; m_canvas->selContours.clear(); m_canvas->selParts.clear(); jobChanged(); hint((redo ? "Redid: " : "Undid: ") + u.what); }

// ---------------------------------------------------------------- operations and output

void MainFrame::newOp(const std::string& type) {
    Part* p = srcPart(); if (!p) { wxMessageBox("Import a drawing first.", "New operation", wxOK | wxICON_INFORMATION, this); return; } Operation o = newOperation(type); auto l = p->layers(); bool needs = type == "JetOperation" || type == "DrillOperation"; if (needs && l.empty()) { wxMessageBox("This part has no drawing yet.", "New operation", wxOK | wxICON_INFORMATION, this); return; }
    if (needs) { for (auto& x : m_job.tools) if (!x.isSnippet()) { o.p.set("Tool", x.number()); break; } std::string pick = l[0]; for (auto& x : l) { bool used = false; for (auto& q : p->ops) used = used || q.p.str("Layer") == x; if (!used) { pick = x; break; } } o.p.set("Layer", pick); }
    // A new cut starts from the settings of the last one, which is usually what is wanted.
    if (type == "JetOperation") { const Operation* last = nullptr; for (auto& x : p->ops) if (x.type() == type) last = &x; if (last) { std::string lay = o.p.str("Layer"); o.p = last->p; o.p.set("Layer", lay); o.p.set("Name", ""); o.p.set("Comment", ""); o.p.set("Enabled", 1); } else { o.p.set("Lead in", 5); o.p.set("Lead in type", LEAD_ARC); } }
    o.p.set("ID", m_job.nextOpId(*p)); Job was = m_job; bool tabs = false; if (!editOperation(this, m_job, currentPart(), o, true, [&] { tabs = true; })) { m_job = was; return; } std::swap(was, m_job); snapshot("New operation"); std::swap(was, m_job); p = srcPart(); p->ops.push_back(o); m_op = (int)p->ops.size() - 1; m_job.manualOrder.clear(); jobChanged(); if (tabs) setMode(M_TABS);
}
void MainFrame::editOp() {
    Part* p = srcPart(); int i = currentOp(); if (!p || i < 0) return; Operation o = p->ops[i]; Job was = m_job; bool tabs = false; if (!editOperation(this, m_job, currentPart(), o, false, [&] { tabs = true; })) { m_job = was; refreshPanes(); return; }
    p = srcPart(); bool order = o.type() == "JetOperation" && o.p.flag("Optimisation", true); std::swap(was, m_job); snapshot("Edit operation"); std::swap(was, m_job); p = srcPart(); p->ops[i] = o; int c = currentPart(); if (order) { refreshAll(m_job, settings().pathSettings()); optimiseOrder(m_job, m_job.parts[c].copyOf >= 0 ? m_job.parts[c].copyOf : c, i, settings().pathSettings()); } jobChanged(); if (tabs) setMode(M_TABS);
}
void MainFrame::moveOp(int d) { Part* p = srcPart(); int i = currentOp(), k = i + d; if (i < 0 || k < 0 || k >= (int)p->ops.size()) return; snapshot("Move operation"); p = srcPart(); std::swap(p->ops[i], p->ops[k]); m_op = k; m_job.manualOrder.clear(); jobChanged(); }
void MainFrame::estimate() { auto& p = m_canvas->program; wxMessageBox("Cut length: " + formatValue(p.cutLength(), U_LINEAR) + "\nRapid travel: " + formatValue(p.rapidLength(), U_LINEAR) + wxString::Format("\nPierces: %d", p.pierces()) + "\nEstimated time: " + postTime(p.seconds(m_job)), "Estimate", wxOK | wxICON_INFORMATION, this); }
void MainFrame::runPost() {
    if (settings().postPath().empty()) { wxMessageBox("Choose a post processor for your machine first.", "Run post processor", wxOK | wxICON_INFORMATION, this); Job was = m_job; if (!editMachine(this, m_job) || settings().postPath().empty()) return; }
    auto& prog = m_canvas->program; if (!prog.pierces()) { wxMessageBox("There is nothing to cut. Add an operation, or check that the parts and operations are ticked.", "Run post processor", wxOK | wxICON_INFORMATION, this); return; }
    if (settings().p.flag("ShowWarnings", true)) { wxString t; for (auto& w : prog.warnings) t += U(w) + "\n"; Box b; for (auto& o : prog.ops) { for (auto& c : o.cuts) for (auto& g : c.path) b.add(g.seg.box()); for (auto& h : o.holes) b.add(h.pos); } if (b.valid() && !m_job.machine().grown(1e-6).contains(b)) t += "Some cuts are outside the area the machine can reach.\n"; if (!t.empty() && wxMessageBox(t + "\nWrite the code anyway?", "Run post processor", wxYES_NO | wxICON_WARNING, this) != wxYES) return; }
    std::string ext = currentPostInfo().forcedExtension; if (ext.empty()) ext = settings().p.str("PostExt", "tap"); if (ext.empty()) ext = "tap"; wxString name = m_job.path.empty() ? (m_job.parts.empty() ? wxString("untitled") : U(m_job.parts[0].name)) : U(stem(m_job.path)); bool fixed = settings().p.flag("PostFolderFixed") && wxDirExists(U(settings().p.str("PostFolder")));
    wxString dir = fixed ? U(settings().p.str("PostFolder")) : m_job.path.empty() ? U(settings().p.str("LastOut")) : wxPathOnly(U(m_job.path)); wxFileDialog d(this, "Write machine code", dir, name + "." + U(ext), "Machine code (*." + U(ext) + ")|*." + U(ext) + "|All files|*", wxFD_SAVE | wxFD_OVERWRITE_PROMPT); if (d.ShowModal() != wxID_OK) return; wxString p = d.GetPath(); if (wxFileName(p).GetExt().empty()) p += "." + U(ext); settings().p.set("LastOut", S(wxPathOnly(p)));
    PostOptions o; o.inches = settings().p.flag("PostInches"); o.outputName = S(wxFileNameFromPath(p)); o.programDir = settings().programDir(); o.lineEnd = settings().p.flag("PostCrlf", true) ? "\r\n" : "\n"; o.ruleNames = settings().p.flag("PostRuleNames"); PostResult r; std::string e; { wxBusyCursor b; if (!kc::runPost(settings().postPath(), m_job, prog, o, r, e)) { wxMessageBox("The post processor stopped with an error and nothing was written.\n\n" + U(e), "Run post processor", wxOK | wxICON_ERROR, this); return; } }
    if (!writeFile(S(p), r.code)) { wxMessageBox("The file could not be written:\n" + p, "Run post processor", wxOK | wxICON_ERROR, this); return; } hint("Wrote " + p); wxString warn; for (size_t i = prog.warnings.size(); i < r.warnings.size(); i++) warn += U(r.warnings[i]) + "\n"; if (!warn.empty()) wxMessageBox(warn, "Post processor", wxOK | wxICON_WARNING, this); showCode(this, p, r.code);
}
void MainFrame::simulate() { if (m_sim) { m_sim->Raise(); return; } if (m_canvas->program.ops.empty()) { hint("There is nothing to simulate yet."); return; } m_sim = new SimFrame(this, m_canvas, [this] { m_sim = nullptr; }); m_sim->Show(); }

class DrawingPrintout : public wxPrintout { public: DrawingPrintout(Canvas* c, const wxString& t) : wxPrintout(t), m_c(c) {} bool OnPrintPage(int) override { wxBitmap b = m_c->snapshotBitmap(); FitThisSizeToPage(b.GetSize()); GetDC()->DrawBitmap(b, 0, 0); return true; } private: Canvas* m_c; };
void MainFrame::print() { wxPrintDialogData d; wxPrinter p(&d); DrawingPrintout o(m_canvas, GetTitle()); if (!p.Print(this, &o, true) && wxPrinter::GetLastError() == wxPRINTER_ERROR) wxMessageBox("The printer reported a problem.", "Print", wxOK | wxICON_ERROR, this); }

class App : public wxApp {
public:
    bool OnInit() override { SetAppName("kerfcam"); SetAppDisplayName("KerfCAM"); wxInitAllImageHandlers(); std::setlocale(LC_NUMERIC, "C"); settings().load(); for (auto d : {"posts", "plugins"}) { wxString p = U(settings().userDir()) + "/" + d; if (!wxDirExists(p)) wxMkdir(p); }
        auto* f = new MainFrame; f->Show(); wxArrayString a; for (int i = 1; i < argc; i++) a.Add(argv[i]); f->CallAfter([f, a] { f->startPlugins(); for (auto& p : a) if (!p.StartsWith("-")) f->openPath(p); }); return true; }
    // Script errors arrive as exceptions; report them and keep the job open.
    bool OnExceptionInMainLoop() override { try { throw; } catch (const std::exception& e) { wxMessageBox(U(e.what()), "KerfCAM", wxOK | wxICON_ERROR); } catch (...) { wxMessageBox("Something went wrong in that command. Save your job under a new name to be safe.", "KerfCAM", wxOK | wxICON_ERROR); } return true; }
};
wxIMPLEMENT_APP(App);
