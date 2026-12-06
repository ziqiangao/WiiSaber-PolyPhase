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
#include <ogg/ogg.h>
#include <vorbis/codec.h>

#include <errno.h>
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
static constexpr uint32_t kDecodeFramesPerTick = 8192;
static constexpr uint32_t kPrebufferMilliseconds = 150;
static constexpr uint32_t kMaxQueuedMilliseconds = 200;

struct OggPlayer
{
    std::string path;
    FILE* input = nullptr;
    bool syncInitialized = false;
    bool streamInitialized = false;
    bool infoInitialized = false;
    bool commentInitialized = false;
    bool dspInitialized = false;
    bool blockInitialized = false;
    ogg_sync_state sync = {};
    ogg_stream_state stream = {};
    vorbis_info info = {};
    vorbis_comment comment = {};
    vorbis_dsp_state dsp = {};
    vorbis_block block = {};
    uint32_t audioStream = 0;
    uint32_t sourceSampleRate = 0;
    uint32_t outputSampleRate = 0;
    uint32_t channels = 0;
    int serialNumber = 0;
    bool endPageQueued = false;
    bool decoderEof = false;
    bool looping = false;
    bool userPaused = false;
    bool outputStarted = false;
    bool seeking = false;
    uint64_t seekFramesRemaining = 0;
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
    if (sPlayer.blockInitialized)
    {
        vorbis_block_clear(&sPlayer.block);
        sPlayer.blockInitialized = false;
    }
    if (sPlayer.dspInitialized)
    {
        vorbis_dsp_clear(&sPlayer.dsp);
        sPlayer.dspInitialized = false;
    }
    if (sPlayer.commentInitialized)
    {
        vorbis_comment_clear(&sPlayer.comment);
        sPlayer.commentInitialized = false;
    }
    if (sPlayer.infoInitialized)
    {
        vorbis_info_clear(&sPlayer.info);
        sPlayer.infoInitialized = false;
    }
    if (sPlayer.streamInitialized)
    {
        ogg_stream_clear(&sPlayer.stream);
        sPlayer.streamInitialized = false;
    }
    if (sPlayer.syncInitialized)
    {
        ogg_sync_clear(&sPlayer.sync);
        sPlayer.syncInitialized = false;
    }
    if (sPlayer.input != nullptr)
    {
        fclose(sPlayer.input);
        sPlayer.input = nullptr;
    }

