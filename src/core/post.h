// Runs SheetCam post processors (.scpost): Lua 5.1 scripts with On* callbacks and a post.* API.
#pragma once
#include <functional>

#include "toolpath.h"

struct lua_State;

namespace kc {

struct PostParam { std::string toolType, label, name; int unit = 0; double def = 0, min = 0, max = 0; };
struct PostVar { std::string name; int unit = 0; double min = 0, max = 0; };

struct PostInfo {
    std::string about;                  // text from OnAbout
    std::string forcedExtension;
    std::vector<PostParam> toolParams;  // extra tool settings the post asks for
    std::vector<PostVar> variables;     // names for the "Set post variable" operation
};

struct PostOptions {
    bool inches = false;
    std::string outputName = "untitled.tap";   // appears in the file as fileName
    std::string programDir;                    // folder that holds plugins/ and posts/
    std::string lineEnd = "\n";
    bool ruleNames = false;                    // write path rule names as comments
    std::string date, time;                    // fixed values for tests; empty means now
    // Lets the interface add its wx and sc functions to the script before the post loads.
    std::function<void(lua_State*)> extend;
};

struct PostResult { std::string code, forcedExtension; std::vector<std::string> warnings; };

bool inspectPost(const std::string& postPath, const PostOptions& o, PostInfo& info, std::string& err);
bool runPost(const std::string& postPath, const Job& job, const Program& prog, const PostOptions& o, PostResult& out, std::string& err);

// Loads the sc.* tables that posts and plugins share. job may change between calls.
struct ScContext { Job* job = nullptr; std::string programDir; std::function<void()> changed; };
void installSc(lua_State* L, ScContext* ctx);
// Runs text through Lua's loader; err gets a readable message.
bool runLua(lua_State* L, const std::string& code, const std::string& chunk, std::string& err);

// SheetCam's number pictures: "0.0000", "0.0###", "0000", "0.##".
std::string formatNumber(double v, const std::string& picture);

}  // namespace kc
