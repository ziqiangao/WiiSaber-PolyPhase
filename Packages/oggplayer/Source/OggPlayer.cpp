/**
 * @file OggPlayer.cpp
 * @brief Wii-only OGG Vorbis streaming player for Lua.
 */

#include "Plugins/PolyphasePluginAPI.h"
#include "Plugins/PolyphaseEngineAPI.h"
#include "Audio/Audio.h"

extern "C"
{
#include "lauxlib.h"
}

#if PLATFORM_WII
#include <dirent.h>
#include <vorbis/vorbisfile.h>

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <string>
#include <vector>
#include <algorithm>
#endif

static PolyphaseEngineAPI* sEngineAPI = nullptr;
static float sVolume = 1.0f;
static float sPlaybackSpeed = 1.0f;
static std::string sLastError;

static constexpr float kMinPlaybackSpeed = 0.5f;
static constexpr float kMaxPlaybackSpeed = 2.0f;
static constexpr double kMaxSeekSeconds = 24.0 * 60.0 * 60.0;

static int Lua_PushFailure(lua_State* L, const char* message)
{
    sEngineAPI->Lua_pushboolean(L, false);
    sEngineAPI->Lua_pushstring(L, message);
    return 2;
}

#if PLATFORM_WII
static constexpr uint32_t kDecodeFramesPerTick = 16384;
static constexpr uint32_t kPrebufferMilliseconds = 300;
static constexpr uint32_t kMaxQueuedMilliseconds = 1500;

struct OggPlayer
{
    std::string path;
    OggVorbis_File decoder = {};
    bool decoderInitialized = false;
    uint32_t audioStream = 0;
    uint32_t sourceSampleRate = 0;
    uint32_t outputSampleRate = 0;
    uint32_t channels = 0;
    bool decoderEof = false;
    bool looping = false;
    bool userPaused = false;
    bool outputStarted = false;
    double timeOffsetSeconds = 0.0;
    uint64_t submittedFrames = 0;
    std::vector<uint8_t> pendingPcm;
};

static OggPlayer sPlayer;

static bool IsDirectory(const char* path)
{
    DIR* dir = opendir(path);
    if (dir == nullptr)
    {
        return false;
    }
    closedir(dir);
    return true;
}

static bool IsSafeSubpath(const std::string& subpath)
{
    size_t segmentStart = 0;
    while (segmentStart < subpath.size())
    {
        size_t segmentEnd = subpath.find('/', segmentStart);
        if (segmentEnd == std::string::npos)
        {
            segmentEnd = subpath.size();
        }

        const std::string segment = subpath.substr(segmentStart, segmentEnd - segmentStart);
        if (segment.empty() || segment == "." || segment == "..")
        {
            return false;
        }
        for (unsigned char ch : segment)
        {
            if (ch < 0x20 || ch == '\\' || ch == ':')
            {
                return false;
            }
        }
        segmentStart = segmentEnd + 1;
    }
    return true;
}

static bool ResolveStoragePath(const char* requestedPath, std::string& outPath,
                               const char*& outError)
{
    if (requestedPath == nullptr || requestedPath[0] == '\0')
    {
        outError = "path must not be empty";
        return false;
    }

    const std::string requested(requestedPath);
    const char* root = "sd:/";
    std::string subpath;
    if (requested.compare(0, 4, "sd:/") == 0)
    {
        subpath = requested.substr(4);
    }
    else if (requested.compare(0, 5, "usb:/") == 0)
    {
        root = "usb:/";
        subpath = requested.substr(5);
    }
    else
    {
        if (requested[0] == '/' || requested.find(':') != std::string::npos ||
            requested.find('\\') != std::string::npos)
        {
            outError = "path must be relative to sd:/ or start with sd:/ or usb:/";
            return false;
        }
        subpath = requested;
    }


    while (!subpath.empty() && subpath.back() == '/')
    {
        subpath.pop_back();
    }
    if (subpath.empty() || !IsSafeSubpath(subpath))
    {
        outError = "path must name a file under sd:/ or usb:/ and cannot contain traversal segments";
        return false;
    }
    if (!IsDirectory(root))
    {
        outError = root[0] == 's' ? "SD root sd:/ is not available" :
                                    "USB root usb:/ is not available";
        return false;
    }

    outPath = root;
    outPath += subpath;
    return true;
}

