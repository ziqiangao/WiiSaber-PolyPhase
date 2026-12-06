/**
 * @file SceneImport.cpp
 * @brief Editor addon that imports Unity-exported scene JSON as a Polyphase Scene asset.
 *        Registers a custom .json importer that detects Unity scene exports.
 *        Also provides a menu item to import scene + assets folder in one go.
 */

#include "Plugins/PolyphasePluginAPI.h"
#include "Plugins/PolyphaseEngineAPI.h"
#include "Plugins/EditorUIHooks.h"

extern "C"
{
#include "lauxlib.h"
}

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include <filesystem>

static PolyphaseEngineAPI* sEngineAPI = nullptr;
static EditorUIHooks* sEditorUI = nullptr;
static uint64_t sHookId = 0;

// ---------- Minimal JSON parser ----------

struct JsonValue
{
    enum Type { Null, Bool, Number, String, Array, Object };
    Type type = Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<std::pair<std::string, JsonValue>> object;
    std::vector<JsonValue> array;
};

struct Parser
{
    const char* s;
    size_t i;
    size_t n;
    std::string error;
};

static void SkipWs(Parser& p)
{
    while (p.i < p.n && (p.s[p.i] == ' ' || p.s[p.i] == '\t' ||
           p.s[p.i] == '\n' || p.s[p.i] == '\r'))
        ++p.i;
}

static bool ParseValue(Parser& p, JsonValue& out);

static bool ParseString(Parser& p, std::string& out)
{
    if (p.i >= p.n || p.s[p.i] != '"') return false;
    ++p.i;
    out.clear();
    while (p.i < p.n && p.s[p.i] != '"')
    {
        char c = p.s[p.i++];
        if (c == '\\')
        {
            if (p.i >= p.n) return false;
            char e = p.s[p.i++];
            switch (e)
            {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                default: out += e; break;
            }
        }
        else
        {
            out += c;
        }
    }
    if (p.i >= p.n) return false;
    ++p.i; // closing quote
    return true;
}

static bool ParseNumber(Parser& p, double& out)
{
    size_t start = p.i;
    if (p.i < p.n && (p.s[p.i] == '-' || p.s[p.i] == '+')) ++p.i;
    bool any = false;
    while (p.i < p.n && (isdigit((unsigned char)p.s[p.i]) || p.s[p.i] == '.' ||
           p.s[p.i] == 'e' || p.s[p.i] == 'E' || p.s[p.i] == '+' || p.s[p.i] == '-'))
    {
        ++p.i; any = true;
    }
    if (!any) return false;
    out = strtod(p.s + start, nullptr);
    return true;
}

static bool ParseArray(Parser& p, JsonValue& out)
{
    if (p.i >= p.n || p.s[p.i] != '[') return false;
    ++p.i;
    SkipWs(p);
    if (p.i < p.n && p.s[p.i] == ']') { ++p.i; out.type = JsonValue::Array; return true; }
    while (true)
    {
        JsonValue v;
        if (!ParseValue(p, v)) return false;
        out.array.push_back(v);
        SkipWs(p);
        if (p.i < p.n && p.s[p.i] == ',') { ++p.i; SkipWs(p); continue; }
        if (p.i < p.n && p.s[p.i] == ']') { ++p.i; break; }
        return false;
    }
    out.type = JsonValue::Array;
    return true;
}

static bool ParseObject(Parser& p, JsonValue& out)
{
    if (p.i >= p.n || p.s[p.i] != '{') return false;
    ++p.i;
    SkipWs(p);
    if (p.i < p.n && p.s[p.i] == '}') { ++p.i; out.type = JsonValue::Object; return true; }
    while (true)
    {
        std::string key;
        if (!ParseString(p, key)) return false;
        SkipWs(p);
        if (p.i >= p.n || p.s[p.i] != ':') return false;
        ++p.i;
        SkipWs(p);
        JsonValue v;
        if (!ParseValue(p, v)) return false;
        out.object.push_back({key, v});
        SkipWs(p);
        if (p.i < p.n && p.s[p.i] == ',') { ++p.i; SkipWs(p); continue; }
        if (p.i < p.n && p.s[p.i] == '}') { ++p.i; break; }
        return false;
    }
    out.type = JsonValue::Object;
    return true;
}

