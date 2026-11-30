#include "util/Json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace NativeDock::Json {

namespace {

const Value& NullValue() {
    static const Value kNull;
    return kNull;
}

void DumpString(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b";  break;
        case '\f': out += "\\f";  break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    out += '"';
}

std::string FormatNumber(double d) {
    if (!std::isfinite(d)) return "0";
    if (d == std::floor(d) && std::fabs(d) < 1e15) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(d));
        return buf;
    }
    char buf[64];
    for (int prec = 15; prec <= 17; ++prec) {
        std::snprintf(buf, sizeof(buf), "%.*g", prec, d);
        if (std::strtod(buf, nullptr) == d) break;
    }
    return buf;
}

void AppendIndent(std::string& out, int indent, int depth) {
    out += '\n';
    out.append(static_cast<size_t>(indent * depth), ' ');
}

class Parser {
public:
    Parser(const std::string& text) : m_start(text.data()), m_p(text.data()), m_end(text.data() + text.size()) {}

    bool Parse(Value& out) {
        SkipWs();
        if (!ParseValue(out)) return false;
        SkipWs();
        if (m_p != m_end) return Fail("trailing characters after JSON value");
        return true;
    }

    const std::string& Error() const { return m_err; }

private:
    const char* m_start;
    const char* m_p;
    const char* m_end;
    std::string m_err;
    int m_depth = 0;

    bool Fail(const char* msg) {
        if (m_err.empty()) {
            m_err = msg;
            m_err += " (offset ";
            m_err += std::to_string(static_cast<long>(m_p - m_start));
            m_err += ")";
        }
        return false;
    }

    void SkipWs() {
        while (m_p < m_end && (*m_p == ' ' || *m_p == '\t' || *m_p == '\n' || *m_p == '\r')) ++m_p;
    }

    bool Consume(char c) {
        if (m_p < m_end && *m_p == c) { ++m_p; return true; }
        return false;
    }

    bool Literal(const char* lit) {
        size_t n = std::strlen(lit);
        if (static_cast<size_t>(m_end - m_p) < n) return false;
        if (std::memcmp(m_p, lit, n) != 0) return false;
        m_p += n;
        return true;
    }

    class DepthGuard {
    public:
        DepthGuard(Parser* p, bool& ok) : m_p(p) {
            if (++p->m_depth > 64) { ok = false; p->Fail("nesting too deep"); }
        }
        ~DepthGuard() { --m_p->m_depth; }
    private:
        Parser* m_p;
    };

    bool ParseValue(Value& out) {
        if (m_p >= m_end) return Fail("unexpected end of input");
        char c = *m_p;
        switch (c) {
        case '{': return ParseObject(out);
        case '[': return ParseArray(out);
        case '"': { std::string s; if (!ParseString(s)) return false; out = Value::MakeString(std::move(s)); return true; }
        case 't': if (Literal("true"))  { out = Value::MakeBool(true);  return true; } return Fail("invalid literal");
        case 'f': if (Literal("false")) { out = Value::MakeBool(false); return true; } return Fail("invalid literal");
        case 'n': if (Literal("null"))  { out = Value();                return true; } return Fail("invalid literal");
        default:
            if (c == '-' || (c >= '0' && c <= '9')) {
                double d;
                if (!ParseNumber(d)) return false;
                out = Value::MakeNumber(d);
                return true;
            }
            return Fail("unexpected character");
        }
    }

    bool ParseObject(Value& out) {
        bool ok = true;
        DepthGuard guard(this, ok);
        if (!ok) return false;
        ++m_p; // '{'
        out = Value::MakeObject();
        SkipWs();
        if (Consume('}')) return true;
        for (;;) {
            SkipWs();
            if (m_p >= m_end || *m_p != '"') return Fail("expected string key");
            std::string key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (!Consume(':')) return Fail("expected ':'");
            SkipWs();
            Value v;
            if (!ParseValue(v)) return false;
            out.Set(key, std::move(v));
            SkipWs();
            if (Consume(',')) continue;
            if (Consume('}')) return true;
            return Fail("expected ',' or '}'");
        }
    }

    bool ParseArray(Value& out) {
        bool ok = true;
        DepthGuard guard(this, ok);
        if (!ok) return false;
        ++m_p; // '['
        out = Value::MakeArray();
        SkipWs();
        if (Consume(']')) return true;
        for (;;) {
            SkipWs();
            Value v;
            if (!ParseValue(v)) return false;
            out.Push(std::move(v));
            SkipWs();
            if (Consume(',')) continue;
            if (Consume(']')) return true;
            return Fail("expected ',' or ']'");
        }
    }

    static void AppendUtf8(std::string& out, unsigned int cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    bool ParseHex4(unsigned int& v) {
        if (m_end - m_p < 4) return Fail("truncated \\u escape");
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = *m_p++;
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else return Fail("invalid hex digit in \\u escape");
        }
        return true;
    }

