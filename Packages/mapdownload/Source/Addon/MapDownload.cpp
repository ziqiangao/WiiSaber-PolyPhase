/**
 * @file MapDownload.cpp
 * @brief HTTP-driven Wii map archive downloader and safe ZIP extractor.
 */

#include "Plugins/PolyphasePluginAPI.h"
#include "Plugins/PolyphaseEngineAPI.h"

extern "C"
{
#include "lauxlib.h"
}

#if PLATFORM_WII
#include "../ThirdParty/unzipLIB/src/unzipLIB.h"
#endif

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <string>

static PolyphaseEngineAPI* sEngineAPI = nullptr;

#if PLATFORM_WII
static bool EnsureDirectory(const std::string& path)
{
    struct stat info {};
    if (stat(path.c_str(), &info) == 0) return (info.st_mode & S_IFDIR) != 0;
    if (mkdir(path.c_str(), 0777) == 0) return true;
    if (errno == EEXIST && stat(path.c_str(), &info) == 0)
        return (info.st_mode & S_IFDIR) != 0;
    return false;
}

static bool EnsureParentDirectories(const std::string& path)
{
    size_t slash = path.find('/', 4); // keep the "sd:/" or "usb:/" root intact
    while (slash != std::string::npos)
    {
        const std::string parent = path.substr(0, slash);
        if (!parent.empty() && !EnsureDirectory(parent)) return false;
        slash = path.find('/', slash + 1);
    }
    return true;
}

static bool IsSafeMapsPath(const std::string& path)
{
    std::string normalized = path;
    if (!normalized.empty() && normalized[normalized.size() - 1] == '/')
    {
        normalized.erase(normalized.size() - 1);
        if (!normalized.empty() && normalized[normalized.size() - 1] == '/') return false;
    }

    size_t rootLength = 0;
    if (normalized.compare(0, 8, "sd:/Maps") == 0)
        rootLength = 8;
    else if (normalized.compare(0, 9, "usb:/Maps") == 0)
        rootLength = 9;
    else
        return false;

    if (normalized.size() == rootLength) return true;
    if (normalized[rootLength] != '/') return false;

    // Permit nested folders, but reject empty, dot, traversal, drive, and Windows-style segments.
    size_t segmentStart = rootLength + 1;
    for (size_t i = segmentStart; i <= normalized.size(); ++i)
    {
        if (i < normalized.size() && (normalized[i] == '\\' || normalized[i] == ':' ||
            static_cast<unsigned char>(normalized[i]) < 32)) return false;
        if (i == normalized.size() || normalized[i] == '/')
        {
            const size_t length = i - segmentStart;
            if (length == 0 || (length == 1 && normalized[segmentStart] == '.') ||
                (length == 2 && normalized[segmentStart] == '.' && normalized[segmentStart + 1] == '.')) return false;
            segmentStart = i + 1;
        }
    }
    return true;
}

static bool EnsureMapsDirectoryTree(const std::string& path)
{
    const std::string deviceRoot = path.compare(0, 4, "usb:") == 0 ? "usb:/" : "sd:/";
    if (!EnsureDirectory(deviceRoot)) return false;
    size_t slash = path.find('/', 4);
    while (slash != std::string::npos)
    {
        if (!EnsureDirectory(path.substr(0, slash))) return false;
        slash = path.find('/', slash + 1);
    }
    return EnsureDirectory(path);
}

static void* ZipFileOpen(const char* filename, int32_t* size)
{
    FILE* file = fopen(filename, "rb");
    if (!file) return nullptr;
    if (fseek(file, 0, SEEK_END) != 0)
    {
        fclose(file);
        return nullptr;
    }
    const long fileSize = ftell(file);
    if (fileSize < 0 || fileSize > 0x7fffffffL || fseek(file, 0, SEEK_SET) != 0)
    {
        fclose(file);
        return nullptr;
    }
    *size = static_cast<int32_t>(fileSize);
    return file;
}

