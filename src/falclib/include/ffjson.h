// FreeFalcon BSD 2-Clause License
// Zero-dependency RFC 8259 JSON DOM, parser, and pretty-printer for data files.
#ifndef FFJSON_H
#define FFJSON_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

class FFJson
{
public:
    enum class Type
    {
        Null,
        Bool,
        Int,
        Double,
        String,
        Array,
        Object
    };

    using ArrayType = std::vector<FFJson>;
    using ObjectType = std::vector<std::pair<std::string, FFJson>>;

    FFJson() : type_(Type::Null) {}
    FFJson(std::nullptr_t) : type_(Type::Null) {}
    FFJson(bool v) : type_(Type::Bool), boolVal_(v) {}
    FFJson(int v) : type_(Type::Int), intVal_(v) {}
    FFJson(long v) : type_(Type::Int), intVal_(v) {}
    FFJson(int64_t v) : type_(Type::Int), intVal_(v) {}
    FFJson(unsigned int v) : type_(Type::Int), intVal_(static_cast<int64_t>(v)) {}
    FFJson(float v) : type_(Type::Double), doubleVal_(static_cast<double>(v)), isFloat32_(true) {}
    FFJson(double v) : type_(Type::Double), doubleVal_(v), isFloat32_(false) {}
    FFJson(const char *s) : type_(Type::String), strVal_(s ? s : "") {}
    FFJson(std::string s) : type_(Type::String), strVal_(std::move(s)) {}

    static FFJson Array();
    static FFJson Object();

    Type GetType() const { return type_; }
    bool IsNull() const { return type_ == Type::Null; }
    bool IsBool() const { return type_ == Type::Bool; }
    bool IsInt() const { return type_ == Type::Int; }
    bool IsNumber() const { return type_ == Type::Int || type_ == Type::Double; }
    bool IsString() const { return type_ == Type::String; }
    bool IsArray() const { return type_ == Type::Array; }
    bool IsObject() const { return type_ == Type::Object; }

    bool AsBool(bool defVal = false) const;
    int AsInt(int defVal = 0) const;
    int64_t AsInt64(int64_t defVal = 0) const;
    float AsFloat(float defVal = 0.0f) const;
    double AsDouble(double defVal = 0.0) const;
    const std::string &AsString() const;
    std::string AsString(const char *defVal) const;

    const ArrayType &AsArray() const { return arrVal_; }
    ArrayType &AsArray() { return arrVal_; }
    const ObjectType &AsObject() const { return objVal_; }
    ObjectType &AsObject() { return objVal_; }

    size_t Size() const;
    bool Empty() const { return Size() == 0; }

    // Array operations
    void Push(FFJson val);
    const FFJson *At(size_t idx) const;
    FFJson *At(size_t idx);

    // Object operations (insertion-ordered; case-sensitive and case-insensitive lookup)
    void Set(const std::string &key, FFJson val);
    bool Has(const char *key) const { return Find(key) != nullptr; }
    const FFJson *Find(const char *key) const;
    FFJson *Find(const char *key);
    const FFJson *FindIgnoreCase(const char *key) const;
    FFJson *FindIgnoreCase(const char *key);

    // Parse RFC 8259 JSON text into `out`. Returns false and populates `errMsg` on error.
    static bool Parse(const std::string &text, FFJson &out,
                      std::string *errMsg = nullptr);

    // Serialize to JSON text. `indent > 0` pretty-prints (with compact numeric rows);
    // `indent <= 0` produces compact single-line JSON.
    std::string Dump(int indent = 2) const;

    bool operator==(const FFJson &other) const;
    bool operator!=(const FFJson &other) const { return !(*this == other); }

private:
    Type type_ = Type::Null;
    bool boolVal_ = false;
    bool isFloat32_ = false;
    int64_t intVal_ = 0;
    double doubleVal_ = 0.0;
    std::string strVal_;
    ArrayType arrVal_;
    ObjectType objVal_;
};

// Auto-generate missing .json files when falling back to legacy .dat/.lst/.fil
// files (default: true). Disable with -noexportjson; force overwrite with -exportjson.
extern bool g_bExportJson;
extern bool g_bForceExportJson;

// Direct filesystem load/save.
bool FFJsonLoadFile(const char *path, FFJson &out,
                    std::string *errMsg = nullptr);
bool FFJsonSaveFile(const char *path, const FFJson &val, int indent = 2,
                    std::string *errMsg = nullptr);
bool FFJsonLoadFilePtr(void *filePtr, FFJson &out,
                       std::string *errMsg = nullptr);
bool FFJsonSaveFilePtr(void *filePtr, const FFJson &val, int indent = 2,
                       std::string *errMsg = nullptr);

// FreeFalcon virtual filesystem load/save (F4FindFile / ResFOpen for load,
// FalconDataDirectory/<relPath> for save). Silent on missing file so callers
// can cleanly fall back to legacy .dat files.
bool FFJsonLoadSimFile(const char *relPath, FFJson &out,
                       std::string *errMsg = nullptr);
bool FFJsonSaveSimFile(const char *relPath, const FFJson &val, int indent = 2,
                       std::string *errMsg = nullptr);

#endif // FFJSON_H
