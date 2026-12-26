#pragma once
#include <map>
#include <string>
#include <vector>

namespace kc {

struct NoCaseLess { bool operator()(const std::string& a, const std::string& b) const; };

// Settings as stored in SheetCam files: text keys and values. Unknown keys are kept, so
// a job that passes through KerfCAM does not lose what KerfCAM does not understand.
struct Props : std::map<std::string, std::string, NoCaseLess> {
    std::string str(const std::string& k, const std::string& def = "") const;
    double num(const std::string& k, double def = 0) const;
    int integer(const std::string& k, int def = 0) const { return (int)num(k, def); }
    bool flag(const std::string& k, bool def = false) const { return num(k, def) != 0; }
    void set(const std::string& k, const std::string& v) { (*this)[k] = v; }
    void set(const std::string& k, const char* v) { (*this)[k] = v; }
    void set(const std::string& k, double v);
    void set(const std::string& k, int v) { set(k, double(v)); }
    void set(const std::string& k, bool v) { set(k, v ? 1.0 : 0.0); }
};
using Ini = std::map<std::string, Props, NoCaseLess>;

// escaped: wxFileConfig style escaping, used by .tools files but not by .job files.
Ini parseIni(const std::string& text, bool escaped);
std::string writeIni(const Ini& ini, bool escaped);

std::string fmtNum(double v);                 // shortest text that reads back exactly
bool parseDouble(const std::string& s, double& v);   // locale independent
std::string trim(const std::string& s);
std::string lower(std::string s);
std::vector<std::string> split(const std::string& s, char sep);
std::string baseName(const std::string& path);        // understands / and backslash
std::string stem(const std::string& path);
std::string extension(const std::string& path);       // lower case, without the dot
bool readFile(const std::string& path, std::string& out);   // path is UTF-8
bool writeFile(const std::string& path, const std::string& data);

std::string utf8ToCp1252(const std::string& s);
std::string cp1252ToUtf8(const std::string& s);
bool validUtf8(const std::string& s);

// Arithmetic with named variables and optional units: "2*KerfWidth + 1/8 in".
// The result is in the default unit's base (mm, mm/min, radians, seconds) - unitScale is
// applied to numbers that carry no unit.
bool evaluate(const std::string& expr, const std::map<std::string, double, NoCaseLess>& vars, double unitScale, double& out, std::string* err = nullptr);

}  // namespace kc
