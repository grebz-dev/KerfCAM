Lua 5.1 as shipped with wxLua, without its documentation and test folders. One change: `LUA_API` in both copies of
`luaconf.h` is `extern "C"` under C++, because KerfCAM compiles Lua as C++ while wxLua includes its headers as C.