static bool ParseValue(Parser& p, JsonValue& out)
{
    SkipWs(p);
    if (p.i >= p.n) return false;
    if (p.s[p.i] == '{') return ParseObject(p, out);
    if (p.s[p.i] == '[') return ParseArray(p, out);
    if (p.s[p.i] == '"')
    {
        std::string str;
        if (!ParseString(p, str)) return false;
        out.type = JsonValue::String;
        out.string = str;
        return true;
    }
    if (p.s[p.i] == 't' && strncmp(p.s + p.i, "true", 4) == 0)
    {
        p.i += 4; out.type = JsonValue::Bool; out.boolean = true; return true;
    }
    if (p.s[p.i] == 'f' && strncmp(p.s + p.i, "false", 5) == 0)
    {
        p.i += 5; out.type = JsonValue::Bool; out.boolean = false; return true;
    }
    if (p.s[p.i] == 'n' && strncmp(p.s + p.i, "null", 4) == 0)
    {
        p.i += 4; out.type = JsonValue::Null; return true;
    }
    double num;
    if (ParseNumber(p, num))
    {
        out.type = JsonValue::Number; out.number = num; return true;
    }
    return false;
}

static JsonValue* GetField(JsonValue& o, const char* key)
{
    if (o.type != JsonValue::Object) return nullptr;
    for (auto& kv : o.object)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

static std::string ReadFile(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) return {};
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::string buf;
    buf.resize(sz);
    fread(buf.data(), 1, sz, f);
    fclose(f);
    return buf;
}

static std::string GetBaseDir(const std::string& path)
{
    size_t pos = path.find_last_of("/\\");
    if (pos == std::string::npos) return "";
    return path.substr(0, pos);
}

static std::string GetFileNameWithoutExt(const std::string& path)
{
    size_t slash = path.find_last_of("/\\");
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
        dot = path.size();
    size_t start = (slash == std::string::npos) ? 0 : slash + 1;
    return path.substr(start, dot - start);
}

struct NodeInfo
{
    std::string name;
    float pos[3] = {0,0,0};
    float rot[3] = {0,0,0};
    float scale[3] = {1,1,1};
    std::string meshPath;
    bool meshIsSkinned = false;
    std::vector<NodeInfo> children;
};

static void ParseNode(JsonValue& data, NodeInfo& out)
{
    if (data.type != JsonValue::Object) return;
    
    JsonValue* name = GetField(data, "name");
    if (name && name->type == JsonValue::String) out.name = name->string;
    
    JsonValue* pos = GetField(data, "position");
    if (pos && pos->type == JsonValue::Array && pos->array.size() >= 3)
    {
        out.pos[0] = (float)pos->array[0].number;
        out.pos[1] = (float)pos->array[1].number;
        out.pos[2] = (float)pos->array[2].number;
    }
    JsonValue* rot = GetField(data, "rotation");
    if (rot && rot->type == JsonValue::Array && rot->array.size() >= 3)
    {
        out.rot[0] = (float)rot->array[0].number;
        out.rot[1] = (float)rot->array[1].number;
        out.rot[2] = (float)rot->array[2].number;
    }
    JsonValue* scl = GetField(data, "scale");
    if (scl && scl->type == JsonValue::Array && scl->array.size() >= 3)
    {
        out.scale[0] = (float)scl->array[0].number;
        out.scale[1] = (float)scl->array[1].number;
        out.scale[2] = (float)scl->array[2].number;
    }
    
    JsonValue* meshField = GetField(data, "meshPath");
    if (meshField && meshField->type == JsonValue::String && !meshField->string.empty())
    {
        out.meshPath = meshField->string;
    }
    
    JsonValue* children = GetField(data, "children");
    if (children && children->type == JsonValue::Array)
    {
        for (auto& c : children->array)
        {
            NodeInfo child;
            ParseNode(c, child);
            out.children.push_back(std::move(child));
        }
    }
}

