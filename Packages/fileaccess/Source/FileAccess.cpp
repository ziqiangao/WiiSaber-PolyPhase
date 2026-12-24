/**
 * @file FileAccess.cpp
 * @brief Lua filesystem access for Wii SD/USB and editor virtual SD storage.
 */

#include "Plugins/PolyphasePluginAPI.h"
#include "Plugins/PolyphaseEngineAPI.h"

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

#include <algorithm>
#include <string>
#include <vector>

static PolyphaseEngineAPI* sEngineAPI = nullptr;

static int Lua_PushError(lua_State* L, const char* message)
{
    sEngineAPI->Lua_pushnil(L);
    sEngineAPI->Lua_pushstring(L, message);
    return 2;
}

static const char* const kStorageRoots[] = { "sd:/", "usb:/" };
static constexpr size_t kMaxTextFileSize = 1024 * 1024;

static std::string GetEditorSdRoot()
{
#if EDITOR && !PLATFORM_WII
    const char* home = getenv("HOME");
#if defined(_WIN32)
    if (home == nullptr || home[0] == '\0') home = getenv("USERPROFILE");
#endif
    if (home != nullptr && home[0] != '\0')
    {
        return std::string(home) + "/SDCard";
    }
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

static bool EnsureEditorSdRoot()
{
#if EDITOR && !PLATFORM_WII
    const std::string root = GetEditorSdRoot();
    if (root.empty()) return false;

    struct stat info {};
    if (stat(root.c_str(), &info) != 0)
    {
        if (mkdir(root.c_str(), 0777) != 0 && errno != EEXIST) return false;
    }
    if (!IsDirectory(root.c_str())) return false;

    const std::string mapsPath = root + "/Maps";
    if (stat(mapsPath.c_str(), &info) != 0)
    {
        if (mkdir(mapsPath.c_str(), 0777) != 0 && errno != EEXIST) return false;
    }
    return IsDirectory(mapsPath.c_str());
#else
    return false;
#endif
}

static const char* GetPreferredMapsRoot()
{
#if EDITOR && !PLATFORM_WII
    static std::string sdRoot = GetEditorSdRoot();
    if (!sdRoot.empty() && EnsureEditorSdRoot()) return sdRoot.c_str();
#endif
    for (const char* root : kStorageRoots)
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

static bool ResolveMapsPath(const char* requestedPath, std::string& outPath, const char*& outError)
{
    if (requestedPath == nullptr || requestedPath[0] == '\0')
    {
        outError = "path must not be empty";
        return false;
    }

    const std::string requested(requestedPath);
    const char* root = nullptr;
    std::string subpath;

    for (const char* candidate : kStorageRoots)
    {
        const size_t rootLength = strlen(candidate);
        if (requested == candidate ||
            (requested.size() > rootLength &&
             requested.compare(0, rootLength, candidate) == 0))
        {
            root = candidate;
            if (requested.size() > rootLength)
            {
                subpath = requested.substr(rootLength);
            }
            break;
        }
    }

#if EDITOR && !PLATFORM_WII
    if (requested.compare(0, 4, "sd:/") == 0)
    {
        const std::string root = GetEditorSdRoot();
        if (root.empty())
        {
            outError = "could not resolve the current user SDCard folder";
            return false;
        }
        subpath = requested.substr(4);
        if (!IsSafeSubpath(subpath))
        {
            outError = "path contains an invalid or traversal segment";
            return false;
        }
        outPath = root + "/" + subpath;
        return true;
    }
#endif

    if (root == nullptr)
    {
        if (requested[0] == '/' || requested.find(':') != std::string::npos ||
            requested.find('\\') != std::string::npos)
        {
            outError = "paths must be relative to sd:/ or usb:/";
            return false;
        }

        root = GetPreferredMapsRoot();
        if (root == nullptr)
        {
            outError = "neither sd:/ nor usb:/ is available";
            return false;
        }
        subpath = requested;
    }

    while (!subpath.empty() && subpath.back() == '/')
    {
        subpath.pop_back();
    }

    if (!subpath.empty() && !IsSafeSubpath(subpath))
    {
        outError = "path contains an invalid or traversal segment";
        return false;
    }

    if (!IsDirectory(root))
    {
        outError = "the requested Maps folder is not available";
        return false;
    }

    outPath = root;
    if (!subpath.empty())
    {
        outPath += "/";
        outPath += subpath;
    }
    return true;
}

static bool GetLuaPath(lua_State* L, int argument, std::string& outPath, const char*& outError)
{
    const char* requestedPath = sEngineAPI->LuaL_checkstring(L, argument);
    return ResolveMapsPath(requestedPath, outPath, outError);
}

static bool CreateDirectories(const std::string& path)
{
    const size_t rootLength = path.compare(0, 4, "sd:/") == 0 ? 4 : 5;
    size_t current = path.find('/', rootLength + 1);
    while (current != std::string::npos)
    {
        const std::string partial = path.substr(0, current);
        if (mkdir(partial.c_str(), 0777) != 0)
        {
            struct stat info;
            if (errno != EEXIST || stat(partial.c_str(), &info) != 0 || !S_ISDIR(info.st_mode))
            {
                return false;
            }
        }
        current = path.find('/', current + 1);
    }

    if (mkdir(path.c_str(), 0777) == 0)
    {
        return true;
    }

    struct stat info;
    return errno == EEXIST && stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

static int Lua_IsSupported(lua_State* L)
{
#if PLATFORM_WII
    sEngineAPI->Lua_pushboolean(L, true);
#elif EDITOR
    sEngineAPI->Lua_pushboolean(L, GetPreferredMapsRoot() != nullptr);
#else
    sEngineAPI->Lua_pushboolean(L, false);
#endif
    return 1;
}

static int Lua_GetMapsRoot(lua_State* L)
{
#if PLATFORM_WII
    const char* root = GetPreferredMapsRoot();
    if (root == nullptr)
    {
        return Lua_PushError(L, "neither sd:/ nor usb:/ is available");
    }
    sEngineAPI->Lua_pushstring(L, root);
    return 1;
#elif EDITOR
    if (GetPreferredMapsRoot() == nullptr)
    {
        return Lua_PushError(L, "editor SDCard folder is unavailable under the current user home directory");
    }
    // Keep the virtual path stable across editor and Wii. ResolveMapsPath maps this
    // to the editor's absolute {USER}/SDCard folder for filesystem operations.
    sEngineAPI->Lua_pushstring(L, "sd:/");
    return 1;
#else
    return Lua_PushError(L, "file access is available only in Wii builds");
#endif
}

static int Lua_GetAvailableRoots(lua_State* L)
{
#if PLATFORM_WII
    sEngineAPI->Lua_createtable(L, 2, 0);
    int count = 0;
    for (const char* root : kStorageRoots)
    {
        if (IsDirectory(root))
        {
            sEngineAPI->Lua_pushinteger(L, ++count);
            sEngineAPI->Lua_pushstring(L, root);
            sEngineAPI->Lua_settable(L, -3);
        }
    }
#elif EDITOR
    sEngineAPI->Lua_createtable(L, 1, 0);
    if (GetPreferredMapsRoot() != nullptr)
    {
        sEngineAPI->Lua_pushinteger(L, 1);
        sEngineAPI->Lua_pushstring(L, "sd:/");
        sEngineAPI->Lua_settable(L, -3);
    }
#else
    sEngineAPI->Lua_createtable(L, 0, 0);
#endif
    return 1;
}

static int Lua_ListDirectory(lua_State* L)
{
#if PLATFORM_WII || EDITOR
    std::string path;
    const char* error = nullptr;
    if (sEngineAPI->Lua_gettop(L) == 0)
    {
        const char* root = GetPreferredMapsRoot();
        if (root == nullptr)
        {
            return Lua_PushError(L, "neither sd:/ nor usb:/ is available");
        }
        path = root;
    }
    else if (!GetLuaPath(L, 1, path, error))
    {
        return Lua_PushError(L, error);
    }

    DIR* dir = opendir(path.c_str());
    if (dir == nullptr)
    {
        return Lua_PushError(L, "could not open directory");
    }

    std::vector<std::string> entries;
    errno = 0;
    while (dirent* entry = readdir(dir))
    {
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0)
        {
            entries.emplace_back(entry->d_name);
        }
    }
    const bool readFailed = errno != 0;
    closedir(dir);
    if (readFailed)
    {
        return Lua_PushError(L, "could not read directory");
    }

    std::sort(entries.begin(), entries.end());
    sEngineAPI->Lua_createtable(L, static_cast<int>(entries.size()), 0);
    for (size_t i = 0; i < entries.size(); ++i)
    {
        sEngineAPI->Lua_pushinteger(L, static_cast<long long>(i + 1));
        sEngineAPI->Lua_pushstring(L, entries[i].c_str());
        sEngineAPI->Lua_settable(L, -3);
    }
    return 1;
#else
    return Lua_PushError(L, "file access is available only in Wii builds");
#endif
}

static int Lua_Exists(lua_State* L)
{
#if PLATFORM_WII || EDITOR
    std::string path;
    const char* error = nullptr;
    if (!GetLuaPath(L, 1, path, error))
    {
        return Lua_PushError(L, error);
    }

    struct stat info;
    if (stat(path.c_str(), &info) == 0)
    {
        sEngineAPI->Lua_pushboolean(L, true);
        return 1;
    }
    if (errno != ENOENT)
    {
        return Lua_PushError(L, "could not inspect path");
    }

    sEngineAPI->Lua_pushboolean(L, false);
    return 1;
#else
    return Lua_PushError(L, "file access is available only in Wii builds");
#endif
}

static int Lua_IsDirectory(lua_State* L)
{
#if PLATFORM_WII || EDITOR
    std::string path;
    const char* error = nullptr;
    if (!GetLuaPath(L, 1, path, error))
    {
        return Lua_PushError(L, error);
    }

    struct stat info;
    if (stat(path.c_str(), &info) == 0)
    {
        sEngineAPI->Lua_pushboolean(L, S_ISDIR(info.st_mode));
        return 1;
    }
    if (errno != ENOENT)
    {
        return Lua_PushError(L, "could not inspect path");
    }

    sEngineAPI->Lua_pushboolean(L, false);
    return 1;
#else
    return Lua_PushError(L, "file access is available only in Wii builds");
#endif
}

static int Lua_ReadText(lua_State* L)
{
#if PLATFORM_WII || EDITOR
    std::string path;
    const char* error = nullptr;
    if (!GetLuaPath(L, 1, path, error))
    {
        return Lua_PushError(L, error);
    }

    FILE* file = fopen(path.c_str(), "rb");
    if (file == nullptr)
    {
        return Lua_PushError(L, "could not open file for reading");
    }

    if (fseek(file, 0, SEEK_END) != 0)
    {
        fclose(file);
        return Lua_PushError(L, "could not determine file size");
    }
    const long fileSize = ftell(file);
    if (fileSize < 0 || static_cast<size_t>(fileSize) > kMaxTextFileSize ||
        fseek(file, 0, SEEK_SET) != 0)
    {
        fclose(file);
        return Lua_PushError(L, "file is too large or could not be read");
    }

    std::vector<char> contents(static_cast<size_t>(fileSize) + 1);
    const size_t bytesRead = fread(contents.data(), 1, static_cast<size_t>(fileSize), file);
    const bool readFailed = bytesRead != static_cast<size_t>(fileSize) || ferror(file);
    fclose(file);
    if (readFailed)
    {
        return Lua_PushError(L, "could not read file");
    }

    contents[bytesRead] = '\0';
    sEngineAPI->Lua_pushstring(L, contents.data());
    return 1;
#else
    return Lua_PushError(L, "file access is available only in Wii builds");
#endif
}

static int Lua_WriteText(lua_State* L)
{
#if PLATFORM_WII || EDITOR
    std::string path;
    const char* error = nullptr;
    if (!GetLuaPath(L, 1, path, error))
    {
        return Lua_PushError(L, error);
    }

    const char* contents = sEngineAPI->LuaL_checkstring(L, 2);
    const size_t size = strlen(contents);
    if (size > kMaxTextFileSize)
    {
        return Lua_PushError(L, "text content exceeds the 1 MiB limit");
    }

    FILE* file = fopen(path.c_str(), "wb");
    if (file == nullptr)
    {
        return Lua_PushError(L, "could not open file for writing");
    }

    const bool written = fwrite(contents, 1, size, file) == size;
    const bool closed = fclose(file) == 0;
    if (!written || !closed)
    {
        return Lua_PushError(L, "could not write file");
    }

    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
#else
    return Lua_PushError(L, "file access is available only in Wii builds");
#endif
}

static int Lua_CreateDirectory(lua_State* L)
{
#if PLATFORM_WII || EDITOR
    std::string path;
    const char* error = nullptr;
    if (!GetLuaPath(L, 1, path, error))
    {
        return Lua_PushError(L, error);
    }

    if (!CreateDirectories(path))
    {
        return Lua_PushError(L, "could not create directory");
    }
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
#else
    return Lua_PushError(L, "file access is available only in Wii builds");
#endif
}

static const luaL_Reg sFileAccessFunctions[] =
{
    { "IsSupported", Lua_IsSupported },
    { "GetMapsRoot", Lua_GetMapsRoot },
    { "GetAvailableRoots", Lua_GetAvailableRoots },
    { "ListDirectory", Lua_ListDirectory },
    { "Exists", Lua_Exists },
    { "IsDirectory", Lua_IsDirectory },
    { "ReadText", Lua_ReadText },
    { "WriteText", Lua_WriteText },
    { "CreateDirectory", Lua_CreateDirectory },
    { nullptr, nullptr }
};

static int OnLoad(PolyphaseEngineAPI* api)
{
    if (api == nullptr)
    {
        return 1;
    }
    sEngineAPI = api;
    api->LogDebug("Wii Map File Access loaded.");
    return 0;
}

static void OnUnload()
{
    if (sEngineAPI != nullptr)
    {
        sEngineAPI->LogDebug("Wii Map File Access unloaded.");
    }
    sEngineAPI = nullptr;
}

static void RegisterScriptFuncs(lua_State* L)
{
    if (sEngineAPI == nullptr || L == nullptr)
    {
        return;
    }

    sEngineAPI->Lua_createtable(L, 0, 9);
    sEngineAPI->LuaL_setfuncs(L, sFileAccessFunctions, 0);
    sEngineAPI->Lua_setglobal(L, "FileAccess");
}

static int FillDesc(PolyphasePluginDesc* desc)
{
    if (desc == nullptr)
    {
        return 1;
    }

    desc->apiVersion = POLYPHASE_PLUGIN_API_VERSION;
    desc->pluginName = "Wii Map File Access";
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
extern "C" int PolyphasePlugin_GetDesc_fileaccess(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#endif
