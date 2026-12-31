// FreeFalcon BSD 2-Clause License
// Zero-dependency RFC 8259 JSON DOM, parser, and pretty-printer for data files.
#include "ffjson.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <system_error>

#ifndef FFJSON_STANDALONE
#include "falclib.h"
#include "f4find.h"
extern "C"
{
#include "codelib/resources/reslib/src/resmgr.h"
}
#endif

bool g_bExportJson = true;
bool g_bForceExportJson = false;

namespace
{

const std::string kEmptyString;
constexpr int kMaxParseDepth = 128;

bool EqualsIgnoreCase(const std::string &a, const char *b)
{
    if (!b)
        return false;
    size_t i = 0;
    for (; i < a.size() && b[i] != '\0'; ++i)
    {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z')
            ca = static_cast<unsigned char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = static_cast<unsigned char>(cb - 'A' + 'a');
        if (ca != cb)
            return false;
    }
    return i == a.size() && b[i] == '\0';
}

void AppendUtf8(std::string &out, uint32_t cp)
{
    if (cp <= 0x7F)
    {
        out.push_back(static_cast<char>(cp));
    }
    else if (cp <= 0x7FF)
    {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else if (cp <= 0xFFFF)
    {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else if (cp <= 0x10FFFF)
    {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class Parser
{
public:
    explicit Parser(const std::string &src) : src_(src), pos_(0), line_(1), col_(1)
    {
        // Skip optional UTF-8 BOM.
        if (src_.size() >= 3 &&
            static_cast<unsigned char>(src_[0]) == 0xEF &&
            static_cast<unsigned char>(src_[1]) == 0xBB &&
            static_cast<unsigned char>(src_[2]) == 0xBF)
        {
            pos_ = 3;
        }
    }

    bool ParseRoot(FFJson &out, std::string *errMsg)
    {
        SkipWhitespace();
        if (!ParseValue(out, 0))
        {
            if (errMsg)
                *errMsg = err_;
            return false;
        }
        SkipWhitespace();
        if (pos_ != src_.size())
        {
            SetError("unexpected trailing characters");
            if (errMsg)
                *errMsg = err_;
            return false;
        }
        return true;
    }

private:
    const std::string &src_;
    size_t pos_;
    int line_;
    int col_;
    std::string err_;

    bool Eof() const { return pos_ >= src_.size(); }
    char Peek() const { return Eof() ? '\0' : src_[pos_]; }

    char Advance()
    {
        char c = src_[pos_++];
        if (c == '\n')
        {
            ++line_;
            col_ = 1;
        }
        else
        {
            ++col_;
        }
        return c;
    }

    void SetError(const std::string &msg)
    {
        if (err_.empty())
        {
            err_ = "line " + std::to_string(line_) + ", col " +
                   std::to_string(col_) + ": " + msg;
        }
    }

    void SkipWhitespace()
    {
        while (!Eof())
        {
            char c = Peek();
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                Advance();
            else
                break;
        }
    }

    bool ParseValue(FFJson &out, int depth)
    {
        if (depth > kMaxParseDepth)
        {
            SetError("maximum nesting depth exceeded");
            return false;
        }
        SkipWhitespace();
        if (Eof())
        {
            SetError("unexpected end of input");
            return false;
        }
        char c = Peek();
        if (c == '{')
            return ParseObject(out, depth + 1);
        if (c == '[')
            return ParseArray(out, depth + 1);
        if (c == '"')
        {
            std::string s;
            if (!ParseString(s))
                return false;
            out = FFJson(std::move(s));
            return true;
        }
        if (c == 't')
            return ParseLiteral("true", FFJson(true), out);
        if (c == 'f')
            return ParseLiteral("false", FFJson(false), out);
        if (c == 'n')
            return ParseLiteral("null", FFJson(nullptr), out);
        if (c == '-' || (c >= '0' && c <= '9'))
            return ParseNumber(out);

        SetError(std::string("unexpected character '") + c + "'");
        return false;
    }

    bool ParseLiteral(const char *lit, FFJson val, FFJson &out)
    {
        size_t len = std::strlen(lit);
        if (pos_ + len > src_.size() || src_.compare(pos_, len, lit) != 0)
        {
            SetError(std::string("expected '") + lit + "'");
            return false;
        }
        for (size_t i = 0; i < len; ++i)
            Advance();
        out = std::move(val);
        return true;
    }

    bool ParseHex4(uint32_t &outVal)
    {
        outVal = 0;
        for (int i = 0; i < 4; ++i)
        {
            if (Eof())
            {
                SetError("truncated unicode escape");
                return false;
            }
            char c = Advance();
            outVal <<= 4;
            if (c >= '0' && c <= '9')
                outVal |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f')
                outVal |= static_cast<uint32_t>(10 + c - 'a');
            else if (c >= 'A' && c <= 'F')
                outVal |= static_cast<uint32_t>(10 + c - 'A');
            else
            {
                SetError("invalid hex digit in unicode escape");
                return false;
            }
        }
        return true;
    }

    bool ParseString(std::string &out)
    {
        out.clear();
        if (Advance() != '"')
        {
            SetError("expected '\"'");
            return false;
        }
        while (!Eof())
        {
            char c = Advance();
            if (c == '"')
                return true;
            if (static_cast<unsigned char>(c) < 0x20)
            {
                SetError("unescaped control character in string");
                return false;
            }
            if (c == '\\')
            {
                if (Eof())
                {
                    SetError("unterminated escape sequence");
                    return false;
                }
                char esc = Advance();
                switch (esc)
                {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u':
                {
                    uint32_t cp = 0;
                    if (!ParseHex4(cp))
                        return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF)
                    {
                        // UTF-16 surrogate pair
                        if (pos_ + 6 <= src_.size() && src_[pos_] == '\\' &&
                            src_[pos_ + 1] == 'u')
                        {
                            Advance();
                            Advance();
                            uint32_t low = 0;
                            if (!ParseHex4(low))
                                return false;
                            if (low >= 0xDC00 && low <= 0xDFFF)
                            {
                                cp = 0x10000 + (((cp - 0xD800) << 10) |
                                                (low - 0xDC00));
                            }
                        }
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default:
                    SetError(std::string("invalid escape '\\") + esc + "'");
                    return false;
                }
            }
            else
            {
                out.push_back(c);
            }
        }
        SetError("unterminated string");
        return false;
    }

    bool ParseNumber(FFJson &out)
    {
        size_t start = pos_;
        bool isFloat = false;

        if (Peek() == '-')
            Advance();

        if (Eof())
        {
            SetError("incomplete number");
            return false;
        }

        if (Peek() == '0')
        {
            Advance();
        }
        else if (Peek() >= '1' && Peek() <= '9')
        {
            while (!Eof() && Peek() >= '0' && Peek() <= '9')
                Advance();
        }
        else
        {
            SetError("invalid number");
            return false;
        }

        if (!Eof() && Peek() == '.')
        {
            isFloat = true;
            Advance();
            if (Eof() || Peek() < '0' || Peek() > '9')
            {
                SetError("expected digit after decimal point");
                return false;
            }
            while (!Eof() && Peek() >= '0' && Peek() <= '9')
                Advance();
        }

        if (!Eof() && (Peek() == 'e' || Peek() == 'E'))
        {
            isFloat = true;
            Advance();
            if (!Eof() && (Peek() == '+' || Peek() == '-'))
                Advance();
            if (Eof() || Peek() < '0' || Peek() > '9')
            {
                SetError("expected digit in exponent");
                return false;
            }
            while (!Eof() && Peek() >= '0' && Peek() <= '9')
                Advance();
        }

        const char *begin = src_.data() + start;
        const char *end = src_.data() + pos_;

        if (!isFloat)
        {
            int64_t iv = 0;
            auto res = std::from_chars(begin, end, iv);
            if (res.ec == std::errc() && res.ptr == end)
            {
                out = FFJson(iv);
                return true;
            }
        }

        double dv = 0.0;
        auto res = std::from_chars(begin, end, dv);
        if (res.ec != std::errc() || res.ptr != end || !std::isfinite(dv))
        {
            SetError("number out of range");
            return false;
        }
        out = FFJson(dv);
        return true;
    }

    bool ParseArray(FFJson &out, int depth)
    {
        Advance(); // '['
        out = FFJson::Array();
        SkipWhitespace();
        if (!Eof() && Peek() == ']')
        {
            Advance();
            return true;
        }
        while (true)
        {
            FFJson elem;
            if (!ParseValue(elem, depth))
                return false;
            out.Push(std::move(elem));
            SkipWhitespace();
            if (Eof())
            {
                SetError("unterminated array");
                return false;
            }
            char c = Peek();
            if (c == ']')
            {
                Advance();
                return true;
            }
            if (c != ',')
            {
                SetError("expected ',' or ']' in array");
                return false;
            }
            Advance();
        }
    }

    bool ParseObject(FFJson &out, int depth)
    {
        Advance(); // '{'
        out = FFJson::Object();
        SkipWhitespace();
        if (!Eof() && Peek() == '}')
        {
            Advance();
            return true;
        }
        while (true)
        {
            SkipWhitespace();
            if (Eof() || Peek() != '"')
            {
                SetError("expected string key in object");
                return false;
            }
            std::string key;
            if (!ParseString(key))
                return false;
            SkipWhitespace();
            if (Eof() || Advance() != ':')
            {
                SetError("expected ':' after object key");
                return false;
            }
            FFJson val;
            if (!ParseValue(val, depth))
                return false;
            out.Set(key, std::move(val));
            SkipWhitespace();
            if (Eof())
            {
                SetError("unterminated object");
                return false;
            }
            char c = Peek();
            if (c == '}')
            {
                Advance();
                return true;
            }
            if (c != ',')
            {
                SetError("expected ',' or '}' in object");
                return false;
            }
            Advance();
        }
    }
};

void AppendEscapedString(std::string &out, const std::string &s)
{
    out.push_back('"');
    for (unsigned char c : s)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            }
            else
            {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
}

bool IsCompactPrimitiveArray(const FFJson &arr)
{
    const auto &elems = arr.AsArray();
    if (elems.empty() || elems.size() > 32)
        return false;
    for (const auto &e : elems)
    {
        if (e.IsArray() || e.IsObject() || e.IsString())
            return false;
    }
    return true;
}

void AppendIndent(std::string &out, int spaces)
{
    if (spaces > 0)
        out.append(static_cast<size_t>(spaces), ' ');
}

void DumpValue(const FFJson &v, std::string &out, int indent, int level,
               bool isFloat32Hint)
{
    (void)isFloat32Hint;
    switch (v.GetType())
    {
    case FFJson::Type::Null:
        out += "null";
        break;
    case FFJson::Type::Bool:
        out += v.AsBool() ? "true" : "false";
        break;
    case FFJson::Type::Int:
        out += std::to_string(v.AsInt64());
        break;
    case FFJson::Type::Double:
    {
        double dv = v.AsDouble();
        if (!std::isfinite(dv))
        {
            out += "null";
        }
        else
        {
            char buf[64];
            if (dv == 0.0)
            {
                out += "0";
            }
            else
            {
                auto res = std::to_chars(buf, buf + sizeof(buf), dv);
                if (res.ec == std::errc())
                    out.append(buf, res.ptr);
                else
                {
                    std::snprintf(buf, sizeof(buf), "%.9g", dv);
                    out += buf;
                }
            }
        }
        break;
    }
    case FFJson::Type::String:
        AppendEscapedString(out, v.AsString());
        break;
    case FFJson::Type::Array:
    {
        const auto &elems = v.AsArray();
        if (elems.empty())
        {
            out += "[]";
            break;
        }
        if (indent <= 0 || IsCompactPrimitiveArray(v))
        {
            out.push_back('[');
            for (size_t i = 0; i < elems.size(); ++i)
            {
                if (i > 0)
                    out += (indent > 0 ? ", " : ",");
                DumpValue(elems[i], out, indent, level + 1, false);
            }
            out.push_back(']');
            break;
        }
        out += "[\n";
        for (size_t i = 0; i < elems.size(); ++i)
        {
            AppendIndent(out, (level + 1) * indent);
            DumpValue(elems[i], out, indent, level + 1, false);
            if (i + 1 < elems.size())
                out.push_back(',');
            out.push_back('\n');
        }
        AppendIndent(out, level * indent);
        out.push_back(']');
        break;
    }
    case FFJson::Type::Object:
    {
        const auto &members = v.AsObject();
        if (members.empty())
        {
            out += "{}";
            break;
        }
        if (indent <= 0)
        {
            out.push_back('{');
            for (size_t i = 0; i < members.size(); ++i)
            {
                if (i > 0)
                    out.push_back(',');
                AppendEscapedString(out, members[i].first);
                out.push_back(':');
                DumpValue(members[i].second, out, indent, level + 1, false);
            }
            out.push_back('}');
            break;
        }
        out += "{\n";
        for (size_t i = 0; i < members.size(); ++i)
        {
            AppendIndent(out, (level + 1) * indent);
            AppendEscapedString(out, members[i].first);
            out += ": ";
            DumpValue(members[i].second, out, indent, level + 1, false);
            if (i + 1 < members.size())
                out.push_back(',');
            out.push_back('\n');
        }
        AppendIndent(out, level * indent);
        out.push_back('}');
        break;
    }
    }
}

} // namespace

FFJson FFJson::Array()
{
    FFJson v;
    v.type_ = Type::Array;
    return v;
}

FFJson FFJson::Object()
{
    FFJson v;
    v.type_ = Type::Object;
    return v;
}

bool FFJson::AsBool(bool defVal) const
{
    if (type_ == Type::Bool)
        return boolVal_;
    if (type_ == Type::Int)
        return intVal_ != 0;
    return defVal;
}

int FFJson::AsInt(int defVal) const
{
    if (type_ == Type::Int)
        return static_cast<int>(intVal_);
    if (type_ == Type::Double)
        return static_cast<int>(doubleVal_);
    if (type_ == Type::Bool)
        return boolVal_ ? 1 : 0;
    return defVal;
}

int64_t FFJson::AsInt64(int64_t defVal) const
{
    if (type_ == Type::Int)
        return intVal_;
    if (type_ == Type::Double)
        return static_cast<int64_t>(doubleVal_);
    if (type_ == Type::Bool)
        return boolVal_ ? 1 : 0;
    return defVal;
}

float FFJson::AsFloat(float defVal) const
{
    if (type_ == Type::Double)
        return static_cast<float>(doubleVal_);
    if (type_ == Type::Int)
        return static_cast<float>(intVal_);
    return defVal;
}

double FFJson::AsDouble(double defVal) const
{
    if (type_ == Type::Double)
        return doubleVal_;
    if (type_ == Type::Int)
        return static_cast<double>(intVal_);
    return defVal;
}

const std::string &FFJson::AsString() const
{
    return type_ == Type::String ? strVal_ : kEmptyString;
}

std::string FFJson::AsString(const char *defVal) const
{
    if (type_ == Type::String)
        return strVal_;
    return defVal ? std::string(defVal) : std::string();
}

size_t FFJson::Size() const
{
    if (type_ == Type::Array)
        return arrVal_.size();
    if (type_ == Type::Object)
        return objVal_.size();
    return 0;
}

void FFJson::Push(FFJson val)
{
    if (type_ != Type::Array)
    {
        type_ = Type::Array;
        arrVal_.clear();
        objVal_.clear();
        strVal_.clear();
    }
    arrVal_.push_back(std::move(val));
}

const FFJson *FFJson::At(size_t idx) const
{
    if (type_ != Type::Array || idx >= arrVal_.size())
        return nullptr;
    return &arrVal_[idx];
}

FFJson *FFJson::At(size_t idx)
{
    if (type_ != Type::Array || idx >= arrVal_.size())
        return nullptr;
    return &arrVal_[idx];
}

void FFJson::Set(const std::string &key, FFJson val)
{
    if (type_ != Type::Object)
    {
        type_ = Type::Object;
        arrVal_.clear();
        objVal_.clear();
        strVal_.clear();
    }
    for (auto &kv : objVal_)
    {
        if (kv.first == key)
        {
            kv.second = std::move(val);
            return;
        }
    }
    objVal_.emplace_back(key, std::move(val));
}

const FFJson *FFJson::Find(const char *key) const
{
    if (type_ != Type::Object || !key)
        return nullptr;
    for (const auto &kv : objVal_)
    {
        if (kv.first == key)
            return &kv.second;
    }
    return nullptr;
}

FFJson *FFJson::Find(const char *key)
{
    if (type_ != Type::Object || !key)
        return nullptr;
    for (auto &kv : objVal_)
    {
        if (kv.first == key)
            return &kv.second;
    }
    return nullptr;
}

const FFJson *FFJson::FindIgnoreCase(const char *key) const
{
    if (type_ != Type::Object || !key)
        return nullptr;
    for (const auto &kv : objVal_)
    {
        if (EqualsIgnoreCase(kv.first, key))
            return &kv.second;
    }
    return nullptr;
}

FFJson *FFJson::FindIgnoreCase(const char *key)
{
    if (type_ != Type::Object || !key)
        return nullptr;
    for (auto &kv : objVal_)
    {
        if (EqualsIgnoreCase(kv.first, key))
            return &kv.second;
    }
    return nullptr;
}

bool FFJson::Parse(const std::string &text, FFJson &out, std::string *errMsg)
{
    Parser p(text);
    return p.ParseRoot(out, errMsg);
}

std::string FFJson::Dump(int indent) const
{
    std::string out;
    out.reserve(256);
    if (type_ == Type::Double && isFloat32_)
    {
        float fv = static_cast<float>(doubleVal_);
        if (!std::isfinite(fv))
            return "null";
        if (fv == 0.0f)
            return "0";
        char buf[64];
        auto res = std::to_chars(buf, buf + sizeof(buf), fv);
        if (res.ec == std::errc())
            return std::string(buf, res.ptr);
    }
    // Use an internal recursive dumper that honors isFloat32_ for nested floats.
    struct Dumper
    {
        static void Write(const FFJson &v, std::string &dst, int ind, int lvl)
        {
            if (v.type_ == Type::Double && v.isFloat32_)
            {
                float fv = static_cast<float>(v.doubleVal_);
                if (!std::isfinite(fv))
                {
                    dst += "null";
                    return;
                }
                if (fv == 0.0f)
                {
                    dst += "0";
                    return;
                }
                char buf[64];
                auto res = std::to_chars(buf, buf + sizeof(buf), fv);
                if (res.ec == std::errc())
                {
                    dst.append(buf, res.ptr);
                    return;
                }
            }
            if (v.type_ == Type::Array)
            {
                const auto &elems = v.arrVal_;
                if (elems.empty())
                {
                    dst += "[]";
                    return;
                }
                if (ind <= 0 || IsCompactPrimitiveArray(v))
                {
                    dst.push_back('[');
                    for (size_t i = 0; i < elems.size(); ++i)
                    {
                        if (i > 0)
                            dst += (ind > 0 ? ", " : ",");
                        Write(elems[i], dst, ind, lvl + 1);
                    }
                    dst.push_back(']');
                    return;
                }
                dst += "[\n";
                for (size_t i = 0; i < elems.size(); ++i)
                {
                    AppendIndent(dst, (lvl + 1) * ind);
                    Write(elems[i], dst, ind, lvl + 1);
                    if (i + 1 < elems.size())
                        dst.push_back(',');
                    dst.push_back('\n');
                }
                AppendIndent(dst, lvl * ind);
                dst.push_back(']');
                return;
            }
            if (v.type_ == Type::Object)
            {
                const auto &members = v.objVal_;
                if (members.empty())
                {
                    dst += "{}";
                    return;
                }
                if (ind <= 0)
                {
                    dst.push_back('{');
                    for (size_t i = 0; i < members.size(); ++i)
                    {
                        if (i > 0)
                            dst.push_back(',');
                        AppendEscapedString(dst, members[i].first);
                        dst.push_back(':');
                        Write(members[i].second, dst, ind, lvl + 1);
                    }
                    dst.push_back('}');
                    return;
                }
                dst += "{\n";
                for (size_t i = 0; i < members.size(); ++i)
                {
                    AppendIndent(dst, (lvl + 1) * ind);
                    AppendEscapedString(dst, members[i].first);
                    dst += ": ";
                    Write(members[i].second, dst, ind, lvl + 1);
                    if (i + 1 < members.size())
                        dst.push_back(',');
                    dst.push_back('\n');
                }
                AppendIndent(dst, lvl * ind);
                dst.push_back('}');
                return;
            }
            DumpValue(v, dst, ind, lvl, false);
        }
    };
    Dumper::Write(*this, out, indent, 0);
    return out;
}

bool FFJson::operator==(const FFJson &other) const
{
    if (type_ != other.type_)
    {
        if (IsNumber() && other.IsNumber())
            return AsDouble() == other.AsDouble();
        return false;
    }
    switch (type_)
    {
    case Type::Null: return true;
    case Type::Bool: return boolVal_ == other.boolVal_;
    case Type::Int: return intVal_ == other.intVal_;
    case Type::Double: return doubleVal_ == other.doubleVal_;
    case Type::String: return strVal_ == other.strVal_;
    case Type::Array: return arrVal_ == other.arrVal_;
    case Type::Object: return objVal_ == other.objVal_;
    }
    return false;
}

bool FFJsonLoadFile(const char *path, FFJson &out, std::string *errMsg)
{
    if (!path || !path[0])
    {
        if (errMsg)
            *errMsg = "empty file path";
        return false;
    }
    FILE *fp = std::fopen(path, "rb");
    if (!fp)
    {
        if (errMsg)
            *errMsg = std::string("failed to open file: ") + path;
        return false;
    }
    std::string text;
    if (std::fseek(fp, 0, SEEK_END) == 0)
    {
        long sz = std::ftell(fp);
        if (sz > 0)
            text.reserve(static_cast<size_t>(sz));
        std::fseek(fp, 0, SEEK_SET);
    }
    char chunk[4096];
    size_t n = 0;
    while ((n = std::fread(chunk, 1, sizeof(chunk), fp)) > 0)
        text.append(chunk, n);
    std::fclose(fp);

    return FFJson::Parse(text, out, errMsg);
}

bool FFJsonSaveFile(const char *path, const FFJson &val, int indent,
                    std::string *errMsg)
{
    if (!path || !path[0])
    {
        if (errMsg)
            *errMsg = "empty file path";
        return false;
    }

    std::error_code ec;
    std::filesystem::path fsPath(path);
    if (!g_bForceExportJson && std::filesystem::exists(fsPath, ec))
        return false;
    if (fsPath.has_parent_path())
        std::filesystem::create_directories(fsPath.parent_path(), ec);

    FILE *fp = std::fopen(path, "wb");
    if (!fp)
    {
        if (errMsg)
            *errMsg = std::string("failed to open file for write: ") + path;
        return false;
    }
    std::string dumped = val.Dump(indent);
    dumped.push_back('\n');
    size_t written = std::fwrite(dumped.data(), 1, dumped.size(), fp);
    std::fclose(fp);

    if (written != dumped.size())
    {
        if (errMsg)
            *errMsg = std::string("short write to file: ") + path;
        return false;
    }
    return true;
}

bool FFJsonLoadFilePtr(void *filePtr, FFJson &out, std::string *errMsg)
{
    FILE *fp = static_cast<FILE *>(filePtr);
    if (!fp)
    {
        if (errMsg)
            *errMsg = "null file pointer";
        return false;
    }
    std::string text;
    char chunk[4096];
    size_t n = 0;
    while ((n = std::fread(chunk, 1, sizeof(chunk), fp)) > 0)
        text.append(chunk, n);
    return FFJson::Parse(text, out, errMsg);
}

bool FFJsonSaveFilePtr(void *filePtr, const FFJson &val, int indent,
                       std::string *errMsg)
{
    FILE *fp = static_cast<FILE *>(filePtr);
    if (!fp)
    {
        if (errMsg)
            *errMsg = "null file pointer";
        return false;
    }
    std::string dumped = val.Dump(indent);
    dumped.push_back('\n');
    size_t written = std::fwrite(dumped.data(), 1, dumped.size(), fp);
    if (written != dumped.size())
    {
        if (errMsg)
            *errMsg = "short write to file stream";
        return false;
    }
    return true;
}

#ifndef FFJSON_STANDALONE
bool FFJsonLoadSimFile(const char *relPath, FFJson &out, std::string *errMsg)
{
    if (!relPath || !relPath[0])
    {
        if (errMsg)
            *errMsg = "empty relative path";
        return false;
    }

    if (std::filesystem::path(relPath).is_absolute())
        return FFJsonLoadFile(relPath, out, errMsg);

    char resolved[_MAX_PATH];
    int offset = 0, len = 0;
    if (F4FindFile(const_cast<char *>(relPath), resolved, _MAX_PATH, &offset,
                   &len) == NULL)
    {
        // Also check directly under FalconDataDirectory in case the .json
        // was generated or added after files.dir was built.
        if (FalconDataDirectory[0])
        {
            std::snprintf(resolved, sizeof(resolved), "%s/%s",
                          FalconDataDirectory, relPath);
        }
        else
        {
            std::snprintf(resolved, sizeof(resolved), "%s", relPath);
        }
    }

    FILE *fp = ResFOpen(resolved, "rb");
    if (!fp)
    {
        // Try direct filesystem open if ResFOpen didn't find an unindexed .json
        if (FFJsonLoadFile(resolved, out, errMsg))
            return true;
        if (FalconDataDirectory[0])
        {
            char directPath[_MAX_PATH];
            std::snprintf(directPath, sizeof(directPath), "%s/%s",
                          FalconDataDirectory, relPath);
            if (std::strcmp(directPath, resolved) != 0)
                return FFJsonLoadFile(directPath, out, errMsg);
        }
        return false;
    }

    std::string text;
    char chunk[4096];
    size_t n = 0;
    while ((n = ResFRead(chunk, 1, sizeof(chunk), fp)) > 0)
        text.append(chunk, n);
    ResFClose(fp);

    return FFJson::Parse(text, out, errMsg);
}

bool FFJsonSaveSimFile(const char *relPath, const FFJson &val, int indent,
                       std::string *errMsg)
{
    if (!relPath || !relPath[0])
    {
        if (errMsg)
            *errMsg = "empty relative path";
        return false;
    }

    if (std::filesystem::path(relPath).is_absolute())
        return FFJsonSaveFile(relPath, val, indent, errMsg);

    char fullPath[_MAX_PATH];
    if (FalconDataDirectory[0])
    {
        std::snprintf(fullPath, sizeof(fullPath), "%s/%s", FalconDataDirectory,
                      relPath);
    }
    else
    {
        std::snprintf(fullPath, sizeof(fullPath), "%s", relPath);
    }
    return FFJsonSaveFile(fullPath, val, indent, errMsg);
}
#endif // !FFJSON_STANDALONE
