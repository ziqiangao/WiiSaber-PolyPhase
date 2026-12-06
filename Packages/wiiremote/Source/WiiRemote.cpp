/**
 * @file WiiRemote.cpp
 * @brief Lua wrapper for disconnecting Wii Remotes.
 */

#include "Plugins/PolyphasePluginAPI.h"
#include "Plugins/PolyphaseEngineAPI.h"

extern "C"
{
#include "lauxlib.h"
}

#if PLATFORM_WII
#include <gccore.h>
#include <wiiuse/wpad.h>
#endif

static PolyphaseEngineAPI* sEngineAPI = nullptr;
static constexpr int kWiiRemoteCount = 4;

static int Lua_Disconnect(lua_State* L)
{
    const int argumentCount = sEngineAPI->Lua_gettop(L);
    const long long requestedChannel =
        argumentCount == 0 || sEngineAPI->Lua_isnil(L, 1)
            ? 1
            : sEngineAPI->LuaL_checkinteger(L, 1);
    if (requestedChannel < 1 || requestedChannel > kWiiRemoteCount)
    {
        sEngineAPI->Lua_pushboolean(L, false);
        sEngineAPI->Lua_pushstring(L, "controller index must be between 1 and 4");
        return 2;
    }

#if PLATFORM_WII
    const s32 result = WPAD_Disconnect(static_cast<s32>(requestedChannel - 1));
    if (result != WPAD_ERR_NONE)
    {
        sEngineAPI->Lua_pushboolean(L, false);
        sEngineAPI->Lua_pushstring(L, "WPAD_Disconnect failed");
        return 2;
    }
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
#else
    sEngineAPI->Lua_pushboolean(L, false);
    sEngineAPI->Lua_pushstring(L, "Wii Remote disconnection is only available in Wii builds");
    return 2;
#endif
}

static const luaL_Reg sWiiRemoteFunctions[] =
{
    { "Disconnect", Lua_Disconnect },
    { nullptr, nullptr }
};

static int OnLoad(PolyphaseEngineAPI* api)
{
    if (api == nullptr)
    {
        return 1;
    }
    sEngineAPI = api;
    api->LogDebug("Wii Remote control addon loaded.");
    return 0;
}

static void OnUnload()
{
    if (sEngineAPI != nullptr)
    {
        sEngineAPI->LogDebug("Wii Remote control addon unloaded.");
    }
    sEngineAPI = nullptr;
}

static void RegisterScriptFuncs(lua_State* L)
{
    if (sEngineAPI == nullptr || L == nullptr)
    {
        return;
    }
    sEngineAPI->Lua_createtable(L, 0, 1);
    sEngineAPI->LuaL_setfuncs(L, sWiiRemoteFunctions, 0);
    sEngineAPI->Lua_setglobal(L, "WiiRemote");
}

static int FillDesc(PolyphasePluginDesc* desc)
{
    if (desc == nullptr)
    {
        return 1;
    }
    desc->apiVersion = POLYPHASE_PLUGIN_API_VERSION;
    desc->pluginName = "Wii Remote Control";
    desc->pluginVersion = "1.0.0";
    desc->OnLoad = OnLoad;
    desc->OnUnload = OnUnload;
    desc->Tick = nullptr;
    desc->TickEditor = nullptr;
    desc->RegisterTypes = nullptr;
    desc->RegisterScriptFuncs = RegisterScriptFuncs;
    desc->RegisterEditorUI = nullptr;
    desc->OnEditorPreInit = nullptr;
    desc->OnEditorReady = nullptr;
    return 0;
}

#if EDITOR
extern "C" POLYPHASE_PLUGIN_API int PolyphasePlugin_GetDesc(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#else
extern "C" int PolyphasePlugin_GetDesc_wiiremote(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#endif
