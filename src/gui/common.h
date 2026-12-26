// Shared by the interface: settings, units and small helpers.
#pragma once
#include <wx/wx.h>

#include <functional>

#include "../core/post.h"

enum UnitKind { U_LINEAR, U_FEED, U_ANGLE, U_TIME, U_PERCENT, U_NONE, U_INT };

inline wxString U(const std::string& s) { return wxString::FromUTF8(kc::validUtf8(s) ? s : kc::cp1252ToUtf8(s)); }
inline std::string S(const wxString& s) { return std::string(s.utf8_str()); }

// Program settings, kept between runs. Keys are listed in settings.cpp with their defaults.
class Settings {
public:
    kc::Props p;
    void load();
    void save() const;
    bool inch() const { return p.flag("Inches"); }
    bool feedInch() const { return p.flag("FeedInches"); }
    wxColour colour(const std::string& key) const;
    std::string userDir() const;
    std::string programDir() const;
    std::vector<std::string> postDirs() const;
    std::string postPath() const;             // "" when none is chosen
    kc::ImportOptions importOptions() const;
    kc::PathSettings pathSettings() const;
};
Settings& settings();

wxString formatValue(double v, UnitKind k, bool withUnit = true);
// Accepts arithmetic, units and job variables, e.g. "1/8 in" or "MaterialThickness * 2".
bool parseValue(const wxString& text, UnitKind k, const kc::Job* job, double& out, wxString* err = nullptr);
wxString postTime(double seconds);

wxBitmap makeIcon(const std::string& name, int size = 20);