static void StopPlayer()
{
    if (sPlayer.audioStream != 0)
    {
        AUD_CloseStream(sPlayer.audioStream);
        sPlayer.audioStream = 0;
    }
    if (sPlayer.decoderInitialized)
    {
        ov_clear(&sPlayer.decoder);
        sPlayer.decoderInitialized = false;
    }

    sPlayer.sourceSampleRate = 0;
    sPlayer.outputSampleRate = 0;
    sPlayer.channels = 0;
    sPlayer.decoderEof = false;
    sPlayer.looping = false;
    sPlayer.userPaused = false;
    sPlayer.outputStarted = false;
    sPlayer.timeOffsetSeconds = 0.0;
    sPlayer.submittedFrames = 0;
    sPlayer.pendingPcm.clear();
    sPlayer.path.clear();
}

static bool OpenAudioOutput(std::string& error)
{
    const double requestedRate = static_cast<double>(sPlayer.sourceSampleRate) *
                                 static_cast<double>(sPlaybackSpeed);
    if (requestedRate < 1.0 || requestedRate > UINT32_MAX)
    {
        error = "playback speed produces an unsupported sample rate";
        return false;
    }

    sPlayer.outputSampleRate = static_cast<uint32_t>(requestedRate + 0.5);
    sPlayer.audioStream = AUD_OpenStream(
        sPlayer.outputSampleRate, sPlayer.channels, 16);
    if (sPlayer.audioStream == 0)
    {
        error = "could not open an engine audio stream";
        return false;
    }
    AUD_SetStreamVolume(sPlayer.audioStream, sVolume);
    AUD_SetStreamPaused(sPlayer.audioStream, true);
    return true;
}

static bool OpenDecoder(const std::string& path, std::string& error)
{
    FILE* input = fopen(path.c_str(), "rb");
    if (input == nullptr)
    {
        error = "could not open OGG input";
        return false;
    }
    if (ov_open(input, &sPlayer.decoder, nullptr, 0) != 0)
    {
        fclose(input);
        error = "input is not a seekable Vorbis OGG stream";
        return false;
    }
    sPlayer.decoderInitialized = true;
    if (ov_streams(&sPlayer.decoder) != 1)
    {
        error = "chained Vorbis streams are not supported";
        return false;
    }

    vorbis_info* info = ov_info(&sPlayer.decoder, 0);
    if (info == nullptr || info->channels < 1 || info->channels > 2 ||
        info->rate <= 0 || static_cast<uint64_t>(info->rate) > UINT32_MAX)
    {
        error = "only mono/stereo Vorbis streams with a valid sample rate are supported";
        return false;
    }

    sPlayer.sourceSampleRate = static_cast<uint32_t>(info->rate);
    sPlayer.channels = static_cast<uint32_t>(info->channels);
    if (!OpenAudioOutput(error))
    {
        return false;
    }
    return true;
}

static bool DecodePcm(uint32_t maxFrames, std::vector<uint8_t>& output,
                      uint32_t& outputFrames, std::string& error)
{
    output.clear();
    outputFrames = 0;
    const size_t bytesPerFrame = static_cast<size_t>(sPlayer.channels) * 2;
    const size_t targetBytes = static_cast<size_t>(maxFrames) * bytesPerFrame;
    output.resize(targetBytes);
    size_t totalBytesRead = 0;
    int consecutiveHoles = 0;
    // OV_HOLE is recoverable sync loss. The engine's own Vorbis stream reader
    // retries it; treating it as a hard failure would interrupt some imperfect
    // files at the exact same encoded position on every play.
    while (totalBytesRead < targetBytes)
    {
        int bitstream = 0;
        const long bytesRead = ov_read(
            &sPlayer.decoder,
            reinterpret_cast<char*>(output.data() + totalBytesRead),
            static_cast<int>(targetBytes - totalBytesRead), 0, 2, 1, &bitstream);
        if (bytesRead == OV_HOLE)
        {
            if (++consecutiveHoles <= 8)
            {
                continue;
            }
            error = "Vorbis decoder repeatedly lost sync while reading audio";
            return false;
        }
        if (bytesRead == 0)
        {
            sPlayer.decoderEof = true;
            break;
        }
        if (bytesRead < 0)
        {
            error = "Vorbis decoder failed while reading audio";
            return false;
        }
        if (bitstream != 0)
        {
            error = "chained Vorbis streams are not supported";
            return false;
        }
        if (static_cast<size_t>(bytesRead) % bytesPerFrame != 0)
        {
            error = "Vorbis decoder returned a partial PCM frame";
            return false;
        }
        consecutiveHoles = 0;
        totalBytesRead += static_cast<size_t>(bytesRead);
    }
    if (totalBytesRead == 0 && sPlayer.decoderEof)
    {
        output.clear();
        return true;
    }
    output.resize(totalBytesRead);
    outputFrames = static_cast<uint32_t>(totalBytesRead / bytesPerFrame);
    return true;
}

