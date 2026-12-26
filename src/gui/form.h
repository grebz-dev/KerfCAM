// A page of labelled fields bound to settings.
#pragma once
#include <wx/gbsizer.h>

#include "common.h"

class Form {
public:
    Form(wxWindow* page, kc::Props* props, const kc::Job* job) : m_page(page), m_p(props), m_job(job) {
        m_outer = new wxBoxSizer(wxVERTICAL); page->SetSizer(m_outer); newGrid(m_outer);
    }
    wxWindow* page() const { return m_page; }
    void use(kc::Props* p) { m_p = p; }

    void heading(const wxString& t) {
        auto* box = new wxStaticBoxSizer(wxVERTICAL, m_page, t); m_outer->Add(box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8); newGrid(box);
    }
    void endHeading() { newGrid(m_outer); }
    wxTextCtrl* value(const wxString& label, const std::string& key, UnitKind u, double def = 0) {
        auto* t = new wxTextCtrl(m_page, wxID_ANY, formatValue(m_p->num(key, def), u), wxDefaultPosition, wxSize(m_page->FromDIP(130), -1)); add(label, t);
        kc::Props* p = m_p; const kc::Job* j = m_job;
        m_get.push_back([=](wxString& err) { double v; wxString e; if (!t->IsEnabled()) return true; if (!parseValue(t->GetValue(), u, j, v, &e)) { err = label + ": " + e; t->SetFocus(); return false; }
            // Leave the stored text alone unless the number really changed, so rounding for display never creeps into a job.
            double old = p->num(key, def); if (formatValue(old, u) != formatValue(v, u) || !p->count(key)) p->set(key, v); return true; });
        return t;
    }
    wxTextCtrl* text(const wxString& label, const std::string& key, int width = 220) {
        auto* t = new wxTextCtrl(m_page, wxID_ANY, U(m_p->str(key)), wxDefaultPosition, wxSize(m_page->FromDIP(width), -1)); add(label, t); kc::Props* p = m_p; m_get.push_back([=](wxString&) { p->set(key, S(t->GetValue())); return true; }); return t;
    }
    wxTextCtrl* memo(const wxString& label, const std::string& key, bool mono = false, int height = 110) {
        endHeading(); if (!label.empty()) m_outer->Add(new wxStaticText(m_page, wxID_ANY, label), 0, wxLEFT | wxTOP, 8);
        auto* t = new wxTextCtrl(m_page, wxID_ANY, U(m_p->str(key)), wxDefaultPosition, m_page->FromDIP(wxSize(360, height)), wxTE_MULTILINE | (mono ? wxTE_DONTWRAP : 0)); if (mono) t->SetFont(wxFontInfo(10).Family(wxFONTFAMILY_TELETYPE));
        m_outer->Add(t, 1, wxEXPAND | wxALL, 8); kc::Props* p = m_p; m_get.push_back([=](wxString&) { p->set(key, S(t->GetValue())); return true; }); newGrid(m_outer); return t;
    }
    wxCheckBox* check(const wxString& label, const std::string& key, bool def = false) {
        auto* c = new wxCheckBox(m_page, wxID_ANY, label); c->SetValue(m_p->flag(key, def)); m_grid->Add(c, wxGBPosition(m_row++, 0), wxGBSpan(1, 3), wxALIGN_CENTRE_VERTICAL); kc::Props* p = m_p; m_get.push_back([=](wxString&) { p->set(key, c->GetValue()); return true; }); return c;
    }
    wxChoice* choice(const wxString& label, const std::string& key, const wxArrayString& items, int def = 0) {
        auto* c = new wxChoice(m_page, wxID_ANY, wxDefaultPosition, wxDefaultSize, items); c->SetSelection(std::max(0, std::min((int)items.size() - 1, m_p->integer(key, def)))); add(label, c); kc::Props* p = m_p; m_get.push_back([=](wxString&) { p->set(key, c->GetSelection()); return true; }); return c;
    }
    // A choice that stores a string or number of the caller's choosing.
    wxChoice* pick(const wxString& label, const std::string& key, const std::vector<std::pair<wxString, std::string>>& items) {
        auto* c = new wxChoice(m_page, wxID_ANY); int sel = -1; std::vector<std::string> v; for (auto& i : items) { if (i.second == m_p->str(key)) sel = c->GetCount(); c->Append(i.first); v.push_back(i.second); } if (sel < 0 && !items.empty()) sel = 0; c->SetSelection(sel);
        add(label, c); kc::Props* p = m_p; m_get.push_back([=](wxString&) { int s = c->GetSelection(); if (s >= 0) p->set(key, v[s]); return true; }); return c;
    }
    wxSlider* slider(const wxString& label, const std::string& key, const wxString& lo, const wxString& hi, double def = 0.5, double max = 1) {
        auto* s = new wxSlider(m_page, wxID_ANY, (int)std::lround(m_p->num(key, def) / max * 100), 0, 100, wxDefaultPosition, wxSize(m_page->FromDIP(150), -1)); auto* h = new wxBoxSizer(wxHORIZONTAL);
        h->Add(new wxStaticText(m_page, wxID_ANY, lo), 0, wxALIGN_CENTRE_VERTICAL); h->Add(s, 1, wxLEFT | wxRIGHT, 4); h->Add(new wxStaticText(m_page, wxID_ANY, hi), 0, wxALIGN_CENTRE_VERTICAL); addSizer(label, h);
        kc::Props* p = m_p; m_get.push_back([=](wxString&) { if (s->GetValue() != (int)std::lround(p->num(key, def) / max * 100)) p->set(key, s->GetValue() * max / 100); return true; }); return s;
    }
    void note(const wxString& t) { auto* s = new wxStaticText(m_page, wxID_ANY, t); s->Wrap(m_page->FromDIP(400)); m_grid->Add(s, wxGBPosition(m_row++, 0), wxGBSpan(1, 3)); }
    void add(const wxString& label, wxWindow* w, wxWindow* extra = nullptr) {
        m_grid->Add(new wxStaticText(m_page, wxID_ANY, label), wxGBPosition(m_row, 0), wxDefaultSpan, wxALIGN_CENTRE_VERTICAL); m_grid->Add(w, wxGBPosition(m_row, 1), wxGBSpan(1, extra ? 1 : 2), wxALIGN_CENTRE_VERTICAL); if (extra) m_grid->Add(extra, wxGBPosition(m_row, 2), wxDefaultSpan, wxALIGN_CENTRE_VERTICAL); m_row++;
    }
    void addSizer(const wxString& label, wxSizer* s) { m_grid->Add(new wxStaticText(m_page, wxID_ANY, label), wxGBPosition(m_row, 0), wxDefaultSpan, wxALIGN_CENTRE_VERTICAL); m_grid->Add(s, wxGBPosition(m_row++, 1), wxGBSpan(1, 2), wxEXPAND); }
    void wide(wxWindow* w, int proportion = 0) { m_outer->Add(w, proportion, wxEXPAND | wxALL, 8); newGrid(m_outer); }
    wxButton* button(const wxString& label, std::function<void()> f) { auto* b = new wxButton(m_page, wxID_ANY, label); m_grid->Add(b, wxGBPosition(m_row++, 1), wxGBSpan(1, 2)); b->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { f(); }); return b; }
    void onStore(std::function<bool(wxString&)> f) { m_get.push_back(f); }
    bool store(wxString& err) { for (auto& g : m_get) if (!g(err)) return false; return true; }

private:
    void newGrid(wxSizer* in) { m_grid = new wxGridBagSizer(m_page->FromDIP(5), m_page->FromDIP(8)); in->Add(m_grid, 0, wxALL, 8); m_row = 0; }
    wxWindow* m_page; kc::Props* m_p; const kc::Job* m_job; wxBoxSizer* m_outer; wxGridBagSizer* m_grid = nullptr; int m_row = 0;
    std::vector<std::function<bool(wxString&)>> m_get;
};

// A dialog made of one or more forms, with OK and Cancel.
class FormDialog : public wxDialog {
public:
    FormDialog(wxWindow* parent, const wxString& title, bool tabs);
    Form& page(const wxString& name, kc::Props* p, const kc::Job* job);
    void select(int i);
    bool storeAll();
    bool run();              // true when OK was pressed and everything was valid
private:
    wxBookCtrlBase* m_book = nullptr; wxBoxSizer* m_main; std::vector<std::unique_ptr<Form>> m_forms;
};