    bool ParseString(std::string& out) {
        ++m_p; // opening quote
        for (;;) {
            if (m_p >= m_end) return Fail("unterminated string");
            unsigned char c = static_cast<unsigned char>(*m_p++);
            if (c == '"') return true;
            if (c < 0x20) return Fail("control character in string");
            if (c != '\\') { out += static_cast<char>(c); continue; }
            if (m_p >= m_end) return Fail("unterminated escape");
            char e = *m_p++;
            switch (e) {
            case '"':  out += '"';  break;
            case '\\': out += '\\'; break;
            case '/': out += '/';  break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned int cp;
                if (!ParseHex4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    // high surrogate — require a following low surrogate
                    if (m_end - m_p < 6 || m_p[0] != '\\' || m_p[1] != 'u') return Fail("unpaired high surrogate");
                    m_p += 2;
                    unsigned int lo;
                    if (!ParseHex4(lo)) return false;
                    if (lo < 0xDC00 || lo > 0xDFFF) return Fail("invalid low surrogate");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return Fail("unpaired low surrogate");
                }
                AppendUtf8(out, cp);
                break;
            }
            default:
                return Fail("invalid escape sequence");
            }
        }
    }

    bool ParseNumber(double& out) {
        const char* start = m_p;
        if (Consume('-')) {}
        if (m_p < m_end && *m_p == '0') {
            ++m_p;
        } else if (m_p < m_end && *m_p >= '1' && *m_p <= '9') {
            while (m_p < m_end && *m_p >= '0' && *m_p <= '9') ++m_p;
        } else {
            return Fail("invalid number");
        }
        if (m_p < m_end && *m_p == '.') {
            ++m_p;
            if (m_p >= m_end || *m_p < '0' || *m_p > '9') return Fail("invalid fraction");
            while (m_p < m_end && *m_p >= '0' && *m_p <= '9') ++m_p;
        }
        if (m_p < m_end && (*m_p == 'e' || *m_p == 'E')) {
            ++m_p;
            if (m_p < m_end && (*m_p == '+' || *m_p == '-')) ++m_p;
            if (m_p >= m_end || *m_p < '0' || *m_p > '9') return Fail("invalid exponent");
            while (m_p < m_end && *m_p >= '0' && *m_p <= '9') ++m_p;
        }
        std::string num(start, static_cast<size_t>(m_p - start));
        out = std::strtod(num.c_str(), nullptr);
        if (!std::isfinite(out)) return Fail("number out of range");
        return true;
    }
};

} // namespace

int Value::AsInt(int def) const {
    if (!IsNumber()) return def;
    if (m_num >= 2147483647.0) return 2147483647;
    if (m_num <= -2147483648.0) return -2147483648;
    return static_cast<int>(m_num);
}

const Value& Value::NullRef() { return NullValue(); }

const Value& Value::operator[](const std::string& key) const {
    if (!IsObject()) return NullValue();
    for (const auto& kv : m_obj) {
        if (kv.first == key) return kv.second;
    }
    return NullValue();
}

bool Value::Has(const std::string& key) const {
    if (!IsObject()) return false;
    for (const auto& kv : m_obj) {
        if (kv.first == key) return true;
    }
    return false;
}

void Value::Set(const std::string& key, Value v) {
    if (!IsObject()) {
        m_type = Type::Object;
        m_arr.clear();
        m_str.clear();
    }
    for (auto& kv : m_obj) {
        if (kv.first == key) { kv.second = std::move(v); return; }
    }
    m_obj.emplace_back(key, std::move(v));
}

const Value& Value::At(size_type index) const {
    if (!IsArray() || index >= m_arr.size()) return NullValue();
    return m_arr[index];
}

void Value::Push(Value v) {
    if (!IsArray()) {
        m_type = Type::Array;
        m_obj.clear();
        m_str.clear();
    }
    m_arr.push_back(std::move(v));
}

void Value::DumpTo(std::string& out, int indent, int depth) const {
    switch (m_type) {
    case Type::Null:   out += "null"; return;
    case Type::Bool:   out += (m_bool ? "true" : "false"); return;
    case Type::Number: out += FormatNumber(m_num); return;
    case Type::String: DumpString(out, m_str); return;
    case Type::Array: {
        if (m_arr.empty()) { out += "[]"; return; }
        out += '[';
        for (size_t i = 0; i < m_arr.size(); ++i) {
            if (i) out += ',';
            if (indent > 0) AppendIndent(out, indent, depth + 1);
            m_arr[i].DumpTo(out, indent, depth + 1);
        }
        if (indent > 0) AppendIndent(out, indent, depth);
        out += ']';
        return;
    }
    case Type::Object: {
        if (m_obj.empty()) { out += "{}"; return; }
        out += '{';
        for (size_t i = 0; i < m_obj.size(); ++i) {
            if (i) out += ',';
            if (indent > 0) AppendIndent(out, indent, depth + 1);
            DumpString(out, m_obj[i].first);
            out += (indent > 0) ? ": " : ":";
            m_obj[i].second.DumpTo(out, indent, depth + 1);
        }
        if (indent > 0) AppendIndent(out, indent, depth);
        out += '}';
        return;
    }
    }
}

std::string Value::Dump(int indentSpaces) const {
    std::string out;
    DumpTo(out, indentSpaces, 0);
    out += '\n';
    return out;
}

std::string Quote(const std::string& s) {
    std::string out;
    DumpString(out, s);
    return out;
}

bool Parse(const std::string& text, Value& out, std::string& error) {
    Parser p(text);
    if (p.Parse(out)) return true;
    error = p.Error();
    return false;
}

} // namespace NativeDock::Json