static bool IsUnitySceneExport(const char* filePath)
{
    std::string content = ReadFile(filePath);
    if (content.empty()) return false;
    return content.find("\"nodes\"") != std::string::npos && 
           content.find("\"meshPath\"") != std::string::npos;
}

// Global reference to buildNode function (set during import)
static int sBuildNodeRef = LUA_REFNIL;

static void BuildNodeLua(lua_State* L, const NodeInfo& node, int parentRef)
{
    if (!sEngineAPI) return;
    
    // Push buildNode function (stored at registry index)
    lua_rawgeti(L, LUA_REGISTRYINDEX, sBuildNodeRef);
    
    // Push parent (nil for root = 0 in Lua)
    if (parentRef == LUA_REFNIL)
        sEngineAPI->Lua_pushnil(L);
    else
        lua_rawgeti(L, LUA_REGISTRYINDEX, parentRef);
    
    // Create node info table
    sEngineAPI->Lua_createtable(L, 0, 7);
    
    // name
    sEngineAPI->Lua_pushstring(L, node.name.c_str());
    sEngineAPI->Lua_setfield(L, -2, "name");
    
    // pos
    sEngineAPI->Lua_createtable(L, 3, 0);
    sEngineAPI->Lua_pushnumber(L, node.pos[0]);
    sEngineAPI->Lua_pushinteger(L, 1);
    sEngineAPI->Lua_rawset(L, -3);
    sEngineAPI->Lua_pushnumber(L, node.pos[1]);
    sEngineAPI->Lua_pushinteger(L, 2);
    sEngineAPI->Lua_rawset(L, -3);
    sEngineAPI->Lua_pushnumber(L, node.pos[2]);
    sEngineAPI->Lua_pushinteger(L, 3);
    sEngineAPI->Lua_rawset(L, -3);
    sEngineAPI->Lua_setfield(L, -2, "pos");
    
    // rot
    sEngineAPI->Lua_createtable(L, 3, 0);
    sEngineAPI->Lua_pushnumber(L, node.rot[0]);
    sEngineAPI->Lua_pushinteger(L, 1);
    sEngineAPI->Lua_rawset(L, -3);
    sEngineAPI->Lua_pushnumber(L, node.rot[1]);
    sEngineAPI->Lua_pushinteger(L, 2);
    sEngineAPI->Lua_rawset(L, -3);
    sEngineAPI->Lua_pushnumber(L, node.rot[2]);
    sEngineAPI->Lua_pushinteger(L, 3);
    sEngineAPI->Lua_rawset(L, -3);
    sEngineAPI->Lua_setfield(L, -2, "rot");
    
    // scale
    sEngineAPI->Lua_createtable(L, 3, 0);
    sEngineAPI->Lua_pushnumber(L, node.scale[0]);
    sEngineAPI->Lua_pushinteger(L, 1);
    sEngineAPI->Lua_rawset(L, -3);
    sEngineAPI->Lua_pushnumber(L, node.scale[1]);
    sEngineAPI->Lua_pushinteger(L, 2);
    sEngineAPI->Lua_rawset(L, -3);
    sEngineAPI->Lua_pushnumber(L, node.scale[2]);
    sEngineAPI->Lua_pushinteger(L, 3);
    sEngineAPI->Lua_rawset(L, -3);
    sEngineAPI->Lua_setfield(L, -2, "scale");
    
    // meshPath
    if (!node.meshPath.empty())
    {
        sEngineAPI->Lua_pushstring(L, node.meshPath.c_str());
        sEngineAPI->Lua_setfield(L, -2, "meshPath");
    }
    
    // children (empty for now - handled recursively in Lua)
    sEngineAPI->Lua_createtable(L, 0, 0);
    sEngineAPI->Lua_setfield(L, -2, "children");
    
    // Call buildNode(parent, info)
    if (lua_pcall(L, 2, 1, 0) != 0)
    {
        const char* err = sEngineAPI->Lua_tostring(L, -1);
        sEngineAPI->LogError("Failed to build node '%s': %s", node.name.c_str(), err ? err : "unknown");
        sEngineAPI->Lua_pop(L, 1);
        return;
    }
    
    // Store the created node in registry for children to reference
    int nodeRef = luaL_ref(L, LUA_REGISTRYINDEX);
    
    // Recursively build children
    for (const auto& child : node.children)
    {
        BuildNodeLua(L, child, nodeRef);
    }
    
    // Release node reference
    luaL_unref(L, LUA_REGISTRYINDEX, nodeRef);
}

