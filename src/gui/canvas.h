// The drawing view: shows the sheet, parts and tool paths, and handles all mouse editing.
#pragma once
#include <set>

#include "common.h"

enum Mode { M_PAN, M_STARTS, M_TABS, M_CONTOURS, M_NEST, M_ALIGN };
enum ZoomTarget { Z_JOB = 1, Z_MATERIAL = 2, Z_MACHINE = 3, Z_PART = 0 };

// What the view needs from the main window.
class Host {
public:
    virtual ~Host() = default;
    virtual kc::Job& job() = 0;
    virtual int currentPart() const = 0;            // -1 when there is none
    virtual void selectPart(int i) = 0;
    virtual int currentOp() const = 0;              // index into the source part's operations, -1 when none
    virtual void snapshot(const wxString& what) = 0;   // call before changing the job
    virtual void jobChanged(bool paths = true) = 0;    // recalculate and redraw
    virtual void moved() = 0;                          // a drag is in progress: update the position boxes only
    virtual void showCursor(kc::Pt p, const wxString& extra) = 0;
    virtual void hint(const wxString& s) = 0;
    virtual void setMode(Mode m) = 0;
};

class Canvas : public wxPanel {
public:
    Canvas(wxWindow* parent, Host& host);

    kc::Program program;
    void rebuildShapes();                    // after program or the job geometry changes
    Mode mode() const { return m_mode; }
    void setMode(Mode m);
    void zoomTo(ZoomTarget t);
    void zoomBy(double f, wxPoint at = wxDefaultPosition);
    void startZoomWindow();
    void startMeasure();
    void cancelTool();
    void planView();
    bool isLayerHidden(int part, const std::string& layer) const;

    struct View { double scale = 0.5; kc::Pt centre{500, 500}; double yaw = 0, pitch = 0; };
    std::vector<View> viewStack;
    View view;
    wxBitmap snapshotBitmap(int w = 0, int h = 0);
    kc::Pt toWorld(wxPoint p) const;
    wxPoint2DDouble toScreen(kc::Pt p, double z = 0) const;

    std::set<int> selParts;                  // parts selected for nesting
    std::set<int> selContours;               // contours of the current part's drawing
    int quickSequence = -1;                  // next number while setting the cut order by clicking
    double simAt = -1;                       // distance along the program, or -1 when idle
    bool simPosition(double seconds, kc::Pt& p, bool& cutting, int& cut, double& total) const;
    double simSeconds = -1;

    // Contour commands, also offered in the menu.
    void moveContours(const std::string& layer, bool copy);
    void deleteContours();
    void joinContours(double gap);
    void reverseContours();
    void arrayDialog();
    void copyParts(bool duplicate);
    void deleteParts();
    void bump(int dx, int dy);

private:
    struct Shape { int part; int contour; bool open, selected; std::vector<kc::Pt> pts; std::vector<kc::Pt> ends; std::string layer; };
    struct Track { int op, part, cut; bool lead; double width; std::vector<kc::Pt> pts; };
    Host& m_host; Mode m_mode = M_PAN;
    std::vector<Shape> m_shapes; std::vector<Track> m_tracks; std::vector<std::pair<kc::Pt, kc::Pt>> m_rapids;
    enum Drag { D_NONE, D_PAN, D_ROTATE, D_PARTS, D_BOX, D_ZOOM } m_drag = D_NONE;
    wxPoint m_down, m_last; kc::Pt m_downWorld; std::vector<std::pair<int, kc::Pt>> m_dragFrom; bool m_dragged = false;
    bool m_zoomWindow = false, m_measure = false, m_measuring = false; kc::Pt m_measureFrom, m_hover; bool m_hoverOk = false; wxPoint m_mouse;
    int m_alignStep = 0; kc::Pt m_alignLocal, m_alignTarget;

    void paint(wxDC& dc, wxSize size);
    void onPaint(wxPaintEvent&);
    void onMouse(wxMouseEvent&);
    void onWheel(wxMouseEvent&);
    void onKey(wxKeyEvent&);
    void click(wxPoint p, bool ctrl);
    void contextMenu();
    void zoomBox(kc::Box b);
    int partAt(kc::Pt p) const;
    int contourAt(kc::Pt p, double* d = nullptr) const;
    int startAt(kc::Pt p) const;
    bool hoverPoint(kc::Pt p, kc::Pt& local, int& contour, bool corners) const;
    kc::Pt snapMeasure(kc::Pt p) const;
    void startProperties(int start);
    void alignClick(kc::Pt p);
};
