// The sc.* objects that SheetCam exposes to posts and plugins, backed by the current job.
extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}
#include "post.h"

namespace kc {

static const char* kPrelude = R"LUA(
local kc = _kc
function math.hypot(a, b) return math.sqrt(a * a + b * b) end
string.gfind = string.gfind or string.gmatch

sc = sc or {}
-- Units, in the order they are numbered in job files.
sc.unitLINEAR = 0; sc.unitFEED = 1; sc.unitANGULAR = 2; sc.unitTIME = 3; sc.unitTHREAD = 4; sc.unitPERCENT = 5; sc.unitRPM = 6
sc.unit0DECPLACE = 7; sc.unit1DECPLACE = 8; sc.unit2DECPLACE = 9; sc.unit3DECPLACE = 10; sc.unit4DECPLACE = 11; sc.unitBOOLEAN = 12; sc.unitTEXT = 13
sc.ITEM_SEPARATOR = -1; sc.ITEM_NORMAL = 0; sc.ITEM_CHECK = 1; sc.ITEM_RADIO = 2

-- Answers questions that the optional rotary plug-in would answer. A flat sheet is always at zero.
function sc.QueryDll() return 0 end

-- sc.X:Get() and sc.X.Get() are both used in the wild.
local function singleton(obj) return { Get = function() return obj end } end
sc.Globals = singleton({ thisDir = kc.programDir(), GetThisDir = function() return kc.programDir() end })

-- A numeric field that behaves both as SheetCam's wrapped value and as a property.
local function value(read, write)
   local v = {}
   function v:op_get() return read() end
   function v:Get() return read() end
   function v:op_set(x) write(x) end
   function v:Set(x) write(x) end
   return setmetatable(v, { __tostring = function() return tostring(read()) end,
      __add = function(a, b) return (type(a) == "table" and a:op_get() or a) + (type(b) == "table" and b:op_get() or b) end,
      __sub = function(a, b) return (type(a) == "table" and a:op_get() or a) - (type(b) == "table" and b:op_get() or b) end,
      __mul = function(a, b) return (type(a) == "table" and a:op_get() or a) * (type(b) == "table" and b:op_get() or b) end,
      __div = function(a, b) return (type(a) == "table" and a:op_get() or a) / (type(b) == "table" and b:op_get() or b) end,
      __unm = function(a) return -a:op_get() end,
      __lt = function(a, b) return (type(a) == "table" and a:op_get() or a) < (type(b) == "table" and b:op_get() or b) end })
end

local fieldKeys = { feedRate = "Feed rate", plungeRate = "Plunge rate", leadIn = "Lead in", leadOut = "Lead out", kerfWidth = "Kerf width", diameter = "Diameter",
   cutHeight = "Cut height", pierceHeight = "Pierce height", pierceDelay = "Pierce delay", endDelay = "Pause at end of cut", cutDepth = "Cut depth", startDepth = "Start depth" }
local textKeys = { name = "Name", comment = "Comment", layer = "Layer", Type = "Type", class = "Type" }
local intKeys = { tool = "Tool", toolNumber = "Tool number", number = "Tool number", contourMethod = "Contour method", enabled = "Enabled" }

local function propObject(getter, setter, methods)
   return setmetatable({}, {
      __index = function(t, k)
         if methods[k] then return methods[k] end
         if textKeys[k] then return getter(textKeys[k]) end
         if intKeys[k] then return tonumber(getter(intKeys[k])) end
         if fieldKeys[k] then local key = fieldKeys[k]; return value(function() return tonumber(getter(key)) or 0 end, function(x) setter(key, x) end) end
         return tonumber(getter(k)) or getter(k)
      end,
      __newindex = function(t, k, v) setter(textKeys[k] or intKeys[k] or fieldKeys[k] or k, v) end })
end

local bases = { JetOperation = { Operation = 1, OperationWithTool = 1, OperationWithRoundTool = 1, OperationWithLayer = 1 },
   DrillOperation = { Operation = 1, OperationWithTool = 1, OperationWithRoundTool = 1, OperationWithLayer = 1 } }
local function operation(p, i)
   local m = {}
   local o = propObject(function(k) return kc.opGet(p, i, k) end, function(k, v) kc.opSet(p, i, k, tostring(v)) end, m)
   function m.GetClassName() return kc.opGet(p, i, "Type") end
   m.GetClass = m.GetClassName
   function m.GetName() return kc.opGet(p, i, "Name") end
   function m.GetIndex() return i end
   -- Returns nil when the operation is not of that kind, as a failed C++ cast does.
   function m.DynamicCast(_, class) local c = m.GetClassName(); if class == c or class == "Operation" or (bases[c] and bases[c][class]) then return o end end
   return o
end
local function tool(i)
   local m = {}
   local t = propObject(function(k) return kc.toolGet(i, k) end, function(k, v) kc.toolSet(i, k, tostring(v)) end, m)
   function m.GetClassName() return kc.toolGet(i, "Type") end
   m.GetClass = m.GetClassName
   function m.GetName() return kc.toolGet(i, "Name") end
   function m.DynamicCast(_, class) if class == m.GetClassName() or class == "Tool" or class == "RoundTool" then return t end end
   return t
end
local function list(count, item)
   local l = {}
   function l:GetCount() return count() end
   function l:size() return count() end
   function l:op_index(i) if i >= 0 and i < count() then return item(i) end end
   l.Item = l.op_index
   return setmetatable(l, { __index = function(t, k) if type(k) == "number" and k >= 0 and k < count() then return item(k) end end, __len = count })
end

local part
part = function(i)
   local m = {}
   function m.IsDuplicate() return kc.partGet(i, "copyOf") >= 0 end
   function m.GetParentPart() local c = kc.partGet(i, "copyOf"); return part(c >= 0 and c or i) end
   function m.GetSize() local w, h = kc.partSize(i); return { x = w, y = h, GetX = function() return w end, GetY = function() return h end } end
   function m.GetPosition() return { x = kc.partGet(i, "x"), y = kc.partGet(i, "y"), a = kc.partGet(i, "a") } end
   function m.SetPosition(_, x, y, a) if type(x) == "table" then x, y, a = x.x, x.y, x.a end; kc.partSet(i, "x", x); kc.partSet(i, "y", y); if a then kc.partSet(i, "a", a) end end
   function m.GetIndex() return i end
   function m.GetName() return kc.partGet(i, "name") end
   m.operations = list(function() return kc.opCount(i) end, function(k) return operation(i, k) end)
   return setmetatable({}, { __index = function(t, k) if m[k] then return m[k] end; return kc.partGet(i, k) end, __newindex = function(t, k, v) kc.partSet(i, k, v) end })
end
local parts = list(kc.partCount, function(i) return part(i) end)
function parts:GetFileName() return kc.jobFile() end
sc.Parts = singleton(parts)
sc.Tools = singleton(list(kc.toolCount, tool))
_kcParts = parts
)LUA";

