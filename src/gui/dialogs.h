// All dialogs. Each edit function works on a copy and returns true when the user pressed OK.
#pragma once
#include "common.h"

bool askValue(wxWindow* parent, const wxString& title, const wxString& label, UnitKind unit, const kc::Job* job, double& v);
bool askPoint(wxWindow* parent, const wxString& title, const wxString& text, const kc::Job* job, kc::Pt& p);

struct ArraySpec { int cols = 2, rows = 1; double x = 5, y = 5; bool grid = false, offsetRows = false; double ox = 0, oy = 0; };
bool editArray(wxWindow* parent, const kc::Job& job, const kc::Box& partSize, ArraySpec& a);
bool editStart(wxWindow* parent, const kc::Job& job, kc::StartPoint& sp, bool noOffset);
bool editGrid(wxWindow* parent, const kc::Job& job);

bool editTool(wxWindow* parent, kc::Job& job, int index);              // index -1 to add: see addTool
int addTool(wxWindow* parent, kc::Job& job, bool snippet);             // index of the new tool, or -1
bool editToolTable(wxWindow* parent, kc::Job& job);
bool editOperation(wxWindow* parent, kc::Job& job, int part, kc::Operation& op, bool isNew, std::function<void()> tabs = {});

bool editJobOptions(wxWindow* parent, kc::Job& job, int page = 0);
bool editMachine(wxWindow* parent, kc::Job& job, int page = 0);
bool editApplicationOptions(wxWindow* parent);
bool editPathRules(wxWindow* parent, kc::Job& job);
bool askImport(wxWindow* parent, const wxString& file, bool hasPart, kc::ImportOptions& o);

void showCode(wxWindow* parent, const wxString& path, const std::string& code, bool script = false);
void showReport(wxWindow* parent, const kc::Job& job, const kc::Program& prog);
void showCalculator(wxWindow* parent, const kc::Job* job);
const kc::PostInfo& currentPostInfo(bool reload = false);
