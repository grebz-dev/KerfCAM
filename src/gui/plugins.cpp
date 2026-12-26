#include "plugins.h"

#include <wx/checklst.h>
#include <wx/dir.h>
#include <wx/filedlg.h>
#include <wx/filename.h>

#include <map>
#include <set>

#include "wxbind/include/wxadv_bind.h"
#include "wxbind/include/wxbase_bind.h"
#include "wxbind/include/wxcore_bind.h"
#include "wxlua/wxlua.h"
#include "wxlua/wxlua_bind.h"

using namespace kc;

static const char* kApp = R"LUA(
local kc = _kc
sc.wxEVT_ACTION = wx.wxEVT_COMMAND_MENU_SELECTED
sc.actZOOM_PART = 1; sc.actZOOM_JOB = 2; sc.actZOOM_MATERIAL = 3; sc.actZOOM_MACHINE = 4; sc.actPOST_ESTIMATE = 5; sc.actRUN_POST = 6
sc.zoomPART = 0; sc.zoomJOB = 1; sc.zoomMATERIAL = 2; sc.zoomMACHINE = 3

local app = {}
local path = "/&Plugins"
function app:SetMenuPath(p) path = p end
function app:AddMenu(handler, section, label, help, bitmap, kind) return kc.addMenu(handler, section or "Plugins", label or "", help or "", kind or 0) end
function app:CheckMenu(id, on) kc.checkMenu(id, on) end
function app:UpdateBars() end
function app:GetTopWindow() return kc.topWindow() end
function app:Refresh() kc.refresh() end
function app:GetVersion() return kc.version() end
function sc.scApp() return app end
local actions = { [1] = "zoomPart", [2] = "zoomJob", [3] = "zoomMaterial", [4] = "zoomMachine", [5] = "estimate", [6] = "post" }
local manager = { RunAction = function(_, id) kc.action(actions[id] or tostring(id)) end }
manager.Run = manager.RunAction; manager.DoAction = manager.RunAction
sc.wxActionManager = setmetatable({ Get = function() return manager end }, { __index = manager })

local display = {}
function display:PushViewPoint() kc.pushView() end
function display:PopViewPoint() kc.popView() end
function display:ZoomTo(n) kc.zoomTo(n) end
function display:Render() kc.refresh() end
display.Refresh = display.Render
function display:GetBitmap() return kc.bitmap() end
function display:ScreenToCoord(x, y) local a, b = kc.toWorld(x, y); return { x = a, y = b } end
function display:CoordToScreen(x, y) local a, b = kc.toScreen(x, y); return { x = a, y = b } end
_kcParts.glDisplay = display
)LUA";

struct Loaded { PluginInfo info; wxLuaState state; std::unique_ptr<ScContext> ctx; };
struct Plugins::Impl {
    PluginHost& host; std::vector<std::unique_ptr<Loaded>> all; std::set<std::string> off;
    explicit Impl(PluginHost& h) : host(h) {}
    void load(const std::string& path);
};

// There is one main window, so the Lua callbacks reach it through these.
static PluginHost* g_host = nullptr;
static std::map<int, wxEvtHandler*> g_menus;

static int c_addMenu(lua_State* L) {
    auto* h = (wxEvtHandler*)wxluaT_getuserdatatype(L, 1, wxluatype_wxEvtHandler); int kind = (int)luaL_optnumber(L, 5, 0);
    int id = g_host->addPluginMenu(U(luaL_checkstring(L, 2)), U(luaL_checkstring(L, 3)), U(luaL_optstring(L, 4, "")), kind); g_menus[id] = h; lua_pushnumber(L, id); return 1;
}
static int c_checkMenu(lua_State* L) { g_host->checkPluginMenu((int)luaL_checknumber(L, 1), lua_toboolean(L, 2)); return 0; }
static int c_topWindow(lua_State* L) { wxluaT_pushuserdatatype(L, g_host->window(), wxluatype_wxWindow, false); return 1; }
static int c_refresh(lua_State*) { g_host->canvas().Refresh(); g_host->canvas().Update(); return 0; }
static int c_version(lua_State* L) { lua_pushstring(L, KERFCAM_VERSION); return 1; }
static int c_action(lua_State* L) { g_host->runAction(luaL_checkstring(L, 1)); return 0; }
static int c_pushView(lua_State*) { auto& c = g_host->canvas(); c.viewStack.push_back(c.view); return 0; }
static int c_popView(lua_State*) { auto& c = g_host->canvas(); if (!c.viewStack.empty()) { c.view = c.viewStack.back(); c.viewStack.pop_back(); c.Refresh(); } return 0; }
static int c_zoomTo(lua_State* L) { int n = (int)luaL_checknumber(L, 1); if (n >= 0 && n <= 3) g_host->canvas().zoomTo((ZoomTarget)n); return 0; }
static int c_bitmap(lua_State* L) { auto* b = new wxBitmap(g_host->canvas().snapshotBitmap()); wxluaO_addgcobject(L, b, wxluatype_wxBitmap); wxluaT_pushuserdatatype(L, b, wxluatype_wxBitmap, true); return 1; }
static int c_toWorld(lua_State* L) { Pt p = g_host->canvas().toWorld(wxPoint((int)luaL_checknumber(L, 1), (int)luaL_checknumber(L, 2))); lua_pushnumber(L, p.x); lua_pushnumber(L, p.y); return 2; }
static int c_toScreen(lua_State* L) { auto p = g_host->canvas().toScreen({luaL_checknumber(L, 1), luaL_checknumber(L, 2)}); lua_pushnumber(L, p.m_x); lua_pushnumber(L, p.m_y); return 2; }