static void ImportSceneToWorld(World* world, const char* jsonPath, const char* sceneName)
{
    std::string content = ReadFile(jsonPath);
    if (content.empty()) return;

    Parser p{content.c_str(), 0, content.size(), {}};
    JsonValue root;
    if (!ParseValue(p, root))
    {
        sEngineAPI->LogError("SceneImport: failed to parse %s", jsonPath);
        return;
    }

    std::string baseDir = GetBaseDir(jsonPath);

    JsonValue* nodes = GetField(root, "nodes");
    if (!nodes || nodes->type != JsonValue::Array)
    {
        sEngineAPI->LogError("SceneImport: no nodes array found");
        return;
    }

    // Parse all nodes into C++ structure first
    std::vector<NodeInfo> rootNodes;
    for (auto& n : nodes->array)
    {
        NodeInfo node;
        ParseNode(n, node);
        rootNodes.push_back(std::move(node));
    }

    // Build scene via Lua - this allows proper parenting
    lua_State* L = sEngineAPI->GetLua();
    if (!L) return;

    // Compile the buildNode function
    const char* luaCode = 
        "local function buildNode(parent, info)\n"
        "    local world = Engine.GetWorld(0)\n"
        "    local nodeType = (info.meshPath and info.meshPath ~= '') and 'StaticMesh3D' or 'Node3D'\n"
        "    local pos = Vector3(info.pos[1], info.pos[2], info.pos[3])\n"
        "    local node = world:SpawnNode(nodeType, pos)\n"
        "    node.Name = info.name\n"
        "    node.Rotation = Vector3(info.rot[1], info.rot[2], info.rot[3])\n"
        "    node.Scale = Vector3(info.scale[1], info.scale[2], info.scale[3])\n"
        "    if parent then\n"
        "        node:Attach(parent)\n"
        "    end\n"
        "    if info.meshPath and info.meshPath ~= '' then\n"
        "        local meshName = info.meshPath:match('([^/\\\\]+)%.obj$') or info.meshPath\n"
        "        local mesh = Asset.Load(meshName)\n"
        "        if mesh then\n"
        "            StaticMesh3D.SetStaticMesh(node, mesh)\n"
        "        else\n"
        "            LogWarning('Mesh asset not found: ' .. meshName)\n"
        "        end\n"
        "    end\n"
        "    for _, child in ipairs(info.children or {}) do\n"
        "        buildNode(node, child)\n"
        "    end\n"
        "    return node\n"
        "end\n"
        "return buildNode";
    
    if (luaL_loadstring(L, luaCode) != 0)
    {
        const char* err = sEngineAPI->Lua_tostring(L, -1);
        sEngineAPI->LogError("Failed to compile buildNode: %s", err ? err : "unknown");
        sEngineAPI->Lua_pop(L, 1);
        return;
    }
    
    // Call the chunk to get the buildNode function
    if (lua_pcall(L, 0, 1, 0) != 0)
    {
        const char* err = sEngineAPI->Lua_tostring(L, -1);
        sEngineAPI->LogError("Failed to get buildNode: %s", err ? err : "unknown");
        sEngineAPI->Lua_pop(L, 1);
        return;
    }
    
    // Store buildNode function in registry
    sBuildNodeRef = luaL_ref(L, LUA_REGISTRYINDEX);
    
    // Build each root node (parent = nil = LUA_REFNIL)
    for (auto& node : rootNodes)
    {
        BuildNodeLua(L, node, LUA_REFNIL);
    }
    
    // Clean up
    luaL_unref(L, LUA_REGISTRYINDEX, sBuildNodeRef);
    sBuildNodeRef = LUA_REFNIL;

    sEngineAPI->LogDebug("SceneImport: imported scene '%s' from %s", sceneName, jsonPath);
}

