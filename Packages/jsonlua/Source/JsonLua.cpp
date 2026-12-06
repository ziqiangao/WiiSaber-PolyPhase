/**
 * @file JsonLua.cpp
 * @brief JSON string parser that creates native Lua values.
 */

#include "Plugins/PolyphasePluginAPI.h"
#include "Plugins/PolyphaseEngineAPI.h"

extern "C"
{
#include "lauxlib.h"
}

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

static PolyphaseEngineAPI* sEngineAPI = nullptr;

namespace
{
constexpr size_t kMaxJsonBytes = 1024 * 1024;
constexpr unsigned int kMaxDepth = 64;

enum class JsonType
{
    Null,
    Boolean,
    Number,
    String,
    Array,
    Object
};

struct JsonValue
{
    JsonType type = JsonType::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<JsonValue> array;
    std::vector<std::pair<std::string, JsonValue>> object;
};

class JsonParser
{
public:
    JsonParser(const char* input, size_t length) : mInput(input), mLength(length) {}

    bool Parse(JsonValue& value, std::string& error)
    {
        SkipWhitespace();
        if (!ParseValue(value, 0))
        {
            error = mError.empty() ? "invalid JSON" : mError;
            return false;
        }
        SkipWhitespace();
        if (mPosition != mLength)
        {
            error = "unexpected characters after JSON value";
            return false;
        }
        return true;
    }

private:
    void SkipWhitespace()
    {
        while (mPosition < mLength)
        {
            const char ch = mInput[mPosition];
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n')
            {
                break;
            }
            ++mPosition;
        }
    }

    bool Fail(const char* message)
    {
        if (mError.empty())
        {
            mError = message;
        }
        return false;
    }

    bool Consume(char ch)
    {
        if (mPosition >= mLength || mInput[mPosition] != ch)
        {
            return false;
        }
        ++mPosition;
        return true;
    }

    bool ParseValue(JsonValue& value, unsigned int depth)
    {
        if (depth > kMaxDepth)
        {
            return Fail("JSON nesting exceeds 64 levels");
        }
        SkipWhitespace();
        if (mPosition >= mLength)
        {
            return Fail("unexpected end of JSON");
        }

        switch (mInput[mPosition])
        {
        case 'n':
            if (!ParseLiteral("null")) return Fail("invalid JSON literal");
            value.type = JsonType::Null;
            return true;
        case 't':
            if (!ParseLiteral("true")) return Fail("invalid JSON literal");
            value.type = JsonType::Boolean;
            value.boolean = true;
            return true;
        case 'f':
            if (!ParseLiteral("false")) return Fail("invalid JSON literal");
            value.type = JsonType::Boolean;
            value.boolean = false;
            return true;
        case '"':
            value.type = JsonType::String;
            return ParseString(value.string);
        case '[':
            return ParseArray(value, depth);
        case '{':
            return ParseObject(value, depth);
        default:
            if (mInput[mPosition] == '-' ||
                (mInput[mPosition] >= '0' && mInput[mPosition] <= '9'))
            {
                return ParseNumber(value);
            }
            return Fail("unexpected character in JSON");
        }
    }

    bool ParseLiteral(const char* literal)
    {
        size_t index = 0;
        while (literal[index] != '\0')
        {
            if (mPosition >= mLength || mInput[mPosition] != literal[index])
            {
                return false;
            }
            ++mPosition;
            ++index;
        }
        return true;
    }