void Plugins::Impl::load(const std::string& path) {
    auto p = std::make_unique<Loaded>(); p->info.file = path; p->info.name = stem(path); p->info.enabled = !off.count(baseName(path)); std::string src;
    if (p->info.enabled) {
        lua_State* L = luaL_newstate(); luaL_openlibs(L); p->state = wxLuaState(L, wxLUASTATE_SETSTATE | wxLUASTATE_OPENBINDINGS); p->state.SetEventHandler(host.window()->GetEventHandler());
        p->ctx = std::make_unique<ScContext>(); p->ctx->job = &host.host().job(); p->ctx->programDir = settings().programDir(); Host* h = &host.host(); p->ctx->changed = [h] { h->jobChanged(); };
        installSc(L, p->ctx.get()); lua_getglobal(L, "_kc");
        static const luaL_Reg f[] = {{"addMenu", c_addMenu}, {"checkMenu", c_checkMenu}, {"topWindow", c_topWindow}, {"refresh", c_refresh}, {"version", c_version}, {"action", c_action}, {"pushView", c_pushView}, {"popView", c_popView}, {"zoomTo", c_zoomTo}, {"bitmap", c_bitmap}, {"toWorld", c_toWorld}, {"toScreen", c_toScreen}, {nullptr, nullptr}};
        for (const luaL_Reg* r = f; r->name; r++) { lua_pushcfunction(L, r->func); lua_setfield(L, -2, r->name); } lua_pop(L, 1);
        std::string dir = path.substr(0, path.find_last_of("/\\")), err; lua_getglobal(L, "package"); lua_pushstring(L, (dir + "/?.lua;" + settings().programDir() + "/plugins/?.lua").c_str()); lua_setfield(L, -2, "path"); lua_pop(L, 1);
        if (!runLua(L, kApp, "sc", err) || !readFile(path, src) || !runLua(L, src, baseName(path), err)) p->info.error = err.empty() ? "The file could not be read." : err;
        else {
            lua_getglobal(L, "OnShowOptions"); p->info.hasOptions = lua_isfunction(L, -1); lua_pop(L, 1);
            runLua(L, "if type(OnAbout) == 'function' then local t = {} local c = { AppendText = function(_, s) t[#t + 1] = tostring(s) end, WriteText = function(_, s) t[#t + 1] = tostring(s) end, SetValue = function(_, s) t = { tostring(s) } end }\nOnAbout({ GetTextCtrl = function() return c end, Skip = function() end }) _kcAbout = table.concat(t) end", "OnAbout", err);
            lua_getglobal(L, "_kcAbout"); if (lua_isstring(L, -1)) p->info.about = lua_tostring(L, -1); lua_pop(L, 1);
        }
    }
    all.push_back(std::move(p));
}