// AssetImporter callback
static bool ImportUnitySceneJson(const char* filePath, const char* extension, void* userData)
{
    if (!sEngineAPI) return false;
    
    if (!IsUnitySceneExport(filePath))
        return false;
    
    sEngineAPI->LogDebug("SceneImport: Detected Unity scene export, importing as Scene asset: %s", filePath);
    
    std::string sceneName = GetFileNameWithoutExt(filePath);
    
    int32_t numWorlds = sEngineAPI->GetNumWorlds();
    if (numWorlds <= 0)
    {
        sEngineAPI->LogError("SceneImport: No worlds available for import");
        return false;
    }
    World* world = sEngineAPI->GetWorld(0);
    
    ImportSceneToWorld(world, filePath, sceneName.c_str());
    return true;
}

// ---------- Editor UI ----------

static void OnMenuImportScene(void* userData)
{
    if (!sEngineAPI || !sEditorUI) return;

    char outPath[1024] = {0};
    int result = sEditorUI->ShowOpenFileDialog(
        "Import Unity Scene",
        "JSON Files (*.json)\0*.json\0All Files (*.*)\0*.*\0",
        nullptr,
        outPath,
        sizeof(outPath)
    );

    if (result == 1 && outPath[0])
    {
        if (IsUnitySceneExport(outPath))
        {
            std::string sceneName = GetFileNameWithoutExt(outPath);
            int32_t numWorlds = sEngineAPI->GetNumWorlds();
            if (numWorlds > 0)
                ImportSceneToWorld(sEngineAPI->GetWorld(0), outPath, sceneName.c_str());
        }
        else
        {
            sEngineAPI->LogWarning("SceneImport: Selected file is not a Unity scene export");
        }
    }
}

static void OnMenuImportSceneAndAssets(void* userData)
{
    if (!sEngineAPI || !sEditorUI) return;

    char jsonPath[1024] = {0};
    int result = sEditorUI->ShowOpenFileDialog(
        "Import Unity Scene + Assets - Step 1: Select scene.json",
        "JSON Files (*.json)\0*.json\0All Files (*.*)\0*.*\0",
        nullptr,
        jsonPath,
        sizeof(jsonPath)
    );
    if (result != 1 || !jsonPath[0]) return;

    if (!IsUnitySceneExport(jsonPath))
    {
        sEngineAPI->LogWarning("SceneImport: Selected file is not a Unity scene export");
        return;
    }

    char assetsPath[1024] = {0};
    result = sEditorUI->ShowOpenFileDialog(
        "Import Unity Scene + Assets - Step 2: Select scene_Assets folder",
        "Folders\0\0",
        nullptr,
        assetsPath,
        sizeof(assetsPath)
    );
    if (result != 1 || !assetsPath[0]) return;

    std::string sceneName = GetFileNameWithoutExt(jsonPath);
    int32_t numWorlds = sEngineAPI->GetNumWorlds();
    if (numWorlds > 0)
    {
        World* world = sEngineAPI->GetWorld(0);
        ImportSceneToWorld(world, jsonPath, sceneName.c_str());
    }

    sEngineAPI->LogDebug("SceneImport: Scene imported. Now drag '%s' into Asset Browser to import meshes.", assetsPath);
    sEngineAPI->LogWarning("SceneImport: Mesh assets must still be imported manually - drag the assets folder into Asset Browser");
}