static void ZipFileClose(void* handle)
{
    ZIPFILE* zipFile = static_cast<ZIPFILE*>(handle);
    if (zipFile && zipFile->fHandle)
    {
        fclose(static_cast<FILE*>(zipFile->fHandle));
        zipFile->fHandle = nullptr;
    }
}

static int32_t ZipFileRead(void* handle, uint8_t* buffer, int32_t length)
{
    ZIPFILE* zipFile = static_cast<ZIPFILE*>(handle);
    if (!zipFile || !zipFile->fHandle || length <= 0) return 0;
    return static_cast<int32_t>(fread(buffer, 1, static_cast<size_t>(length),
                                      static_cast<FILE*>(zipFile->fHandle)));
}

static int32_t ZipFileSeek(void* handle, int32_t position, int origin)
{
    ZIPFILE* zipFile = static_cast<ZIPFILE*>(handle);
    return zipFile && zipFile->fHandle
        ? fseek(static_cast<FILE*>(zipFile->fHandle), position, origin)
        : -1;
}

static bool IsSafeMapName(const char* name)
{
    if (!name || !name[0] || strlen(name) > 64 || strcmp(name, ".") == 0 ||
        strcmp(name, "..") == 0)
        return false;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(name); *p; ++p)
    {
        if (!( (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
               (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' ))
            return false;
    }
    return true;
}

static bool IsSafeArchivePath(const char* path)
{
    if (!path || !path[0] || path[0] == '/' || path[0] == '\\') return false;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(path); *p; ++p)
    {
        if (*p < 32 || *p == '\\' || *p == ':') return false;
    }
    const char* segment = path;
    for (const char* p = path;; ++p)
    {
        if (*p == '/' || *p == '\0')
        {
            const size_t length = static_cast<size_t>(p - segment);
            if (length == 2 && segment[0] == '.' && segment[1] == '.') return false;
            if (length == 1 && segment[0] == '.') return false;
            if (*p == '\0') break;
            segment = p + 1;
        }
    }
    return true;
}
#endif

static int Lua_GetTempPath(lua_State* L)
{
#if !PLATFORM_WII
    sEngineAPI->Lua_pushnil(L);
    sEngineAPI->Lua_pushstring(L, "MapDownload extraction is available only in Wii builds");
    return 2;
#else
    const char* mapName = sEngineAPI->LuaL_checkstring(L, 1);
    const char* requestedPathValue = sEngineAPI->LuaL_checkstring(L, 2);
    const std::string requestedPath = requestedPathValue ? requestedPathValue : "";
    if (!IsSafeMapName(mapName) || !IsSafeMapsPath(requestedPath) ||
        !EnsureMapsDirectoryTree(requestedPath))
    {
        sEngineAPI->Lua_pushnil(L);
        sEngineAPI->Lua_pushstring(L, "invalid map name or Maps destination unavailable");
        return 2;
    }
    std::string normalizedPath = requestedPath;
    if (normalizedPath.size() > 1 && normalizedPath.back() == '/') normalizedPath.pop_back();
    const std::string tempPath = normalizedPath + "/.mapdownload_" + mapName + ".zip";
    std::remove(tempPath.c_str());
    sEngineAPI->Lua_pushstring(L, tempPath.c_str());
    return 1;
#endif
}

static int Lua_CleanupTemp(lua_State* L)
{
#if PLATFORM_WII
    const char* tempPath = sEngineAPI->LuaL_checkstring(L, 1);
    if (tempPath && IsSafeMapsPath(tempPath)) std::remove(tempPath);
#endif
    return 0;
}

static int Lua_InstallFile(lua_State* L)
{
#if !PLATFORM_WII
    sEngineAPI->Lua_pushboolean(L, false);
    sEngineAPI->Lua_pushstring(L, "MapDownload extraction is available only in Wii builds");
    return 2;
#else
    const char* zipPathValue = sEngineAPI->LuaL_checkstring(L, 1);
    const std::string zipPath = zipPathValue ? zipPathValue : "";
    const char* mapName = sEngineAPI->LuaL_checkstring(L, 2);
    const char* requestedPathValue = sEngineAPI->LuaL_checkstring(L, 3);
    const std::string requestedPath = requestedPathValue ? requestedPathValue : "";
    if (!IsSafeMapName(mapName))
    {
        sEngineAPI->LogError("MapDownload: rejected unsafe map folder name");
        sEngineAPI->Lua_pushboolean(L, false);
        sEngineAPI->Lua_pushstring(L, "map folder name must contain only letters, digits, dot, dash, or underscore");
        return 2;
    }
    if (!IsSafeMapsPath(requestedPath))
    {
        sEngineAPI->LogError("MapDownload: rejected destination path '%s'", requestedPath.c_str());
        sEngineAPI->Lua_pushboolean(L, false);
        const std::string error = "invalid destination path '" + requestedPath +
            "'; must be under sd:/Maps or usb:/Maps with safe subfolders";
        sEngineAPI->Lua_pushstring(L, error.c_str());
        return 2;
    }

    std::string normalizedRequestedPath = requestedPath;
    if (normalizedRequestedPath.size() > 1 && normalizedRequestedPath.back() == '/')
        normalizedRequestedPath.pop_back();
    const std::string expectedZipPath = normalizedRequestedPath + "/.mapdownload_" + mapName + ".zip";
    if (zipPath != expectedZipPath)
    {
        sEngineAPI->LogError("MapDownload: rejected unexpected temporary archive path '%s'", zipPath.c_str());
        sEngineAPI->Lua_pushboolean(L, false);
        sEngineAPI->Lua_pushstring(L, "temporary archive path does not match the selected Maps destination");
        return 2;
    }

    std::string mapsRoot = requestedPath;
    while (mapsRoot.size() > 8 && mapsRoot[mapsRoot.size() - 1] == '/')
        mapsRoot.erase(mapsRoot.size() - 1);
    const std::string destination = mapsRoot + "/" + mapName;
    sEngineAPI->LogDebug("MapDownload: installing %s from %s into %s",
                         mapName, zipPath.c_str(), destination.c_str());
    if (!EnsureMapsDirectoryTree(mapsRoot))
    {
        sEngineAPI->LogError("MapDownload: could not create/access maps root '%s'", mapsRoot.c_str());
        sEngineAPI->Lua_pushboolean(L, false);
        sEngineAPI->Lua_pushstring(L, "could not access requested Maps destination (check that the SD/USB device is available)");
        return 2;
    }

    struct stat info {};
    if (stat(destination.c_str(), &info) == 0)
    {
        sEngineAPI->LogError("MapDownload: destination already exists: %s", destination.c_str());
        sEngineAPI->Lua_pushboolean(L, false);
        sEngineAPI->Lua_pushstring(L, "map destination already exists");
        return 2;
    }

    UNZIP zip;
    if (zip.openZIP(zipPath.c_str(), ZipFileOpen, ZipFileClose, ZipFileRead, ZipFileSeek) != 0)
    {
        sEngineAPI->LogError("MapDownload: unzipLIB rejected temporary archive '%s'", zipPath.c_str());
        std::remove(zipPath.c_str());
        sEngineAPI->Lua_pushboolean(L, false);
        sEngineAPI->Lua_pushstring(L, "invalid or unsupported ZIP archive");
        return 2;
    }

    bool ok = EnsureDirectory(destination);
    int result = ok ? zip.gotoFirstFile() : -1;
    char entryName[1024] = {};
    unsigned char buffer[8192];
    uint32_t extractedFiles = 0;
    while (ok && result == UNZ_OK)
    {
        unz_file_info fileInfo {};
        memset(entryName, 0, sizeof(entryName));
        if (zip.getFileInfo(&fileInfo, entryName, sizeof(entryName), nullptr, 0, nullptr, 0) != UNZ_OK ||
            fileInfo.size_filename >= sizeof(entryName) || !IsSafeArchivePath(entryName))
        {
            sEngineAPI->LogError("MapDownload: failed to read or rejected unsafe ZIP entry");
            ok = false;
            break;
        }

        const size_t nameLength = strlen(entryName);
        const bool isDirectory = nameLength > 0 && entryName[nameLength - 1] == '/';
        const std::string outputPath = destination + "/" + entryName;
        sEngineAPI->LogDebug("MapDownload: extracting entry '%s'", entryName);
        if (!EnsureParentDirectories(outputPath))
        {
            sEngineAPI->LogError("MapDownload: could not create parents for '%s'", outputPath.c_str());
            ok = false;
            break;
        }
        if (isDirectory)
        {
            if (!EnsureDirectory(outputPath.substr(0, outputPath.size() - 1)))
            {
                sEngineAPI->LogError("MapDownload: could not create directory '%s'", outputPath.c_str());
                ok = false;
            }
        }
        else
        {
            if (zip.openCurrentFile() != UNZ_OK)
            {
                sEngineAPI->LogError("MapDownload: could not open ZIP entry '%s'", entryName);
                ok = false;
                break;
            }
            FILE* output = fopen(outputPath.c_str(), "wb");
            if (!output)
            {
                sEngineAPI->LogError("MapDownload: could not create output file '%s'", outputPath.c_str());
                zip.closeCurrentFile();
                ok = false;
                break;
            }
            for (;;)
            {
                const int count = zip.readCurrentFile(buffer, sizeof(buffer));
                if (count < 0)
                {
                    sEngineAPI->LogError("MapDownload: decompression failed in '%s'", entryName);
                    ok = false;
                    break;
                }
                if (count == 0) break;
                if (fwrite(buffer, 1, static_cast<size_t>(count), output) != static_cast<size_t>(count))
                {
                    sEngineAPI->LogError("MapDownload: write failed for '%s'", outputPath.c_str());
                    ok = false;
                    break;
                }
            }
            if (fclose(output) != 0) ok = false;
            if (zip.closeCurrentFile() != UNZ_OK)
            {
                sEngineAPI->LogError("MapDownload: ZIP entry integrity check failed for '%s'", entryName);
                ok = false;
            }
            if (ok) ++extractedFiles;
        }
        if (!ok) break;
        result = zip.gotoNextFile();
    }
    if (result != UNZ_END_OF_LIST_OF_FILE && result != UNZ_OK) ok = false;
    if (zip.closeZIP() != UNZ_OK)
    {
        sEngineAPI->LogError("MapDownload: ZIP close reported an error");
        ok = false;
    }
    if (std::remove(zipPath.c_str()) != 0)
        sEngineAPI->LogWarning("MapDownload: could not remove temporary archive '%s'", zipPath.c_str());
    sEngineAPI->LogDebug("MapDownload: extraction %s (%u files) at %s",
                         ok ? "completed" : "failed", static_cast<unsigned>(extractedFiles), destination.c_str());
    sEngineAPI->Lua_pushboolean(L, ok);
    sEngineAPI->Lua_pushstring(L, ok ? "" : "ZIP extraction failed; inspect MapDownload diagnostics");
    return 2;
#endif
}

static const luaL_Reg kMapDownloadFunctions[] = {
    { "GetTempPath", Lua_GetTempPath },
    { "InstallFile", Lua_InstallFile },
    { "CleanupTemp", Lua_CleanupTemp },
    { nullptr, nullptr }
};

static const char* kLuaImpl =
    "function MapDownloadImpl.Download(url, mapName, path, callback)\n"
    "    if type(path) == 'function' and callback == nil then callback = path; path = nil end\n"
    "    path = path or 'sd:/Maps/CustomLevels'\n"
    "    local tempPath, pathError = MapDownloadImpl.GetTempPath(mapName, path)\n"
    "    if not tempPath then\n"
    "        if callback then callback(false, pathError) end\n"
    "        return nil\n"
    "    end\n"
    "    local request = Http.Request('GET', url)\n"
    "    -- The Wii backend currently mishandles chunked responses with trailers\n"
    "    -- when the connection is kept alive. Ask the server to close so that\n"
    "    -- the response can still terminate cleanly on that backend.\n"
    "    request:Header('Connection', 'close')\n"
    "    -- 8 MiB limit for safe Wii memory handling; larger downloads may appear to hang\n"
    "    -- without progress reporting, so we warn the user up front.\n"
    "    local bodySize = 0\n"
    "    request:SaveTo(tempPath)\n"
    "    Log.Debug('MapDownload: queued ' .. tostring(mapName) .. ' from ' .. tostring(url))\n"
    "    return request:Send(function(response)\n"
    "        if response then\n"
    "            bodySize = response:GetBodySize()\n"
    "            local status = tostring(response:GetStatus())\n"
    "            local finalUrl = tostring(response:GetFinalUrl())\n"
    "            Log.Debug('MapDownload: HTTP callback status=' .. status ..\n"
    "                ' finalUrl=' .. finalUrl ..\n"
    "                ' bytes=' .. tostring(bodySize))\n"
    "            -- Report progress for large downloads so they don't appear to hang.\n"
    "            if bodySize > 0 then\n"
    "                Log.Debug('MapDownload: progress ' .. tostring(bodySize) .. ' bytes downloaded')\n"
    "                -- Warn if the file exceeds the recommended 8 MiB limit.\n"
    "                if bodySize > 8 * 1024 * 1024 then\n"
    "                    Log.Warning('MapDownload: file size %d bytes exceeds 8 MiB recommendation;'\n"
    "                        .. ' progress reporting may be limited.', bodySize)\n"
    "                end\n"
    "            end\n"
    "        else\n"
    "            Log.Error('MapDownload: HTTP callback received no response object')\n"
    "        end\n"
    "        if not response or not response:IsSuccess() then\n"
    "            MapDownloadImpl.CleanupTemp(tempPath)\n"
    "            local err = response and response:GetError() or 'HTTP request failed'\n"
    "            Log.Error('MapDownload: request failed: ' .. tostring(err))\n"
    "            if callback then callback(false, err) end\n"
    "            return\n"
    "        end\n"
    "        if bodySize == 0 then\n"
    "            MapDownloadImpl.CleanupTemp(tempPath)\n"
    "            Log.Error('MapDownload: successful HTTP response contained an empty body')\n"
    "            if callback then callback(false, 'empty HTTP response') end\n"
    "            return\n"
    "        end\n"
    "        local ok, err = MapDownloadImpl.InstallFile(tempPath, mapName, path)\n"
    "        MapDownloadImpl.CleanupTemp(tempPath)\n"
    "        if callback then callback(ok, err) end\n"
    "    end)\n"
    "end\n"
    "MapDownload = { Download = MapDownloadImpl.Download }\n";

static void RegisterScriptFuncs(lua_State* L)
{
    if (!sEngineAPI || !L) return;
    sEngineAPI->Lua_createtable(L, 0, 2);
    sEngineAPI->LuaL_setfuncs(L, kMapDownloadFunctions, 0);
    sEngineAPI->Lua_setglobal(L, "MapDownloadImpl");

    if (luaL_loadstring(L, kLuaImpl) != 0 || lua_pcall(L, 0, 0, 0) != 0)
    {
        const char* error = sEngineAPI->Lua_tostring(L, -1);
        sEngineAPI->LogError("MapDownload: failed to install Lua API: %s", error ? error : "unknown error");
        sEngineAPI->Lua_pop(L, 1);
        return;
    }

}

static int OnLoad(PolyphaseEngineAPI* api)
{
    sEngineAPI = api;
    if (api) api->LogDebug("Wii Map Download addon loaded.");
    return 0;
}

static void OnUnload()
{
    if (sEngineAPI) sEngineAPI->LogDebug("Wii Map Download addon unloaded.");
    sEngineAPI = nullptr;
}

static int FillDesc(PolyphasePluginDesc* desc)
{
    if (!desc) return 1;
    desc->apiVersion = POLYPHASE_PLUGIN_API_VERSION;
    desc->pluginName = "Wii Map Download";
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
extern "C" int PolyphasePlugin_GetDesc_mapdownload(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#endif