static ScContext* ctx(lua_State* L) { return (ScContext*)lua_touserdata(L, lua_upvalueindex(1)); }
static Part* partAt(lua_State* L, int arg) { Job* j = ctx(L)->job; int i = (int)luaL_checknumber(L, arg); if (!j || i < 0 || i >= (int)j->parts.size()) luaL_error(L, "there is no part %d", i); return &j->parts[i]; }
static Operation* opAt(lua_State* L) { Part& p = ctx(L)->job->source(*partAt(L, 1)); int i = (int)luaL_checknumber(L, 2); if (i < 0 || i >= (int)p.ops.size()) luaL_error(L, "there is no operation %d", i); return &p.ops[i]; }
static Tool* toolAt(lua_State* L) { Job* j = ctx(L)->job; int i = (int)luaL_checknumber(L, 1); if (!j || i < 0 || i >= (int)j->tools.size()) luaL_error(L, "there is no tool %d", i); return &j->tools[i]; }
static void changed(lua_State* L) { if (ctx(L)->changed) ctx(L)->changed(); }
static int pushProp(lua_State* L, const Props& p, const char* k) { auto i = p.find(k); if (i == p.end()) lua_pushnil(L); else lua_pushstring(L, i->second.c_str()); return 1; }

static int l_programDir(lua_State* L) { lua_pushstring(L, ctx(L)->programDir.c_str()); return 1; }
static int l_jobFile(lua_State* L) { lua_pushstring(L, ctx(L)->job ? ctx(L)->job->path.c_str() : ""); return 1; }
static int l_partCount(lua_State* L) { lua_pushnumber(L, ctx(L)->job ? (double)ctx(L)->job->parts.size() : 0); return 1; }
static int l_toolCount(lua_State* L) { lua_pushnumber(L, ctx(L)->job ? (double)ctx(L)->job->tools.size() : 0); return 1; }
static int l_opCount(lua_State* L) { lua_pushnumber(L, (double)ctx(L)->job->source(*partAt(L, 1)).ops.size()); return 1; }
static int l_opGet(lua_State* L) { return pushProp(L, opAt(L)->p, luaL_checkstring(L, 3)); }
static int l_opSet(lua_State* L) { opAt(L)->p.set(luaL_checkstring(L, 3), std::string(luaL_checkstring(L, 4))); changed(L); return 0; }
static int l_toolGet(lua_State* L) { return pushProp(L, toolAt(L)->p, luaL_checkstring(L, 2)); }
static int l_toolSet(lua_State* L) { toolAt(L)->p.set(luaL_checkstring(L, 2), std::string(luaL_checkstring(L, 3))); changed(L); return 0; }
static int l_partSize(lua_State* L) { Box b = ctx(L)->job->partBox(*partAt(L, 1)); lua_pushnumber(L, b.valid() ? b.w() : 0); lua_pushnumber(L, b.valid() ? b.h() : 0); return 2; }
static int l_partGet(lua_State* L) {
    Part* p = partAt(L, 1); std::string k = luaL_checkstring(L, 2);
    if (k == "copyOf") lua_pushnumber(L, p->copyOf); else if (k == "x") lua_pushnumber(L, p->pos.x); else if (k == "y") lua_pushnumber(L, p->pos.y); else if (k == "a") lua_pushnumber(L, p->angle);
    else if (k == "name") lua_pushstring(L, p->name.c_str()); else if (k == "enabled") lua_pushboolean(L, p->enabled); else if (k == "locked") lua_pushboolean(L, p->locked); else if (k == "drawingFile") lua_pushstring(L, p->drawingFile.c_str());
    else lua_pushnil(L);
    return 1;
}
static int l_partSet(lua_State* L) {
    Part* p = partAt(L, 1); std::string k = luaL_checkstring(L, 2);
    if (k == "x") p->pos.x = luaL_checknumber(L, 3); else if (k == "y") p->pos.y = luaL_checknumber(L, 3); else if (k == "a") p->angle = luaL_checknumber(L, 3);
    else if (k == "name") p->name = luaL_checkstring(L, 3); else if (k == "enabled") p->enabled = lua_toboolean(L, 3); else if (k == "locked") p->locked = lua_toboolean(L, 3);
    else return luaL_error(L, "a part has no setting called '%s'", k.c_str());
    changed(L); return 0;
}