static void RegisterEditorUI(EditorUIHooks* hooks, uint64_t hookId)
{
    sEditorUI = hooks;
    sHookId = hookId;

    if (sEngineAPI) sEngineAPI->LogDebug("SceneImport: RegisterEditorUI called, hookId=%llu", (unsigned long long)hookId);

    hooks->RegisterAssetImporter(hookId, ".json", ImportUnitySceneJson, nullptr);
    hooks->AddMenuItem(hookId, "File", "Import Unity Scene", OnMenuImportScene, nullptr, "Ctrl+Shift+I");
    hooks->AddMenuItem(hookId, "File", "Import Unity Scene + Assets", OnMenuImportSceneAndAssets, nullptr, "Ctrl+Shift+Alt+I");
    
    if (sEngineAPI) sEngineAPI->LogDebug("SceneImport: Menu items and asset importer registered");
}

// ---------- Lua binding ----------

static int Lua_Import(lua_State* L)
{
    if (!sEngineAPI) { sEngineAPI->Lua_pushboolean(L, false); return 1; }
    const char* path = sEngineAPI->Lua_tostring(L, 1);
    if (!path) { sEngineAPI->Lua_pushboolean(L, false); return 1; }

    if (!IsUnitySceneExport(path))
    {
        sEngineAPI->Lua_pushboolean(L, false);
        return 1;
    }

    int32_t numWorlds = sEngineAPI->GetNumWorlds();
    if (numWorlds <= 0) { sEngineAPI->Lua_pushboolean(L, false); return 1; }
    
    std::string sceneName = GetFileNameWithoutExt(path);
    ImportSceneToWorld(sEngineAPI->GetWorld(0), path, sceneName.c_str());
    sEngineAPI->Lua_pushboolean(L, true);
    return 1;
}

static int OnLoad(PolyphaseEngineAPI* api)
{
    sEngineAPI = api;
    if (api) api->LogDebug("SceneImport addon loaded.");
    return 0;
}

static void OnUnload()
{
    if (sEngineAPI && sEditorUI && sHookId)
    {
        sEditorUI->RemoveMenuItem(sHookId, "File", "Import Unity Scene");
        sEditorUI->RemoveMenuItem(sHookId, "File", "Import Unity Scene + Assets");
    }
    if (sEngineAPI) sEngineAPI->LogDebug("SceneImport addon unloaded.");
    sEngineAPI = nullptr;
    sEditorUI = nullptr;
    sHookId = 0;
}

static const luaL_Reg sFuncs[] = {
    { "Import", Lua_Import },
    { nullptr, nullptr }
};

static void RegisterScriptFuncs(lua_State* L)
{
    if (!sEngineAPI || !L) return;
    sEngineAPI->Lua_createtable(L, 0, 1);
    sEngineAPI->LuaL_setfuncs(L, sFuncs, 0);
    sEngineAPI->Lua_setglobal(L, "SceneImport");
}

static int FillDesc(PolyphasePluginDesc* desc)
{
    if (!desc) return 1;
    desc->apiVersion = POLYPHASE_PLUGIN_API_VERSION;
    desc->pluginName = "SceneImport";
    desc->pluginVersion = "1.0.0";
    desc->OnLoad = OnLoad;
    desc->OnUnload = OnUnload;
    desc->Tick = nullptr;
    desc->TickEditor = nullptr;
    desc->RegisterTypes = nullptr;
    desc->RegisterScriptFuncs = RegisterScriptFuncs;
    desc->RegisterEditorUI = RegisterEditorUI;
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
extern "C" int PolyphasePlugin_GetDesc_sceneimport(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#endif