Plugins::Plugins(PluginHost& h) : m(new Impl(h)) { g_host = &h; }
Plugins::~Plugins() { g_menus.clear(); for (auto& p : m->all) p->state.CloseLuaState(true); m->all.clear(); g_host = nullptr; }
std::string Plugins::folder() { return settings().userDir() + "/plugins"; }
void Plugins::loadAll() {
    static bool bound = false; if (!bound) { bound = true; wxLuaBinding_wxlua_init(); wxLuaBinding_wxbase_init(); wxLuaBinding_wxcore_init(); wxLuaBinding_wxadv_init(); }
    for (auto& s : split(settings().p.str("PluginsOff"), '|')) if (!s.empty()) m->off.insert(s);
    // A plugin is a .scplugin or .lua file directly in a plugin folder. Files in subfolders are its helpers.
    std::set<std::string> seen;
    for (auto& d : {folder(), settings().programDir() + "/plugins"}) { if (!wxDirExists(U(d))) continue; wxArrayString f; for (auto e : {"*.scplugin", "*.lua"}) wxDir::GetAllFiles(U(d), &f, e, wxDIR_FILES); f.Sort(); for (auto& x : f) if (seen.insert(S(wxFileNameFromPath(x))).second) m->load(S(x)); }
}
std::vector<PluginInfo> Plugins::list() const { std::vector<PluginInfo> r; for (auto& p : m->all) r.push_back(p->info); return r; }
bool Plugins::handle(int id) {
    auto i = g_menus.find(id); if (i == g_menus.end()) return false;
    if (i->second) { wxCommandEvent e(wxEVT_COMMAND_MENU_SELECTED, id); e.SetEventObject(g_host->window()); i->second->ProcessEvent(e); }
    return true;
}
void Plugins::showDialog() {
    wxDialog d(m->host.window(), wxID_ANY, "Plugins", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER); auto* v = new wxBoxSizer(wxVERTICAL); wxArrayString n; for (auto& p : m->all) n.Add(U(p->info.name) + (p->info.error.empty() ? "" : " (did not load)"));
    auto* l = new wxCheckListBox(&d, wxID_ANY, wxDefaultPosition, d.FromDIP(wxSize(460, 150)), n); auto* t = new wxTextCtrl(&d, wxID_ANY, "", wxDefaultPosition, d.FromDIP(wxSize(460, 130)), wxTE_MULTILINE | wxTE_READONLY); for (size_t i = 0; i < m->all.size(); i++) l->Check((unsigned)i, m->all[i]->info.enabled);
    v->Add(l, 1, wxEXPAND | wxALL, 6); v->Add(t, 1, wxEXPAND | wxLEFT | wxRIGHT, 6); auto* b = new wxBoxSizer(wxHORIZONTAL); auto* add = new wxButton(&d, wxID_ANY, "Import plugin..."); auto* opt = new wxButton(&d, wxID_ANY, "Options..."); opt->Disable(); b->Add(add, 0, wxALL, 5); b->Add(opt, 0, wxALL, 5); v->Add(b); v->Add(new wxStaticText(&d, wxID_ANY, "Changes take effect the next time KerfCAM starts."), 0, wxLEFT, 8); v->Add(d.CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, 6); d.SetSizerAndFit(v);
    l->Bind(wxEVT_LISTBOX, [&](wxCommandEvent&) { int i = l->GetSelection(); if (i < 0) return; auto& p = m->all[i]->info; t->SetValue(U(p.error.empty() ? p.about : p.error) + "\n\n" + U(p.file)); opt->Enable(p.hasOptions && p.error.empty()); });
    opt->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { int i = l->GetSelection(); if (i < 0) return; std::string e; lua_State* L = m->all[i]->state.GetLuaState(); if (!runLua(L, "OnShowOptions({ Skip = function() end, GetParent = function() return _kc.topWindow() end })", "OnShowOptions", e)) wxMessageBox(U(e), "Plugin", wxOK | wxICON_ERROR, &d); });
    add->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        wxFileDialog x(&d, "Import a plugin", "", "", "Plugins (*.scplugin;*.lua)|*.scplugin;*.lua", wxFD_OPEN | wxFD_FILE_MUST_EXIST); if (x.ShowModal() != wxID_OK) return;
        if (wxMessageBox("A plugin can read and change files on this computer. Only import plugins from people you trust.\n\nImport " + wxFileNameFromPath(x.GetPath()) + "?", "Import plugin", wxYES_NO | wxICON_QUESTION, &d) != wxYES) return;
        wxString to = U(folder()); if (!wxDirExists(to)) wxMkdir(to); if (!wxCopyFile(x.GetPath(), to + "/" + wxFileNameFromPath(x.GetPath()))) wxMessageBox("The plugin could not be copied.", "Import plugin", wxOK | wxICON_ERROR, &d); });
    if (d.ShowModal() != wxID_OK) return; std::string off; for (size_t i = 0; i < m->all.size(); i++) if (!l->IsChecked((unsigned)i)) off += (off.empty() ? "" : "|") + baseName(m->all[i]->info.file); settings().p.set("PluginsOff", off); settings().save();
}
