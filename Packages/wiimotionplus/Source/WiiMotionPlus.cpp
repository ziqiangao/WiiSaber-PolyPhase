/**
 * @file WiiMotionPlus.cpp
 * @brief Lua wrapper for Wii MotionPlus input.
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

static constexpr int kGamepadCount = 4;
static constexpr int kDefaultGamepad = 0;
static constexpr float kMotionPlusZero = 8192.0f;
static constexpr float kSlowModeCountsPerDegreePerSecond = 8192.0f / 595.0f;
static constexpr float kFastModeScale = 2000.0f / 440.0f;
static constexpr unsigned char kRollSlowMode = 0x01;
static constexpr unsigned char kYawSlowMode = 0x02;
static constexpr unsigned char kPitchSlowMode = 0x04;

static float MotionPlusDegreesPerSecond(short raw, bool slowMode)
{
    const float countsPerDegreePerSecond =
        kSlowModeCountsPerDegreePerSecond / (slowMode ? 1.0f : kFastModeScale);
    return (static_cast<float>(raw) - kMotionPlusZero) /
        countsPerDegreePerSecond;
}

#if PLATFORM_WII
static bool sEnabledByPlugin[kGamepadCount] = {};
static bool sConnected[kGamepadCount] = {};
static bool sMotionPlusActive[kGamepadCount] = {};
static bool sMotionPlusAvailable[kGamepadCount] = {};
static float sRetryElapsed[kGamepadCount] = {};

static void LogMotionPlusRequest(int channel, s32 result)
{
    if (sEngineAPI)
    {
        sEngineAPI->LogDebug("WiiMotionPlus: channel %d enable request returned %d",
            channel + 1, result);
    }
}

static bool MotionPlusAvailable(const WPADData* data, s32 probe,
    const expansion_t& expansion)
{
    return data != nullptr &&
        data->err == WPAD_ERR_NONE &&
        probe == WPAD_ERR_NONE &&
        expansion.type == EXP_MOTION_PLUS;
}

static void Tick(float deltaTime)
{
    for (int channel = 0; channel < kGamepadCount; ++channel)
    {
        u32 remoteType = 0;
        const s32 probe = WPAD_Probe(channel, &remoteType);
        if (probe != WPAD_ERR_NONE)
        {
            if (sConnected[channel] && sEngineAPI)
            {
                sEngineAPI->LogDebug("WiiMotionPlus: channel %d disconnected",
                    channel + 1);
            }
            sConnected[channel] = false;
            sMotionPlusActive[channel] = false;
            sMotionPlusAvailable[channel] = false;
            sRetryElapsed[channel] = 0.0f;
            continue;
        }

        if (!sConnected[channel])
        {
            sConnected[channel] = true;
            if (sEngineAPI)
            {
                sEngineAPI->LogDebug("WiiMotionPlus: channel %d connected (type=%08x)",
                    channel + 1, remoteType);
            }
            if (sEnabledByPlugin[channel])
            {
                const s32 result = WPAD_SetMotionPlus(channel, 1);
                LogMotionPlusRequest(channel, result);
                sRetryElapsed[channel] = 0.0f;
            }
        }

        expansion_t expansion = {};
        WPAD_Expansion(channel, &expansion);
        const bool available = MotionPlusAvailable(WPAD_Data(channel),
            probe, expansion);
        if (available && !sMotionPlusAvailable[channel] && sEngineAPI)
        {
            sEngineAPI->LogDebug("WiiMotionPlus: channel %d Motion Plus is available",
                channel + 1);
        }
        sMotionPlusAvailable[channel] = available;

        if (expansion.type == EXP_MOTION_PLUS)
        {
            if (!sMotionPlusActive[channel] && sEngineAPI)
            {
                sEngineAPI->LogDebug("WiiMotionPlus: channel %d Motion Plus detected",
                    channel + 1);
            }
            sMotionPlusActive[channel] = true;
            sRetryElapsed[channel] = 0.0f;
            continue;
        }

        if (sMotionPlusActive[channel] && sEngineAPI)
        {
            sEngineAPI->LogDebug("WiiMotionPlus: channel %d Motion Plus removed",
                channel + 1);
        }
        sMotionPlusActive[channel] = false;

        if (!sEnabledByPlugin[channel] || deltaTime <= 0.0f)
        {
            continue;
        }

        sRetryElapsed[channel] += deltaTime;
        if (sRetryElapsed[channel] >= 2.0f)
        {
            sRetryElapsed[channel] = 0.0f;
            const s32 result = WPAD_SetMotionPlus(channel, 1);
            LogMotionPlusRequest(channel, result);
        }
    }
}
#endif

static bool Lua_GetChannel(lua_State* L, int& channel)
{
    const int argCount = sEngineAPI->Lua_gettop(L);
    if (argCount == 0 || sEngineAPI->Lua_isnil(L, 1))
    {
        channel = kDefaultGamepad;
        return true;
    }

    const long long luaChannel = sEngineAPI->LuaL_checkinteger(L, 1);
    if (luaChannel < 1 || luaChannel > kGamepadCount)
    {
        sEngineAPI->LogError("WiiMotionPlus: controller index must be between 1 and %d", kGamepadCount);
        return false;
    }

    channel = static_cast<int>(luaChannel - 1);
    return true;
}

static int Lua_IsAvailable(lua_State* L)
{
    int channel;
    if (!Lua_GetChannel(L, channel))
    {
        sEngineAPI->Lua_pushboolean(L, false);
        return 1;
    }

#if PLATFORM_WII
    u32 remoteType = 0;
    const s32 probe = WPAD_Probe(channel, &remoteType);
    const WPADData* data = WPAD_Data(channel);
    expansion_t expansion = {};
    WPAD_Expansion(channel, &expansion);
    const bool available = MotionPlusAvailable(data, probe, expansion);
    if (sEngineAPI)
    {
        sEngineAPI->LogDebug("WiiMotionPlus: IsAvailable check channel=%d probe=%d type=%08x data=%s err=%d present=%08x expansion=%d result=%d",
            channel + 1, probe, remoteType, data ? "yes" : "no",
            data ? data->err : WPAD_ERR_NOT_READY,
            data ? data->data_present : 0, expansion.type, available);
    }
    sEngineAPI->Lua_pushboolean(L, available);
#else
    sEngineAPI->Lua_pushboolean(L, false);
#endif
    return 1;
}

static int Lua_Enable(lua_State* L)
{
    int channel;
    if (!Lua_GetChannel(L, channel))
    {
        sEngineAPI->Lua_pushboolean(L, false);
        return 1;
    }

#if PLATFORM_WII
    sEnabledByPlugin[channel] = true;
    sMotionPlusActive[channel] = false;
    sRetryElapsed[channel] = 0.0f;

    u32 remoteType = 0;
    if (WPAD_Probe(channel, &remoteType) == WPAD_ERR_NONE)
    {
        sConnected[channel] = true;
        const s32 result = WPAD_SetMotionPlus(channel, 1);
        LogMotionPlusRequest(channel, result);
        sEngineAPI->Lua_pushboolean(L, result == WPAD_ERR_NONE);
    }
    else
    {
        sEngineAPI->Lua_pushboolean(L, true);
    }
#else
    sEngineAPI->Lua_pushboolean(L, false);
#endif
    return 1;
}

static int Lua_Disable(lua_State* L)
{
    int channel;
    if (!Lua_GetChannel(L, channel))
    {
        sEngineAPI->Lua_pushboolean(L, false);
        return 1;
    }

#if PLATFORM_WII
    sEnabledByPlugin[channel] = false;
    sMotionPlusActive[channel] = false;
    sRetryElapsed[channel] = 0.0f;
    const bool connected = WPAD_Probe(channel, nullptr) == WPAD_ERR_NONE;
    const bool disabled = !connected ||
        WPAD_SetMotionPlus(channel, 0) == WPAD_ERR_NONE;
    sEngineAPI->Lua_pushboolean(L, disabled);
#else
    sEngineAPI->Lua_pushboolean(L, false);
#endif
    return 1;
}

static int Lua_GetGyro(lua_State* L)
{
    int channel;
    if (!Lua_GetChannel(L, channel))
    {
        sEngineAPI->Lua_pushnil(L);
        return 1;
    }

#if PLATFORM_WII
    const WPADData* data = WPAD_Data(channel);
    expansion_t expansion = {};
    WPAD_Expansion(channel, &expansion);
    if (!MotionPlusAvailable(data, WPAD_Probe(channel, nullptr), expansion))
    {
        sEngineAPI->Lua_pushnil(L);
        return 1;
    }

    const u8 status = expansion.mp.status;
    const float pitchDegreesPerSecond =
        MotionPlusDegreesPerSecond(expansion.mp.rx, (status & kPitchSlowMode) != 0);
    const float yawDegreesPerSecond =
        MotionPlusDegreesPerSecond(expansion.mp.rz, (status & kYawSlowMode) != 0);
    const float rollDegreesPerSecond =
        MotionPlusDegreesPerSecond(expansion.mp.ry, (status & kRollSlowMode) != 0);

    sEngineAPI->Lua_pushnumber(L, pitchDegreesPerSecond);
    sEngineAPI->Lua_pushnumber(L, rollDegreesPerSecond);
    sEngineAPI->Lua_pushnumber(L, yawDegreesPerSecond);
    return 3;
#else
    sEngineAPI->Lua_pushnil(L);
    return 1;
#endif
}

static int OnLoad(PolyphaseEngineAPI* api)
{
    if (api == nullptr)
    {
        return 1;
    }

    sEngineAPI = api;
    api->LogDebug("WiiMotionPlus Lua wrapper loaded.");
#if PLATFORM_WII
    for (int channel = 0; channel < kGamepadCount; ++channel)
    {
        sEnabledByPlugin[channel] = false;
        sConnected[channel] = false;
        sMotionPlusActive[channel] = false;
        sMotionPlusAvailable[channel] = false;
        sRetryElapsed[channel] = 0.0f;
    }
#endif
    return 0;
}

static void OnUnload()
{
    if (sEngineAPI)
    {
        sEngineAPI->LogDebug("WiiMotionPlus Lua wrapper unloaded.");
    }

#if PLATFORM_WII
    for (int channel = 0; channel < kGamepadCount; ++channel)
    {
        if (sEnabledByPlugin[channel])
        {
            if (WPAD_Probe(channel, nullptr) == WPAD_ERR_NONE)
            {
                WPAD_SetMotionPlus(channel, 0);
            }
            sEnabledByPlugin[channel] = false;
        }
        sConnected[channel] = false;
        sMotionPlusActive[channel] = false;
        sMotionPlusAvailable[channel] = false;
        sRetryElapsed[channel] = 0.0f;
    }
#endif

    sEngineAPI = nullptr;
}

static const luaL_Reg sWiiMotionPlusFunctions[] =
{
    { "IsAvailable", Lua_IsAvailable },
    { "Enable", Lua_Enable },
    { "Disable", Lua_Disable },
    { "GetGyro", Lua_GetGyro },
    { nullptr, nullptr }
};

static void RegisterScriptFuncs(lua_State* L)
{
    if (sEngineAPI == nullptr || L == nullptr)
    {
        return;
    }

    sEngineAPI->Lua_createtable(L, 0, 4);
    sEngineAPI->LuaL_setfuncs(L, sWiiMotionPlusFunctions, 0);
    sEngineAPI->Lua_setglobal(L, "WiiMotionPlus");
}

static int FillDesc(PolyphasePluginDesc* desc)
{
    if (desc == nullptr)
    {
        return 1;
    }

    desc->apiVersion = POLYPHASE_PLUGIN_API_VERSION;
    desc->pluginName = "WiiMotionPlus";
    desc->pluginVersion = "1.0.0";
    desc->OnLoad = OnLoad;
    desc->OnUnload = OnUnload;
#if PLATFORM_WII
    desc->Tick = Tick;
#else
    desc->Tick = nullptr;
#endif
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
extern "C" int PolyphasePlugin_GetDesc_wiimotionplus(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#endif