static double GetCurrentTimeSeconds()
{
    if (sPlayer.audioStream == 0 || sPlayer.sourceSampleRate == 0)
    {
        return 0.0;
    }
    const uint64_t playedFrames = AUD_GetStreamPlayedSamples(sPlayer.audioStream);
    return sPlayer.timeOffsetSeconds +
        static_cast<double>(playedFrames) / sPlayer.sourceSampleRate;
}

static void UpdateAudioPause()
{
    if (sPlayer.audioStream == 0)
    {
        return;
    }
    const bool prebuffering = !sPlayer.outputStarted;
    AUD_SetStreamPaused(sPlayer.audioStream, sPlayer.userPaused || prebuffering);
}

static void Tick(float)
{
    if (sPlayer.audioStream == 0 || sPlayer.userPaused)
    {
        return;
    }

    const uint64_t playedFrames = AUD_GetStreamPlayedSamples(sPlayer.audioStream);
    const uint64_t maxQueuedFrames =
        static_cast<uint64_t>(sPlayer.outputSampleRate) * kMaxQueuedMilliseconds / 1000;
    if (sPlayer.submittedFrames > playedFrames + maxQueuedFrames)
    {
        return;
    }

    if (sPlayer.pendingPcm.empty() && !sPlayer.decoderEof)
    {
        uint32_t framesDecoded = 0;
        std::string error;
        const uint32_t frameBudget = std::min(
            std::max(1u, sPlayer.sourceSampleRate / 5), kDecodeFramesPerTick);
        if (!DecodePcm(frameBudget, sPlayer.pendingPcm, framesDecoded, error))
        {
            sLastError = error;
            sEngineAPI->LogError("OggPlayer: %s", error.c_str());
            StopPlayer();
            return;
        }

        if (sPlayer.decoderEof)
        {
            const uint32_t bytesPerFrame = sPlayer.channels * 2;
            const uint64_t queuedBytes =
                sPlayer.submittedFrames * bytesPerFrame + sPlayer.pendingPcm.size();
            const size_t alignmentPadding =
                static_cast<size_t>((32 - (queuedBytes % 32)) % 32);
            sPlayer.pendingPcm.insert(sPlayer.pendingPcm.end(), alignmentPadding, 0);
        }
    }

    if (!sPlayer.pendingPcm.empty())
    {
        const int32_t accepted = AUD_SubmitStreamBuffer(
            sPlayer.audioStream, sPlayer.pendingPcm.data(),
            static_cast<uint32_t>(sPlayer.pendingPcm.size()));
        if (accepted <= 0)
        {
            return;
        }
        const uint32_t bytesPerFrame = sPlayer.channels * 2;
        sPlayer.submittedFrames += static_cast<uint32_t>(accepted) / bytesPerFrame;
        sPlayer.pendingPcm.clear();
    }

    if (!sPlayer.outputStarted &&
        (sPlayer.submittedFrames >=
             static_cast<uint64_t>(sPlayer.outputSampleRate) * kPrebufferMilliseconds / 1000 ||
         sPlayer.decoderEof))
    {
        sPlayer.outputStarted = true;
        UpdateAudioPause();
    }

    if (sPlayer.decoderEof && sPlayer.pendingPcm.empty() &&
        sPlayer.outputStarted &&
        AUD_GetStreamPlayedSamples(sPlayer.audioStream) >= sPlayer.submittedFrames)
    {
        if (sPlayer.looping)
        {
            const std::string path = sPlayer.path;
            StopPlayer();
            sPlayer.path = path;
            sPlayer.looping = true;
            std::string error;
            if (!OpenDecoder(path, error))
            {
                sLastError = error;
                sEngineAPI->LogError("OggPlayer: could not restart loop: %s", error.c_str());
                StopPlayer();
            }
        }
        else
        {
            StopPlayer();
        }
    }
}
#endif