    sPlayer.sourceSampleRate = 0;
    sPlayer.outputSampleRate = 0;
    sPlayer.channels = 0;
    sPlayer.endPageQueued = false;
    sPlayer.decoderEof = false;
    sPlayer.looping = false;
    sPlayer.userPaused = false;
    sPlayer.outputStarted = false;
    sPlayer.seeking = false;
    sPlayer.seekFramesRemaining = 0;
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

static bool ReadOggPage(ogg_sync_state* sync, FILE* input, ogg_page* page,
                        bool& endPageQueued, std::string& error)
{
    for (;;)
    {
        const int result = ogg_sync_pageout(sync, page);
        if (result == 1)
        {
            endPageQueued = endPageQueued || ogg_page_eos(page) != 0;
            return true;
        }
        if (result < 0)
        {
            continue;
        }

        char* buffer = ogg_sync_buffer(sync, 4096);
        if (buffer == nullptr)
        {
            error = "could not allocate an OGG input buffer";
            return false;
        }
        const size_t bytesRead = fread(buffer, 1, 4096, input);
        if (bytesRead == 0)
        {
            error = ferror(input) ? "failed while reading OGG input" : "unexpected end of OGG input";
            return false;
        }
        if (ogg_sync_wrote(sync, static_cast<long>(bytesRead)) != 0)
        {
            error = "invalid OGG input data";
            return false;
        }
    }
}

static bool ReadHeaderPacket(ogg_packet* packet, std::string& error)
{
    for (;;)
    {
        const int packetResult = ogg_stream_packetout(&sPlayer.stream, packet);
        if (packetResult == 1)
        {
            return true;
        }
        if (packetResult < 0)
        {
            error = "corrupt OGG header packet";
            return false;
        }

        ogg_page page;
        if (!ReadOggPage(&sPlayer.sync, sPlayer.input, &page,
                         sPlayer.endPageQueued, error))
        {
            return false;
        }
        if (ogg_page_serialno(&page) != sPlayer.serialNumber)
        {
            error = "chained or multiplexed OGG streams are not supported";
            return false;
        }
        if (ogg_stream_pagein(&sPlayer.stream, &page) != 0)
        {
            error = "could not read OGG page";
            return false;
        }
    }
}

static bool OpenDecoder(const std::string& path, std::string& error)
{
    sPlayer.input = fopen(path.c_str(), "rb");
    if (sPlayer.input == nullptr)
    {
        error = "could not open OGG input";
        return false;
    }
    if (ogg_sync_init(&sPlayer.sync) != 0)
    {
        error = "could not initialize OGG reader";
        return false;
    }
    sPlayer.syncInitialized = true;
    vorbis_info_init(&sPlayer.info);
    sPlayer.infoInitialized = true;
    vorbis_comment_init(&sPlayer.comment);
    sPlayer.commentInitialized = true;

    ogg_page page;
    if (!ReadOggPage(&sPlayer.sync, sPlayer.input, &page,
                     sPlayer.endPageQueued, error))
    {
        return false;
    }
    sPlayer.serialNumber = ogg_page_serialno(&page);
    if (ogg_stream_init(&sPlayer.stream, sPlayer.serialNumber) != 0)
    {
        error = "could not initialize OGG stream";
        return false;
    }
    sPlayer.streamInitialized = true;
    if (ogg_stream_pagein(&sPlayer.stream, &page) != 0)
    {
        error = "could not read first OGG page";
        return false;
    }

    ogg_packet packet;
    for (int header = 0; header < 3; ++header)
    {
        if (!ReadHeaderPacket(&packet, error) ||
            vorbis_synthesis_headerin(&sPlayer.info, &sPlayer.comment, &packet) != 0)
        {
            if (error.empty())
            {
                error = "input does not contain a valid Vorbis stream";
            }
            return false;
        }
    }

    if (sPlayer.info.channels < 1 || sPlayer.info.channels > 2 ||
        sPlayer.info.rate <= 0 ||
        static_cast<uint64_t>(sPlayer.info.rate) > UINT32_MAX)
    {
        error = "only mono/stereo Vorbis streams with a valid sample rate are supported";
        return false;
    }
    if (vorbis_synthesis_init(&sPlayer.dsp, &sPlayer.info) != 0)
    {
        error = "could not initialize Vorbis decoder";
        return false;
    }
    sPlayer.dspInitialized = true;
    if (vorbis_block_init(&sPlayer.dsp, &sPlayer.block) != 0)
    {
        error = "could not initialize Vorbis decoder block";
        return false;
    }
    sPlayer.blockInitialized = true;

    sPlayer.sourceSampleRate = static_cast<uint32_t>(sPlayer.info.rate);
    sPlayer.channels = static_cast<uint32_t>(sPlayer.info.channels);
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
    output.reserve(static_cast<size_t>(maxFrames) * sPlayer.channels * 2);
    ogg_page page;
    uint32_t processedFrames = 0;

    while (processedFrames < maxFrames)
    {
        float** pcm = nullptr;
        const int availableFrames = vorbis_synthesis_pcmout(&sPlayer.dsp, &pcm);
        if (availableFrames > 0)
        {
            const uint32_t count = std::min(
                static_cast<uint32_t>(availableFrames), maxFrames - processedFrames);
            const uint32_t skippedFrames = static_cast<uint32_t>(
                std::min<uint64_t>(count, sPlayer.seekFramesRemaining));
            const uint32_t framesToOutput = count - skippedFrames;
            for (uint32_t frame = 0; frame < framesToOutput; ++frame)
            {
                for (uint32_t channel = 0; channel < sPlayer.channels; ++channel)
                {
                    float sample = pcm[channel][skippedFrames + frame];
                    if (!isfinite(sample))
                    {
                        sample = 0.0f;
                    }
                    int value = static_cast<int>(sample * 32767.0f +
                                                 (sample >= 0.0f ? 0.5f : -0.5f));
                    if (value > 32767) value = 32767;
                    if (value < -32768) value = -32768;
                    const uint16_t encoded = static_cast<uint16_t>(static_cast<int16_t>(value));
                    output.push_back(static_cast<uint8_t>(encoded));
                    output.push_back(static_cast<uint8_t>(encoded >> 8));
                }
            }
            processedFrames += count;
            outputFrames += framesToOutput;
            sPlayer.seekFramesRemaining -= skippedFrames;
            if (vorbis_synthesis_read(&sPlayer.dsp, static_cast<int>(count)) != 0)
            {
                error = "could not advance Vorbis decoder";
                return false;
            }
            continue;
        }

        ogg_packet packet;
        const int packetResult = ogg_stream_packetout(&sPlayer.stream, &packet);
        if (packetResult == 1)
        {
            if (vorbis_synthesis(&sPlayer.block, &packet) != 0 ||
                vorbis_synthesis_blockin(&sPlayer.dsp, &sPlayer.block) != 0)
            {
                error = "corrupt Vorbis audio packet";
                return false;
            }
            continue;
        }
        if (packetResult < 0)
        {
            error = "corrupt OGG audio packet";
            return false;
        }
        if (sPlayer.endPageQueued)
        {
            sPlayer.decoderEof = true;
            break;
        }

        const int pageResult = ogg_sync_pageout(&sPlayer.sync, &page);
        if (pageResult == 1)
        {
            if (ogg_page_serialno(&page) != sPlayer.serialNumber)
            {
                error = "chained or multiplexed OGG streams are not supported";
                return false;
            }
            if (ogg_stream_pagein(&sPlayer.stream, &page) != 0)
            {
                error = "could not read OGG page";
                return false;
            }
            sPlayer.endPageQueued = sPlayer.endPageQueued || ogg_page_eos(&page) != 0;
            continue;
        }
        if (pageResult < 0)
        {
            continue;
        }

        char* buffer = ogg_sync_buffer(&sPlayer.sync, 4096);
        if (buffer == nullptr)
        {
            error = "could not allocate an OGG input buffer";
            return false;
        }
        const size_t bytesRead = fread(buffer, 1, 4096, sPlayer.input);
        if (bytesRead == 0)
        {
            error = ferror(sPlayer.input) ? "failed while reading OGG input" : "OGG stream is truncated";
            return false;
        }
        if (ogg_sync_wrote(&sPlayer.sync, static_cast<long>(bytesRead)) != 0)
        {
            error = "invalid OGG input data";
            return false;
        }
    }
    if (sPlayer.decoderEof && sPlayer.seeking && sPlayer.seekFramesRemaining > 0)
    {
        error = "seek position is beyond the end of the OGG track";
        return false;
    }
    if (sPlayer.seeking && sPlayer.seekFramesRemaining == 0)
    {
        sPlayer.seeking = false;
    }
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
            std::max(1u, sPlayer.sourceSampleRate / 20), kDecodeFramesPerTick);
        if (!DecodePcm(frameBudget, sPlayer.pendingPcm, framesDecoded, error))
        {
            sLastError = error;
            sEngineAPI->LogError("OggPlayer: %s", error.c_str());
            StopPlayer();
            return;
        }

        if (sPlayer.seeking)
        {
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
    const double requestedFrames = seconds * sPlayer.sourceSampleRate;
    if (requestedFrames > static_cast<double>(UINT64_MAX))
    {
        return Lua_PushFailure(L, "seek time is too large");
    }

    const std::string path = sPlayer.path;
    const bool looping = sPlayer.looping;
    const bool paused = sPlayer.userPaused;
    const uint64_t targetFrames = static_cast<uint64_t>(requestedFrames);
    StopPlayer();
    sPlayer.path = path;
    sPlayer.looping = looping;

    std::string error;
    if (!OpenDecoder(path, error))
    {
        StopPlayer();
        sLastError = error;
        return Lua_PushFailure(L, error.c_str());
    }
    sPlayer.userPaused = paused;
    sPlayer.seeking = targetFrames > 0;
    sPlayer.seekFramesRemaining = targetFrames;
    sPlayer.timeOffsetSeconds = seconds;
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
