#pragma once
// Minimal but *correct* JSON implementation (RFC 8259): recursive-descent parser
// plus a serializer. Strings are UTF-8 std::string; objects preserve insertion order.
// Platform independent — unit tested in tests/test_json.cpp.

#include <string>
#include <utility>
#include <vector>

namespace NativeDock::Json {

enum class Type { Null, Bool, Number, String, Array, Object };

class Value {
public:
    using Array  = std::vector<Value>;
    using Object = std::vector<std::pair<std::string, Value>>;
    using size_type = Object::size_type;

    Value() = default;

    static Value MakeBool(bool b)              { Value v; v.m_type = Type::Bool;   v.m_bool = b; return v; }
    static Value MakeNumber(double d)          { Value v; v.m_type = Type::Number; v.m_num = d;  return v; }
    static Value MakeString(std::string s)     { Value v; v.m_type = Type::String; v.m_str = std::move(s); return v; }
    static Value MakeArray()                   { Value v; v.m_type = Type::Array;  return v; }
    static Value MakeObject()                  { Value v; v.m_type = Type::Object; return v; }

    Type  GetType() const { return m_type; }
    bool  IsNull()   const { return m_type == Type::Null; }
    bool  IsBool()   const { return m_type == Type::Bool; }
    bool  IsNumber() const { return m_type == Type::Number; }
    bool  IsString() const { return m_type == Type::String; }
    bool  IsArray()  const { return m_type == Type::Array; }
    bool  IsObject() const { return m_type == Type::Object; }

    // Conversions with defaults — never throw, never UB.
    bool               AsBool(bool def = false) const        { return IsBool() ? m_bool : def; }
    double             AsNumber(double def = 0.0) const      { return IsNumber() ? m_num : def; }
    int                AsInt(int def = 0) const;
    float              AsFloat(float def = 0.0f) const       { return static_cast<float>(AsNumber(def)); }
    const std::string& AsString() const                      { return m_str; }
    std::string        AsString(const std::string& def) const { return IsString() ? m_str : def; }

    // Object access — missing keys yield a shared Null value.
    const Value& operator[](const std::string& key) const;
    bool Has(const std::string& key) const;
    void Set(const std::string& key, Value v);  // converts *this into an object if needed

    // Array access
    const Value& At(size_type index) const;
    size_type    Size() const                   { return IsArray() ? m_arr.size() : (IsObject() ? m_obj.size() : 0); }
    void Push(Value v);                         // converts *this into an array if needed
    void Reserve(size_type n)                   { if (IsArray()) m_arr.reserve(n); }

    const Array&  AsArray() const  { return m_arr; }
    const Object& AsObject() const { return m_obj; }

    // Serialization. indentSpaces <= 0 produces compact output.
    std::string Dump(int indentSpaces = 2) const;

private:
    Type        m_type = Type::Null;
    bool        m_bool = false;
    double      m_num  = 0.0;
    std::string m_str;
    Array       m_arr;
    Object      m_obj;

    static const Value& NullRef();
    void DumpTo(std::string& out, int indent, int depth) const;
};

// Parses `text`. Returns false and fills `error` on failure (out is untouched).
bool Parse(const std::string& text, Value& out, std::string& error);

// Escape a UTF-8 string for embedding in JSON (adds the surrounding quotes).
std::string Quote(const std::string& s);

} // namespace NativeDock::Json