static int Lua_Play(lua_State* L)
{
#if PLATFORM_WII
    const char* requestedPath = sEngineAPI->LuaL_checkstring(L, 1);
    const bool looping = sEngineAPI->Lua_gettop(L) >= 2 &&
                         !sEngineAPI->Lua_isnil(L, 2) &&
                         sEngineAPI->Lua_toboolean(L, 2) != 0;
    std::string path;
    const char* pathError = nullptr;
    if (!ResolveStoragePath(requestedPath, path, pathError))
    {
        sLastError = pathError;
        return Lua_PushFailure(L, pathError);
    }
    struct stat inputInfo;
    if (stat(path.c_str(), &inputInfo) != 0 || !S_ISREG(inputInfo.st_mode))
    {
        sLastError = "OGG input file does not exist or is not a regular file";
        return Lua_PushFailure(L, sLastError.c_str());
    }

    StopPlayer();
    sLastError.clear();
    sPlayer.path = path;
    sPlayer.looping = looping;
    std::string error;
    if (!OpenDecoder(path, error))
    {
        StopPlayer();
        sLastError = error;
        return Lua_PushFailure(L, error.c_str());
    }
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
#else
    sLastError = "OGG playback is available only in Wii builds";
    return Lua_PushFailure(L, sLastError.c_str());
#endif
}

static int Lua_Stop(lua_State* L)
{
#if PLATFORM_WII
    StopPlayer();
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
#else
    return Lua_PushFailure(L, "OGG playback is available only in Wii builds");
#endif
}

static int Lua_Pause(lua_State* L)
{
#if PLATFORM_WII
    if (sPlayer.audioStream == 0)
    {
        return Lua_PushFailure(L, "no OGG track is playing");
    }
    sPlayer.userPaused = true;
    UpdateAudioPause();
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
#else
    return Lua_PushFailure(L, "OGG playback is available only in Wii builds");
#endif
}

static int Lua_Resume(lua_State* L)
{
#if PLATFORM_WII
    if (sPlayer.audioStream == 0)
    {
        return Lua_PushFailure(L, "no OGG track is playing");
    }
    sPlayer.userPaused = false;
    UpdateAudioPause();
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
#else
    return Lua_PushFailure(L, "OGG playback is available only in Wii builds");
#endif
}

static int Lua_Seek(lua_State* L)
{
#if PLATFORM_WII
    if (sPlayer.audioStream == 0 || sPlayer.path.empty())
    {
        return Lua_PushFailure(L, "no OGG track is playing");
    }

    const double seconds = sEngineAPI->LuaL_checknumber(L, 1);
    if (!isfinite(seconds) || seconds < 0.0 || seconds > kMaxSeekSeconds)
    {
        return Lua_PushFailure(L, "seek time must be between 0 and 86400 seconds");
    }
    if (!sPlayer.decoderInitialized || !ov_seekable(&sPlayer.decoder))
    {
        return Lua_PushFailure(L, "the current Vorbis stream is not seekable");
    }
    const double duration = ov_time_total(&sPlayer.decoder, 0);
    if (duration >= 0.0 && seconds > duration)
    {
        return Lua_PushFailure(L, "seek time is beyond the end of the Vorbis stream");
    }

    // Vorbisfile locates the target OGG page using granule positions instead of
    // decoding every frame from the beginning. Page-level seeking is slightly
    // approximate, but substantially faster and suitable for song previews.
    if (ov_time_seek_page(&sPlayer.decoder, seconds) != 0)
    {
        sLastError = "Vorbis page seek failed";
        return Lua_PushFailure(L, sLastError.c_str());
    }

    const double actualPosition = ov_time_tell(&sPlayer.decoder);
    if (sPlayer.audioStream != 0)
    {
        AUD_CloseStream(sPlayer.audioStream);
        sPlayer.audioStream = 0;
    }
    sPlayer.pendingPcm.clear();
    sPlayer.submittedFrames = 0;
    sPlayer.decoderEof = false;
    sPlayer.outputStarted = false;
    sPlayer.timeOffsetSeconds = actualPosition >= 0.0 ? actualPosition : seconds;

    std::string error;
    if (!OpenAudioOutput(error))
    {
        sLastError = error;
        StopPlayer();
        return Lua_PushFailure(L, error.c_str());
    }
    sLastError.clear();
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
#else
    return Lua_PushFailure(L, "OGG seeking is available only in Wii builds");
#endif
}

static int Lua_GetCurrentTime(lua_State* L)
{
#if PLATFORM_WII
    sEngineAPI->Lua_pushnumber(L, GetCurrentTimeSeconds());
#else
    sEngineAPI->Lua_pushnumber(L, 0.0);
#endif
    return 1;
}

static int Lua_IsPlaying(lua_State* L)
{
#if PLATFORM_WII
    sEngineAPI->Lua_pushboolean(L, sPlayer.audioStream != 0);
#else
    sEngineAPI->Lua_pushboolean(L, false);
#endif
    return 1;
}

