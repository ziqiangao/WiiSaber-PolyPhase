/**
 * @file MapImage.cpp
 * @brief Wii-only PNG/JPEG texture loading from the Maps folders.
 */

#include "Plugins/PolyphasePluginAPI.h"
#include "Plugins/PolyphaseEngineAPI.h"
#include "Engine/AssetManager.h"
#include "Engine/Assets/Texture.h"
#include "LuaBindings/Asset_Lua.h"
#include "ImageDecoder.h"

extern "C"
{
#include "lauxlib.h"
}

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <stdlib.h>

#include <string>
#include <vector>

static PolyphaseEngineAPI* sEngineAPI = nullptr;

static int Lua_PushError(lua_State* L, const char* message)
{
    sEngineAPI->Lua_pushnil(L);
    sEngineAPI->Lua_pushstring(L, message);
    return 2;
}

static const char* const kMapsRoots[] = { "sd:/Maps", "usb:/Maps" };
static constexpr size_t kMaxImageFileBytes = 8 * 1024 * 1024;

static std::string GetEditorSdRoot()
{
#if EDITOR && !PLATFORM_WII
    const char* home = getenv("HOME");
#if defined(_WIN32)
    if (home == nullptr || home[0] == '\0') home = getenv("USERPROFILE");
#endif
    if (home != nullptr && home[0] != '\0') return std::string(home) + "/SDCard";
#endif
    return std::string();
}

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

