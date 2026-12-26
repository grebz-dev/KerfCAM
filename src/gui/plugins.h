// Runs SheetCam-style Lua plugins: scripts that use wx.* and sc.* and add their own menu items.
#pragma once
#include <memory>

#include "canvas.h"

class PluginHost {
public:
    virtual ~PluginHost() = default;
    virtual int addPluginMenu(const wxString& section, const wxString& label, const wxString& help, int kind) = 0;   // returns the menu id
    virtual void checkPluginMenu(int id, bool on) = 0;
    virtual void runAction(const std::string& action) = 0;   // "zoomJob", "zoomMaterial", "estimate", ...
    virtual Host& host() = 0;
    virtual Canvas& canvas() = 0;
    virtual wxWindow* window() = 0;
};

struct PluginInfo { std::string file, name, about, error; bool enabled = true, hasOptions = false; };

class Plugins {
public:
    explicit Plugins(PluginHost& h);
    ~Plugins();
    void loadAll();
    std::vector<PluginInfo> list() const;
    bool handle(int menuId);            // true when a plugin owns the menu item
    void showDialog();                  // the Plugins > Manage window
    static std::string folder();        // the user's own plugin folder

private:
    struct Impl; std::unique_ptr<Impl> m;
};
