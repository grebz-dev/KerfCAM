#include <wx/dir.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/stdpaths.h>

#include <cmath>

#include "common.h"

using namespace kc;

Settings& settings() { static Settings s; return s; }

std::string Settings::userDir() const {
    wxString d = wxStandardPaths::Get().GetUserDataDir();
    if (!wxDirExists(d)) wxFileName::Mkdir(d, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    return S(d);
}
std::string Settings::programDir() const {
    // Next to the program on Windows and in a build folder, or in share/kerfcam once installed.
    wxString exe = wxPathOnly(wxStandardPaths::Get().GetExecutablePath());
    for (wxString d : {exe, exe + "/../share/kerfcam", exe + "/../.."}) if (wxDirExists(d + "/posts") && wxDirExists(d + "/plugins")) { wxFileName f = wxFileName::DirName(d); f.Normalize(wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE); return S(f.GetPath()); }
    return S(exe);
}
std::vector<std::string> Settings::postDirs() const { return {userDir() + "/posts", programDir() + "/posts"}; }
std::string Settings::postPath() const {
    std::string n = p.str("Post"); if (n.empty()) return "";
    if (wxFileExists(U(n))) return n;
    for (auto& d : postDirs()) if (wxFileExists(U(d + "/" + n))) return d + "/" + n;
    return "";
}
void Settings::load() {
    static const std::pair<const char*, const char*> def[] = {
        {"Inches", "0"}, {"FeedInches", "0"}, {"FeedPerSecond", "0"}, {"Radians", "0"}, {"AnglesCcw", "0"},
        {"Post", ""}, {"PostInches", "0"}, {"PostExt", "tap"}, {"PostFolderFixed", "0"}, {"PostFolder", ""}, {"PostCrlf", "1"}, {"PostRuleNames", "0"},
        {"RotaryCutting", "0"}, {"JetCutting", "1"},
        {"ReverseWheel", "0"}, {"BottomLeft", "0"}, {"StartSize", "8"}, {"ArrowSize", "9"}, {"ArrowSpacing", "90"},
        {"ShowInput", "1"}, {"ShowSegEnds", "0"}, {"ShowPathEnds", "1"}, {"ShowToolPaths", "1"}, {"ShowRapids", "1"}, {"ShowDirections", "0"}, {"ShowMachine", "1"}, {"ShowStarts", "1"}, {"ShowTrueWidth", "0"},
        {"LinkTolerance", "0.01"}, {"ArcTolerance", "0.01"}, {"ArcMinSegs", "4"}, {"RemoveDuplicates", "1"}, {"ImportPosition", "1"}, {"DxfUnits", "0"}, {"DxfPoints", "1"}, {"SvgColours", "0"}, {"ImportScale", "1"},
        {"GridSize", "0"}, {"SnapGrid", "0"}, {"Bump", "1"}, {"CornerSnap", "2"}, {"PierceClearance", "1"}, {"BackupSeconds", "120"}, {"DrillTolerance", "0.1"},
        {"AskSave", "1"}, {"ShowWarnings", "1"}, {"SimRapid", "10000"},
        {"ColBackground", "#1a0505"}, {"ColMachine", "#3d0b0b"}, {"ColMaterial", "#8c6a6a"}, {"ColClosed", "#e8503a"}, {"ColOpen", "#c060ff"}, {"ColToolPath", "#35e070"}, {"ColLead", "#ffe23c"}, {"ColRapid", "#5a8cff"}, {"ColWidth", "#24603a"}, {"ColSelected", "#ffffff"}, {"ColStart", "#3ce0ff"}, {"ColOther", "#806060"}};
    for (auto& d : def) p[d.first] = d.second;
    std::string t; if (!readFile(userDir() + "/settings.ini", t)) return;
    Ini saved = parseIni(t, true); for (auto& kv : saved["Settings"]) p[kv.first] = kv.second;
}
void Settings::save() const { Ini i; i["Settings"] = p; writeFile(userDir() + "/settings.ini", writeIni(i, true)); }
wxColour Settings::colour(const std::string& k) const { wxColour c(U(p.str(k))); return c.IsOk() ? c : *wxWHITE; }

ImportOptions Settings::importOptions() const {
    ImportOptions o; o.scale = p.num("ImportScale", 1); o.position = p.integer("ImportPosition", 1); o.linkTolerance = p.num("LinkTolerance", 0.01); o.arcTolerance = p.num("ArcTolerance", 0.01); o.arcMinSegments = p.integer("ArcMinSegs", 4);
    o.removeDuplicates = p.flag("RemoveDuplicates", true); o.svgColoursAsLayers = p.flag("SvgColours"); o.dxfPointsForDrilling = p.flag("DxfPoints", true); int u = p.integer("DxfUnits"); o.dxfUnitScale = u == 1 ? 1 : u == 2 ? 25.4 : 0;
    return o;
}
PathSettings Settings::pathSettings() const { PathSettings s; s.pierceClearance = std::max(1.0, p.num("PierceClearance", 1)); return s; }

static double unitScale(UnitKind k) {
    const Settings& s = settings();
    switch (k) {
    case U_LINEAR: return s.inch() ? 25.4 : 1;
    case U_FEED: return (s.feedInch() ? 25.4 : 1) * (s.p.flag("FeedPerSecond") ? 60 : 1);
    case U_ANGLE: return s.p.flag("Radians") ? 1 : PI / 180;
    case U_PERCENT: return 0.01;
    default: return 1;
    }
}
static wxString unitName(UnitKind k) {
    const Settings& s = settings();
    switch (k) {
    case U_LINEAR: return s.inch() ? " in" : " mm";
    case U_FEED: return wxString(s.feedInch() ? " in" : " mm") + (s.p.flag("FeedPerSecond") ? "/sec" : "/min");
    case U_ANGLE: return s.p.flag("Radians") ? " rad" : " degrees";
    case U_TIME: return " s";
    case U_PERCENT: return " %";
    default: return "";
    }
}
wxString formatValue(double v, UnitKind k, bool unit) {
    if (k == U_INT) return wxString::Format("%d", (int)std::lround(v));
    double x = v / unitScale(k); int dec = k == U_LINEAR && settings().inch() ? 5 : 4;
    std::string t = formatNumber(x, dec == 5 ? "0.#####" : "0.####"); if (t == "-0") t = "0";
    return U(t) + (unit ? unitName(k) : wxString());
}
bool parseValue(const wxString& text, UnitKind k, const Job* job, double& out, wxString* err) {
    std::string e; auto vars = job ? job->variableValues() : std::map<std::string, double, NoCaseLess>();
    if (evaluate(S(text), vars, unitScale(k), out, &e)) return true;
    if (err) *err = U(e);
    return false;
}
wxString postTime(double s) { int t = (int)std::lround(s); return t >= 3600 ? wxString::Format("%d h %02d min", t / 3600, t / 60 % 60) : t >= 60 ? wxString::Format("%d min %02d s", t / 60, t % 60) : wxString::Format("%d s", t); }

// ------------------------------------------------------------------ icons
// All artwork is drawn here on a 20 unit square, so it stays sharp at any size.
wxBitmap makeIcon(const std::string& n, int size) {
    wxImage img(size, size); img.InitAlpha(); std::fill(img.GetAlpha(), img.GetAlpha() + size * size, 0);
    {
        std::unique_ptr<wxGraphicsContext> g(wxGraphicsContext::Create(img)); g->Scale(size / 20.0, size / 20.0); g->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        const wxColour ink(40, 44, 52), blue(20, 105, 190), green(20, 140, 60), red(200, 40, 30), amber(225, 150, 0), grey(140, 145, 150), dark(45, 25, 25), lime(90, 230, 120);
        auto pen = [&](wxColour c, double w = 1.6) { g->SetPen(g->CreatePen(wxGraphicsPenInfo(c, w))); };
        auto fill = [&](wxColour c) { g->SetBrush(wxBrush(c)); }; auto none = [&] { g->SetBrush(*wxTRANSPARENT_BRUSH); }; auto nopen = [&] { g->SetPen(*wxTRANSPARENT_PEN); };
        auto line = [&](std::initializer_list<double> v) { auto p = g->CreatePath(); auto i = v.begin(); double x = *i++, y = *i++; p.MoveToPoint(x, y); while (i != v.end()) { x = *i++; y = *i++; p.AddLineToPoint(x, y); } g->StrokePath(p); };
        auto poly = [&](std::initializer_list<double> v) { auto p = g->CreatePath(); auto i = v.begin(); double x = *i++, y = *i++; p.MoveToPoint(x, y); while (i != v.end()) { x = *i++; y = *i++; p.AddLineToPoint(x, y); } p.CloseSubpath(); g->DrawPath(p); };
        auto text = [&](const wxString& s, wxColour c, double x, double y, double pt, bool bold = true) { g->SetFont(wxFontInfo(wxSize(0, (int)(pt * 1.35))).Family(wxFONTFAMILY_SWISS).Bold(bold), c); double w, h; g->GetTextExtent(s, &w, &h); g->DrawText(s, x - w / 2, y - h / 2); };
        auto screen = [&] { nopen(); fill(dark); g->DrawRoundedRectangle(1, 1, 18, 18, 2.5); none(); };
        auto glass = [&](const wxString& s) { pen(blue, 1.8); none(); g->DrawEllipse(2, 2, 12, 12); pen(ink, 2.6); line({12.5, 12.5, 18, 18}); if (s == "+") { pen(ink, 1.6); line({8, 5, 8, 11}); line({5, 8, 11, 8}); } else if (s == "-") { pen(ink, 1.6); line({5, 8, 11, 8}); } else text(s, ink, 8, 8, 7); };
        auto arrow = [&](wxColour c, double x, double y) { pen(*wxWHITE, 0.8); fill(c); poly({x, y, x, y + 12, x + 3, y + 9.4, x + 5, y + 14, x + 7.2, y + 13, x + 5.2, y + 8.6, x + 9, y + 8.4}); };

        if (n == "post") { nopen(); fill(green); g->DrawRoundedRectangle(1.5, 1.5, 17, 17, 3); text("P", *wxWHITE, 10, 10, 11); }
        else if (n == "report") { pen(ink, 1.2); fill(*wxWHITE); g->DrawRectangle(3.5, 1.5, 12, 16); pen(blue, 1.2); for (int y = 5; y < 16; y += 3) line({6, (double)y, 13, (double)y}); }
        else if (n == "print") { pen(ink, 1.2); fill(*wxWHITE); g->DrawRectangle(5, 2, 10, 6); fill(grey); g->DrawRoundedRectangle(2, 7, 16, 7, 1.5); fill(*wxWHITE); g->DrawRectangle(5, 12, 10, 6); }
        else if (n == "open") { pen(ink, 1.1); fill(wxColour(245, 200, 90)); poly({2, 5, 7, 5, 9, 7, 17, 7, 17, 16, 2, 16}); fill(wxColour(255, 222, 130)); poly({2, 16, 5, 9.5, 19, 9.5, 16.5, 16}); }
        else if (n == "import") { pen(ink, 1.1); fill(*wxWHITE); g->DrawRectangle(2.5, 2.5, 12, 15); pen(red, 1.5); none(); g->DrawEllipse(5, 5, 6, 6); pen(blue, 2); line({19, 13, 9, 13}); line({12, 10, 9, 13, 12, 16}); }
        else if (n == "save") { pen(ink, 1.1); fill(blue); g->DrawRoundedRectangle(2, 2, 16, 16, 1.5); fill(*wxWHITE); g->DrawRectangle(5, 2.5, 10, 6); g->DrawRectangle(4.5, 11, 11, 7); }
        else if (n == "undo") { pen(blue, 2); none(); auto p = g->CreatePath(); p.AddArc(11, 11, 6, -PI * 0.9, PI * 0.5, true); g->StrokePath(p); nopen(); fill(blue); poly({1.5, 9.5, 8, 4, 8.5, 11}); }
        else if (n == "input") { screen(); pen(wxColour(240, 90, 70), 1.7); g->DrawRectangle(4, 4, 7, 7); g->DrawEllipse(9.5, 9.5, 7, 7); }
        else if (n == "segends") { screen(); pen(wxColour(240, 90, 70), 1.4); line({3, 14, 8, 6, 13, 12, 17, 5}); nopen(); fill(*wxWHITE); for (auto q : {wxPoint2DDouble(3, 14), wxPoint2DDouble(8, 6), wxPoint2DDouble(13, 12), wxPoint2DDouble(17, 5)}) g->DrawEllipse(q.m_x - 1.4, q.m_y - 1.4, 2.8, 2.8); }
        else if (n == "pathends") { screen(); pen(wxColour(200, 110, 255), 1.4); line({3, 14, 8, 6, 13, 12, 17, 5}); nopen(); fill(*wxWHITE); g->DrawEllipse(1.6, 12.4, 3.4, 3.4); g->DrawEllipse(15.2, 3.4, 3.4, 3.4); }
        else if (n == "toolpaths") { screen(); pen(wxColour(240, 90, 70), 1.3); g->DrawRectangle(6, 6, 8, 8); pen(lime, 1.5); g->DrawRoundedRectangle(3.2, 3.2, 13.6, 13.6, 3); }
        else if (n == "rapids") { screen(); pen(wxColour(120, 165, 255), 1.4); line({3, 16, 7, 12}); line({9, 10, 12, 7}); line({14, 5, 17, 2.5}); pen(lime, 1.4); g->DrawEllipse(3, 3, 5, 5); g->DrawEllipse(12, 12, 5, 5); }
        else if (n == "directions") { screen(); pen(lime, 1.5); line({2.5, 10, 17, 10}); nopen(); fill(wxColour(255, 226, 60)); poly({8, 6, 15, 10, 8, 14}); }
        else if (n == "machine") { screen(); nopen(); fill(wxColour(115, 45, 45)); g->DrawRectangle(3, 5, 14, 12); pen(*wxWHITE, 1); line({3, 3, 3, 17, 17, 17}); }
        else if (n == "starts") { screen(); pen(lime, 1.4); g->DrawEllipse(6, 6, 9, 9); nopen(); fill(wxColour(60, 224, 255)); g->DrawEllipse(3.4, 8.3, 4.6, 4.6); }
        else if (n == "truewidth") { screen(); pen(wxColour(50, 140, 80), 6); line({5, 15, 15, 5}); pen(lime, 1.2); line({5, 15, 15, 5}); }
        else if (n == "zoomin") glass("+"); else if (n == "zoomout") glass("-"); else if (n == "zoompart") glass("P"); else if (n == "zoomjob") glass("J"); else if (n == "zoommaterial") glass("M"); else if (n == "zoommachine") glass("T");
        else if (n == "zoomwindow") { glass(""); pen(ink, 1); g->DrawRectangle(5, 5.5, 6, 5); }
        else if (n == "pan") arrow(ink, 5, 2);
        else if (n == "startmode") { arrow(ink, 2, 2); text("S", blue, 14.5, 12, 8); }
        else if (n == "tabmode") { arrow(ink, 2, 2); text("T", amber, 14.5, 12, 8); }
        else if (n == "contourmode") { arrow(ink, 2, 2); text("C", red, 14.5, 12, 8); }
        else if (n == "nest") { pen(blue, 1.6); line({10, 2, 10, 18}); line({2, 10, 18, 10}); nopen(); fill(blue); poly({10, 0.8, 7.4, 4.4, 12.6, 4.4}); poly({10, 19.2, 7.4, 15.6, 12.6, 15.6}); poly({0.8, 10, 4.4, 7.4, 4.4, 12.6}); poly({19.2, 10, 15.6, 7.4, 15.6, 12.6}); }
        else if (n == "align") { pen(ink, 1.5); none(); g->DrawRectangle(5, 5, 10, 10); nopen(); fill(red); g->DrawEllipse(3, 13, 4, 4); g->DrawEllipse(13, 3, 4, 4); }
        else if (n == "simulate") { nopen(); fill(green); poly({5, 3, 17, 10, 5, 17}); }
        else if (n == "measure") { pen(ink, 1); fill(wxColour(250, 215, 90)); poly({1.5, 13, 13, 1.5, 18.5, 7, 7, 18.5}); line({5, 9.8, 7, 11.8}); line({8, 6.8, 10, 8.8}); line({11, 3.8, 13, 5.8}); }
        else if (n == "newtool") { nopen(); fill(grey); poly({6, 1, 14, 1, 14, 8, 11.5, 12, 8.5, 12, 6, 8}); fill(amber); poly({9, 12.5, 11, 12.5, 10, 19}); }
        else if (n == "snippet") text("G", ink, 10, 10, 13);
        else if (n == "tooltable") { pen(ink, 1.1); fill(*wxWHITE); g->DrawRectangle(2, 3, 16, 14); nopen(); fill(blue); g->DrawRectangle(2.5, 3.5, 15, 3.5); pen(ink, 0.9); line({2, 10.5, 18, 10.5}); line({2, 14, 18, 14}); line({7.5, 7, 7.5, 17}); }
        else if (n == "jetop") { nopen(); fill(grey); poly({7, 1, 13, 1, 11.5, 7, 8.5, 7}); fill(amber); poly({9, 7.5, 11, 7.5, 10.6, 12, 9.4, 12}); pen(red, 2.2); line({2, 13, 8.4, 13}); line({11.6, 13, 18, 13}); pen(amber, 1.2); line({10, 13, 7, 18}); line({10, 13, 10, 18.5}); line({10, 13, 13, 18}); }
        else if (n == "drillop") { nopen(); fill(grey); poly({8, 1, 12, 1, 12, 10, 10, 12.5, 8, 10}); pen(red, 1.8); none(); g->DrawEllipse(4, 12, 12, 6); }
        else if (n == "varop") text("V", blue, 10, 10, 13);
        else if (n == "moveop") { pen(ink, 1.6); line({4, 16, 15, 5}); nopen(); fill(ink); poly({17.5, 2.5, 10.5, 5, 15, 9.5}); fill(blue); g->DrawEllipse(1.5, 14, 4.5, 4.5); }
        else if (n == "calculator") { pen(ink, 1.1); fill(wxColour(225, 228, 232)); g->DrawRoundedRectangle(3, 1.5, 14, 17, 1.5); nopen(); fill(green); g->DrawRectangle(5, 3.5, 10, 4); fill(ink); for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++) g->DrawRectangle(5 + x * 3.7, 9.4 + y * 2.9, 2.5, 1.9); }
        else if (n == "lock") { pen(ink, 1.8); none(); auto p = g->CreatePath(); p.MoveToPoint(6.5, 9); p.AddLineToPoint(6.5, 6.5); p.AddArc(10, 6.5, 3.5, PI, 0, true); p.AddLineToPoint(13.5, 9); g->StrokePath(p); nopen(); fill(amber); g->DrawRoundedRectangle(4, 9, 12, 9, 1.5); }
        else if (n == "app") { nopen(); fill(wxColour(45, 25, 25)); g->DrawRoundedRectangle(0.5, 0.5, 19, 19, 4); pen(lime, 1.6); none(); g->DrawRoundedRectangle(4, 7.5, 12, 9, 2.5); fill(amber); nopen(); poly({8, 1.5, 12, 1.5, 10, 8}); }
        else text("?", ink, 10, 10, 12);
    }
    return wxBitmap(img);
}