static const char* GetPreferredMapsRoot()
{
    for (const char* root : kMapsRoots)
    {
        if (IsDirectory(root))
        {
            return root;
        }
    }
    return nullptr;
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

static bool ResolveMapsPath(const char* requestedPath, std::string& outPath,
                            const char*& outError)
{
    if (requestedPath == nullptr || requestedPath[0] == '\0')
    {
        outError = "path must not be empty";
        return false;
    }

    const std::string requested(requestedPath);
#if EDITOR && !PLATFORM_WII
    const std::string editorSdRoot = GetEditorSdRoot();
    const std::string editorSdPrefix = "sd:/Maps/";
    if (requested.compare(0, editorSdPrefix.size(), editorSdPrefix) == 0)
    {
        const std::string subpath = requested.substr(editorSdPrefix.size());
        if (subpath.empty() || !IsSafeSubpath(subpath))
        {
            outError = "path must name an image within Maps and cannot contain traversal segments";
            return false;
        }
        if (editorSdRoot.empty())
        {
            outError = "could not resolve the current user SDCard folder";
            return false;
        }
        outPath = editorSdRoot + "/Maps/" + subpath;
        return true;
    }
#endif
    const char* root = nullptr;
    std::string subpath;
    for (const char* candidate : kMapsRoots)
    {
        const size_t rootLength = strlen(candidate);
        if (requested == candidate ||
            (requested.size() > rootLength &&
             requested.compare(0, rootLength, candidate) == 0 &&
             requested[rootLength] == '/'))
        {
            root = candidate;
            if (requested.size() > rootLength)
            {
                subpath = requested.substr(rootLength + 1);
            }
            break;
        }
    }

    if (root == nullptr)
    {
        if (requested[0] == '/' || requested.find(':') != std::string::npos ||
            requested.find('\\') != std::string::npos)
        {
            outError = "use a path relative to Maps, sd:/Maps, or usb:/Maps";
            return false;
        }
        root = GetPreferredMapsRoot();
        if (root == nullptr)
        {
            outError = "neither sd:/Maps nor usb:/Maps is available";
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
        outError = "path must name an image within Maps and cannot contain traversal segments";
        return false;
    }
    if (!IsDirectory(root))
    {
        outError = "the requested Maps folder is not available";
        return false;
    }

    outPath = root;
    outPath += "/";
    outPath += subpath;
    return true;
}

static bool ReadImageFile(const std::string& path, std::vector<uint8_t>& bytes,
                          std::string& error)
{
    FILE* file = fopen(path.c_str(), "rb");
    if (file == nullptr)
    {
        error = "could not open image file";
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0)
    {
        fclose(file);
        error = "could not seek image file";
        return false;
    }
    const long fileSize = ftell(file);
    if (fileSize <= 0 || static_cast<unsigned long>(fileSize) > kMaxImageFileBytes ||
        fseek(file, 0, SEEK_SET) != 0)
    {
        fclose(file);
        error = "image is empty, too large, or cannot be read";
        return false;
    }

    bytes.resize(static_cast<size_t>(fileSize));
    const size_t bytesRead = fread(bytes.data(), 1, bytes.size(), file);
    const bool readFailed = bytesRead != bytes.size() || ferror(file);
    fclose(file);
    if (readFailed)
    {
        error = "could not read complete image file";
        return false;
    }
    return true;
}

static int Lua_LoadTexture(lua_State* L)
{
    const char* requestedPath = sEngineAPI->LuaL_checkstring(L, 1);
    std::string path;
    const char* pathError = nullptr;
    if (!ResolveMapsPath(requestedPath, path, pathError))
    {
        return Lua_PushError(L, pathError);
    }

    struct stat fileInfo;
    if (stat(path.c_str(), &fileInfo) != 0 || !S_ISREG(fileInfo.st_mode))
    {
        return Lua_PushError(L, "image file does not exist or is not a regular file");
    }

    std::vector<uint8_t> bytes;
    std::string error;
    if (!ReadImageFile(path, bytes, error))
    {
        return Lua_PushError(L, error.c_str());
    }
    uint32_t textureWidth = 0;
    uint32_t textureHeight = 0;
    uint32_t contentWidth = 0;
    uint32_t contentHeight = 0;
    std::vector<uint8_t> pixels;
    if (!DecodeMapImage(bytes.data(), bytes.size(), textureWidth, textureHeight,
                        contentWidth, contentHeight, pixels, error))
    {
        return Lua_PushError(L, error.c_str());
    }

    Texture* texture = new Texture();
    texture->SetName(path);
    texture->Init(textureWidth, textureHeight, pixels.data());
    texture->SetMipmapped(true);
    texture->SetUVMax(glm::vec2(
        static_cast<float>(contentWidth) / textureWidth,
        static_cast<float>(contentHeight) / textureHeight));
    texture->Create();

    AssetManager* assetManager = AssetManager::Get();
    if (assetManager == nullptr)
    {
        delete texture;
        return Lua_PushError(L, "asset manager is unavailable");
    }
    assetManager->RegisterTransientAsset(texture);
    Asset_Lua::Create(L, texture);

    return 1;
}

#if PLATFORM_WII || EDITOR
static const luaL_Reg sMapImageFunctions[] =
{
    { "LoadTexture", Lua_LoadTexture },
    { nullptr, nullptr }
};
#else
static int Lua_LoadTextureUnavailable(lua_State* L)
{
    return Lua_PushError(L, "MapImage is available only in Wii builds");
}

static const luaL_Reg sMapImageUnavailableFunctions[] =
{
    { "LoadTexture", Lua_LoadTextureUnavailable },
    { nullptr, nullptr }
};
#endif

static int OnLoad(PolyphaseEngineAPI* api)
{
    if (api == nullptr)
    {
        return 1;
    }
    sEngineAPI = api;
    api->LogDebug("Wii Maps image texture addon loaded.");
    return 0;
}

static void OnUnload()
{
    if (sEngineAPI != nullptr)
    {
        sEngineAPI->LogDebug("Wii Maps image texture addon unloaded.");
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
#if PLATFORM_WII || EDITOR
    sEngineAPI->LuaL_setfuncs(L, sMapImageFunctions, 0);
#else
    sEngineAPI->LuaL_setfuncs(L, sMapImageUnavailableFunctions, 0);
#endif
    sEngineAPI->Lua_setglobal(L, "MapImage");
}

static int FillDesc(PolyphasePluginDesc* desc)
{
    if (desc == nullptr)
    {
        return 1;
    }
    desc->apiVersion = POLYPHASE_PLUGIN_API_VERSION;
    desc->pluginName = "Wii Maps Image Textures";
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
extern "C" int PolyphasePlugin_GetDesc_mapimage(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#endif