bool runLua(lua_State* L, const std::string& code, const std::string& chunk, std::string& err) {
    std::string c = code; if (c.compare(0, 3, "\xEF\xBB\xBF") == 0) c = c.substr(3);
    if (luaL_loadbuffer(L, c.data(), c.size(), ("@" + chunk).c_str()) || lua_pcall(L, 0, 0, 0)) { const char* m = lua_tostring(L, -1); err = m ? m : "unknown Lua error"; lua_pop(L, 1); return false; }
    return true;
}

void installSc(lua_State* L, ScContext* c) {
    static const luaL_Reg f[] = {{"programDir", l_programDir}, {"jobFile", l_jobFile}, {"partCount", l_partCount}, {"toolCount", l_toolCount}, {"opCount", l_opCount}, {"opGet", l_opGet}, {"opSet", l_opSet},
        {"toolGet", l_toolGet}, {"toolSet", l_toolSet}, {"partSize", l_partSize}, {"partGet", l_partGet}, {"partSet", l_partSet}, {nullptr, nullptr}};
    lua_newtable(L);
    for (const luaL_Reg* r = f; r->name; r++) { lua_pushlightuserdata(L, c); lua_pushcclosure(L, r->func, 1); lua_setfield(L, -2, r->name); }
    lua_setglobal(L, "_kc");
    std::string err; if (!runLua(L, kPrelude, "sc", err)) luaL_error(L, "%s", err.c_str());
}

}  // namespace kc