static int Lua_SetVolume(lua_State* L)
{
    const float volume = static_cast<float>(sEngineAPI->LuaL_checknumber(L, 1));
    if (!isfinite(volume) || volume < 0.0f || volume > 1.0f)
    {
        return Lua_PushFailure(L, "volume must be between 0.0 and 1.0");
    }
    sVolume = volume;
#if PLATFORM_WII
    if (sPlayer.audioStream != 0)
    {
        AUD_SetStreamVolume(sPlayer.audioStream, sVolume);
    }
#endif
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
}

static int Lua_SetLooping(lua_State* L)
{
#if PLATFORM_WII
    if (sPlayer.audioStream == 0)
    {
        return Lua_PushFailure(L, "no OGG track is playing");
    }
    sPlayer.looping = sEngineAPI->Lua_toboolean(L, 1) != 0;
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
#else
    return Lua_PushFailure(L, "OGG playback is available only in Wii builds");
#endif
}

static int Lua_SetSpeed(lua_State* L)
{
    const float speed = static_cast<float>(sEngineAPI->LuaL_checknumber(L, 1));
    if (!isfinite(speed) || speed < kMinPlaybackSpeed || speed > kMaxPlaybackSpeed)
    {
        return Lua_PushFailure(L, "speed must be between 0.5 and 2.0");
    }

#if PLATFORM_WII
    if (sPlayer.audioStream != 0)
    {
        const double currentTime = GetCurrentTimeSeconds();
        const uint32_t oldStream = sPlayer.audioStream;
        sPlayer.audioStream = 0;
        AUD_CloseStream(oldStream);
        sPlaybackSpeed = speed;
        sPlayer.timeOffsetSeconds = currentTime;
        std::string error;
        if (!OpenAudioOutput(error))
        {
            sLastError = error;
            StopPlayer();
            return Lua_PushFailure(L, error.c_str());
        }
        sPlayer.submittedFrames = 0;
        sPlayer.outputStarted = false;
        UpdateAudioPause();
    }
    else
    {
        sPlaybackSpeed = speed;
    }
#else
    sPlaybackSpeed = speed;
#endif
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
}

static int Lua_GetSpeed(lua_State* L)
{
    sEngineAPI->Lua_pushnumber(L, sPlaybackSpeed);
    return 1;
}

static int Lua_GetLastError(lua_State* L)
{
    if (sLastError.empty())
    {
        sEngineAPI->Lua_pushnil(L);
    }
    else
    {
        sEngineAPI->Lua_pushstring(L, sLastError.c_str());
    }
    return 1;
}

static const luaL_Reg sOggPlayerFunctions[] =
{
    { "Play", Lua_Play },
    { "Stop", Lua_Stop },
    { "Pause", Lua_Pause },
    { "Resume", Lua_Resume },
    { "Seek", Lua_Seek },
    { "GetCurrentTime", Lua_GetCurrentTime },
    { "IsPlaying", Lua_IsPlaying },
    { "SetVolume", Lua_SetVolume },
    { "SetLooping", Lua_SetLooping },
    { "SetSpeed", Lua_SetSpeed },
    { "GetSpeed", Lua_GetSpeed },
    { "GetLastError", Lua_GetLastError },
    { nullptr, nullptr }
};

static int OnLoad(PolyphaseEngineAPI* api)
{
    if (api == nullptr)
    {
        return 1;
    }
    sEngineAPI = api;
    api->LogDebug("Wii OGG streaming player loaded.");
    return 0;
}

static void OnUnload()
{
#if PLATFORM_WII
    StopPlayer();
#endif
    if (sEngineAPI != nullptr)
    {
        sEngineAPI->LogDebug("Wii OGG streaming player unloaded.");
    }
    sEngineAPI = nullptr;
}

static void RegisterScriptFuncs(lua_State* L)
{
    if (sEngineAPI == nullptr || L == nullptr)
    {
        return;
    }
    sEngineAPI->Lua_createtable(L, 0, 12);
    sEngineAPI->LuaL_setfuncs(L, sOggPlayerFunctions, 0);
    sEngineAPI->Lua_setglobal(L, "OggPlayer");
}

static int FillDesc(PolyphasePluginDesc* desc)
{
    if (desc == nullptr)
    {
        return 1;
    }
    desc->apiVersion = POLYPHASE_PLUGIN_API_VERSION;
    desc->pluginName = "Wii OGG Streaming Player";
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
extern "C" int PolyphasePlugin_GetDesc_oggplayer(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#endif