    static void AppendUtf8(std::string& output, unsigned int codepoint)
    {
        if (codepoint <= 0x7F)
        {
            output.push_back(static_cast<char>(codepoint));
        }
        else if (codepoint <= 0x7FF)
        {
            output.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
            output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
        else if (codepoint <= 0xFFFF)
        {
            output.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
            output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
        else
        {
            output.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
            output.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
    }

    bool ParseHexQuad(unsigned int& value)
    {
        if (mLength - mPosition < 4)
        {
            return Fail("incomplete Unicode escape");
        }
        value = 0;
        for (int i = 0; i < 4; ++i)
        {
            const char ch = mInput[mPosition++];
            value <<= 4;
            if (ch >= '0' && ch <= '9') value |= static_cast<unsigned int>(ch - '0');
            else if (ch >= 'a' && ch <= 'f') value |= static_cast<unsigned int>(ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'F') value |= static_cast<unsigned int>(ch - 'A' + 10);
            else return Fail("invalid Unicode escape");
        }
        return true;
    }

    bool ParseString(std::string& output)
    {
        if (!Consume('"'))
        {
            return Fail("expected JSON string");
        }
        while (mPosition < mLength)
        {
            const unsigned char ch = static_cast<unsigned char>(mInput[mPosition++]);
            if (ch == '"')
            {
                return true;
            }
            if (ch < 0x20)
            {
                return Fail("unescaped control character in JSON string");
            }
            if (ch != '\\')
            {
                output.push_back(static_cast<char>(ch));
                continue;
            }
            if (mPosition >= mLength)
            {
                return Fail("incomplete JSON escape");
            }
            const char escape = mInput[mPosition++];
            switch (escape)
            {
            case '"': output.push_back('"'); break;
            case '\\': output.push_back('\\'); break;
            case '/': output.push_back('/'); break;
            case 'b': output.push_back('\b'); break;
            case 'f': output.push_back('\f'); break;
            case 'n': output.push_back('\n'); break;
            case 'r': output.push_back('\r'); break;
            case 't': output.push_back('\t'); break;
            case 'u':
            {
                unsigned int codepoint = 0;
                if (!ParseHexQuad(codepoint))
                {
                    return false;
                }
                if (codepoint == 0)
                {
                    return Fail("JSON strings cannot contain NUL with this engine Lua API");
                }
                if (codepoint >= 0xD800 && codepoint <= 0xDBFF)
                {
                    if (mLength - mPosition < 6 ||
                        mInput[mPosition] != '\\' || mInput[mPosition + 1] != 'u')
                    {
                        return Fail("high surrogate must be followed by a low surrogate");
                    }
                    mPosition += 2;
                    unsigned int low = 0;
                    if (!ParseHexQuad(low) || low < 0xDC00 || low > 0xDFFF)
                    {
                        return Fail("invalid low surrogate");
                    }
                    codepoint = 0x10000 + ((codepoint - 0xD800) << 10) +
                                (low - 0xDC00);
                }
                else if (codepoint >= 0xDC00 && codepoint <= 0xDFFF)
                {
                    return Fail("unexpected low surrogate");
                }
                AppendUtf8(output, codepoint);
                break;
            }
            default:
                return Fail("invalid JSON string escape");
            }
        }
        return Fail("unterminated JSON string");
    }

    bool ParseNumber(JsonValue& value)
    {
        const size_t start = mPosition;
        Consume('-');
        if (Consume('0'))
        {
            if (mPosition < mLength && mInput[mPosition] >= '0' &&
                mInput[mPosition] <= '9')
            {
                return Fail("leading zero in JSON number");
            }
        }
        else
        {
            if (mPosition >= mLength || mInput[mPosition] < '1' ||
                mInput[mPosition] > '9')
            {
                return Fail("invalid JSON number");
            }
            while (mPosition < mLength && mInput[mPosition] >= '0' &&
                   mInput[mPosition] <= '9')
            {
                ++mPosition;
            }
        }
        if (Consume('.'))
        {
            const size_t fractionStart = mPosition;
            while (mPosition < mLength && mInput[mPosition] >= '0' &&
                   mInput[mPosition] <= '9')
            {
                ++mPosition;
            }
            if (fractionStart == mPosition)
            {
                return Fail("fraction requires at least one digit");
            }
        }
        if (mPosition < mLength && (mInput[mPosition] == 'e' || mInput[mPosition] == 'E'))
        {
            ++mPosition;
            if (mPosition < mLength && (mInput[mPosition] == '+' || mInput[mPosition] == '-'))
            {
                ++mPosition;
            }
            const size_t exponentStart = mPosition;
            while (mPosition < mLength && mInput[mPosition] >= '0' &&
                   mInput[mPosition] <= '9')
            {
                ++mPosition;
            }
            if (exponentStart == mPosition)
            {
                return Fail("exponent requires at least one digit");
            }
        }

        std::string token(mInput + start, mPosition - start);
        char* end = nullptr;
        errno = 0;
        const double number = std::strtod(token.c_str(), &end);
        if (end == token.c_str() || *end != '\0' || errno == ERANGE ||
            !std::isfinite(number))
        {
            return Fail("JSON number is outside the supported numeric range");
        }
        value.type = JsonType::Number;
        value.number = number;
        return true;
    }

    bool ParseArray(JsonValue& value, unsigned int depth)
    {
        Consume('[');
        value.type = JsonType::Array;
        SkipWhitespace();
        if (Consume(']'))
        {
            return true;
        }
        for (;;)
        {
            JsonValue element;
            if (!ParseValue(element, depth + 1))
            {
                return false;
            }
            value.array.push_back(std::move(element));
            SkipWhitespace();
            if (Consume(']'))
            {
                return true;
            }
            if (!Consume(','))
            {
                return Fail("expected ',' or ']' in JSON array");
            }
        }
    }

    bool ParseObject(JsonValue& value, unsigned int depth)
    {
        Consume('{');
        value.type = JsonType::Object;
        SkipWhitespace();
        if (Consume('}'))
        {
            return true;
        }
        for (;;)
        {
            SkipWhitespace();
            std::string key;
            if (!ParseString(key))
            {
                return false;
            }
            SkipWhitespace();
            if (!Consume(':'))
            {
                return Fail("expected ':' after JSON object key");
            }
            JsonValue member;
            if (!ParseValue(member, depth + 1))
            {
                return false;
            }
            value.object.emplace_back(std::move(key), std::move(member));
            SkipWhitespace();
            if (Consume('}'))
            {
                return true;
            }
            if (!Consume(','))
            {
                return Fail("expected ',' or '}' in JSON object");
            }
        }
    }

    const char* mInput;
    size_t mLength;
    size_t mPosition = 0;
    std::string mError;
};

void PushLuaValue(lua_State* L, const JsonValue& value)
{
    switch (value.type)
    {
    case JsonType::Null:
        sEngineAPI->Lua_pushnil(L);
        break;
    case JsonType::Boolean:
        sEngineAPI->Lua_pushboolean(L, value.boolean ? 1 : 0);
        break;
    case JsonType::Number:
        sEngineAPI->Lua_pushnumber(L, value.number);
        break;
    case JsonType::String:
        sEngineAPI->Lua_pushstring(L, value.string.c_str());
        break;
    case JsonType::Array:
        sEngineAPI->Lua_createtable(L, static_cast<int>(value.array.size()), 0);
        for (size_t i = 0; i < value.array.size(); ++i)
        {
            sEngineAPI->Lua_pushinteger(L, static_cast<long long>(i + 1));
            PushLuaValue(L, value.array[i]);
            sEngineAPI->Lua_rawset(L, -3);
        }
        break;
    case JsonType::Object:
        sEngineAPI->Lua_createtable(L, 0, static_cast<int>(value.object.size()));
        for (const auto& member : value.object)
        {
            sEngineAPI->Lua_pushstring(L, member.first.c_str());
            PushLuaValue(L, member.second);
            sEngineAPI->Lua_settable(L, -3);
        }
        break;
    }
}
}

static int Lua_Parse(lua_State* L)
{
    const char* input = sEngineAPI->LuaL_checkstring(L, 1);
    const size_t length = std::char_traits<char>::length(input);
    if (length > kMaxJsonBytes)
    {
        sEngineAPI->Lua_pushnil(L);
        sEngineAPI->Lua_pushstring(L, "JSON input exceeds 1 MiB");
        return 2;
    }

    JsonValue root;
    std::string error;
    JsonParser parser(input, length);
    if (!parser.Parse(root, error))
    {
        sEngineAPI->Lua_pushnil(L);
        sEngineAPI->Lua_pushstring(L, error.c_str());
        return 2;
    }
    PushLuaValue(L, root);
    return 1;
}

static const luaL_Reg sJsonFunctions[] =
{
    { "Parse", Lua_Parse },
    { nullptr, nullptr }
};

static int OnLoad(PolyphaseEngineAPI* api)
{
    if (api == nullptr)
    {
        return 1;
    }
    sEngineAPI = api;
    api->LogDebug("JSON to Lua addon loaded.");
    return 0;
}

static void OnUnload()
{
    if (sEngineAPI != nullptr)
    {
        sEngineAPI->LogDebug("JSON to Lua addon unloaded.");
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
    sEngineAPI->LuaL_setfuncs(L, sJsonFunctions, 0);
    sEngineAPI->Lua_setglobal(L, "Json");
}

static int FillDesc(PolyphasePluginDesc* desc)
{
    if (desc == nullptr)
    {
        return 1;
    }
    desc->apiVersion = POLYPHASE_PLUGIN_API_VERSION;
    desc->pluginName = "JSON to Lua";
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
extern "C" int PolyphasePlugin_GetDesc_jsonlua(PolyphasePluginDesc* desc)
{
    return FillDesc(desc);
}
#endif
