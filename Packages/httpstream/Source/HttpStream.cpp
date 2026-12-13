/**
 * @file HttpStream.cpp
 * @brief Native addon that exposes HTTP response bodies as engine Streams so
 *        scripts can consume payloads with the Lua Stream API.
 *
 * Registers a Lua global `HttpStream` with:
 *   HttpStream.Get(url, onStream)            -> handle
 *   HttpStream.Post(url, body, onStream)     -> handle
 *   HttpStream.ToStream(response)            -> Stream
 *   HttpStream.GetBytes(response)            -> table of bytes
 *   HttpStream.ToString(response)            -> body string
 *
 * `onStream(stream, response)` fires once the request completes. `stream` is
 * a Stream positioned at 0 whose contents are the raw response body, so
 * callers can use ReadString / ReadInt32 / ReadFloat / etc. exactly like a
 * file or asset stream. `response` is passed through for header/status
 * inspection (GetHeaders, GetStatus, ...).
 */

#include "Plugins/PolyphasePluginAPI.h"
#include "Plugins/PolyphaseEngineAPI.h"

extern "C"
{
#include "lauxlib.h"
}

static PolyphaseEngineAPI* sEngineAPI = nullptr;

static int OnLoad(PolyphaseEngineAPI* api)
{
    sEngineAPI = api;
    if (api) api->LogDebug("HttpStream addon loaded.");
    return 0;
}

static void OnUnload()
{
    if (sEngineAPI) sEngineAPI->LogDebug("HttpStream addon unloaded.");
    sEngineAPI = nullptr;
}

// ---- Pure-Lua implementation ----------------------------------------------
// The engine's Stream:WriteString binding truncates at the first NUL because
// CHECK_STRING uses lua_tostring. For binary payloads we fall back to a
// byte-by-byte WriteInt8 loop, which stays fully binary-safe.

static const char* kLuaImpl =
    "local function writeBinarySafe(stream, body)\n"
    "    local n = #body\n"
    "    for i = 1, n do\n"
    "        stream:WriteInt8(string.byte(body, i))\n"
    "    end\n"
    "end\n"
    "local function makeStreamFromBody(body)\n"
    "    local stream = Stream.Create()\n"
    "    if body and #body > 0 then\n"
    "        -- Fast path for text (no NULs); otherwise byte-by-byte for binary.\n"
    "        if body:find('%z', 1, true) then\n"
    "            writeBinarySafe(stream, body)\n"
    "        else\n"
    "            stream:WriteString(body)\n"
    "        end\n"
    "        stream:SetPos(0)\n"
    "    end\n"
    "    return stream\n"
    "end\n"
    "HttpStreamImpl = {}\n"
    "function HttpStreamImpl.ToStream(response)\n"
    "    if not response then return nil end\n"
    "    if not response:IsSuccess() then\n"
    "        local err = response:GetError()\n"
    "        if err then Log.Warning('HttpStream: response error: ' .. tostring(err)) end\n"
    "        return nil\n"
    "    end\n"
    "    return makeStreamFromBody(response:GetBody())\n"
    "end\n"
    "function HttpStreamImpl.ToString(response)\n"
    "    return response and response:GetBody() or nil\n"
    "end\n"
    "function HttpStreamImpl.GetBytes(response)\n"
    "    local body = response and response:GetBody() or ''\n"
    "    local out = {}\n"
    "    for i = 1, #body do out[i] = string.byte(body, i) end\n"
    "    return out\n"
    "end\n"
    "function HttpStreamImpl.Get(url, onStream)\n"
    "    return Http.Get(url, function(resp)\n"
    "        if onStream then onStream(HttpStreamImpl.ToStream(resp), resp) end\n"
    "    end)\n"
    "end\n"
    "function HttpStreamImpl.Post(url, body, onStream)\n"
    "    return Http.Post(url, body, function(resp)\n"
    "        if onStream then onStream(HttpStreamImpl.ToStream(resp), resp) end\n"
    "    end)\n"
    "end\n"
    "function HttpStreamImpl.Request(verb, url, opts, onStream)\n"
    "    opts = opts or {}\n"
    "    local req = Http.Request(verb, url)\n"
    "    if opts.headers then\n"
    "        for k, v in pairs(opts.headers) do req:Header(k, v) end\n"
    "    end\n"
    "    if opts.body then req:Body(opts.body) end\n"
    "    if opts.timeout then req:Timeout(opts.timeout) end\n"
    "    if opts.verifySsl ~= nil then req:VerifySsl(opts.verifySsl) end\n"
    "    return req:Send(function(resp)\n"
    "        if onStream then onStream(HttpStreamImpl.ToStream(resp), resp) end\n"
    "    end)\n"
    "end\n";

static void InstallLuaImpl(lua_State* L)
{
    if (luaL_loadstring(L, kLuaImpl) != 0)
    {
        const char* err = sEngineAPI->Lua_tostring(L, -1);
        sEngineAPI->LogError("HttpStream: failed to load Lua impl: %s", err ? err : "unknown");
        sEngineAPI->Lua_pop(L, 1);
        return;
    }
    if (lua_pcall(L, 0, 0, 0) != 0)
    {
        const char* err = sEngineAPI->Lua_tostring(L, -1);
        sEngineAPI->LogError("HttpStream: failed to run Lua impl: %s", err ? err : "unknown");
        sEngineAPI->Lua_pop(L, 1);
    }
}

static void CopyImplToTable(lua_State* L, const char* name)
{
    sEngineAPI->Lua_getglobal(L, "HttpStreamImpl");
    if (!sEngineAPI->Lua_istable(L, -1)) { sEngineAPI->Lua_pop(L, 1); return; }
    sEngineAPI->Lua_getfield(L, -1, name);
    // Remove the table (now at -2) by setting top to -2 (drops it)
    sEngineAPI->Lua_settop(L, -2);
    sEngineAPI->Lua_setfield(L, -2, name);
}

static void RegisterScriptFuncs(lua_State* L)
{
    if (!sEngineAPI || !L) return;

    InstallLuaImpl(L);

    sEngineAPI->Lua_createtable(L, 0, 6);
    CopyImplToTable(L, "ToStream");
    CopyImplToTable(L, "Get");
    CopyImplToTable(L, "Post");
    CopyImplToTable(L, "Request");
    CopyImplToTable(L, "GetBytes");
    CopyImplToTable(L, "ToString");
    sEngineAPI->Lua_setglobal(L, "HttpStream");
}

static int FillDesc(PolyphasePluginDesc* desc)
{
    if (!desc) return 1;
    desc->apiVersion = POLYPHASE_PLUGIN_API_VERSION;
    desc->pluginName = "HttpStream";
    desc->pluginVersion = "1.0.0";
    desc->OnLoad = OnLoad;
    desc->OnUnload = OnUnload;
    desc->RegisterScriptFuncs = RegisterScriptFuncs;
    return 0;
}

#if EDITOR
extern "C" POLYPHASE_PLUGIN_API int PolyphasePlugin_GetDesc(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#else
extern "C" int PolyphasePlugin_GetDesc_httpstream(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#endif
