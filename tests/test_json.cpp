// Unit tests for the platform-independent JSON parser/serializer.
// Build & run on any host:  g++ -std=c++17 -Isrc tests/test_json.cpp src/util/Json.cpp -o test_json && ./test_json
#include "util/Json.h"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace NativeDock;

static int g_failed = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failed; } } while (0)

static void TestScalars() {
    Json::Value v; std::string err;
    CHECK(Json::Parse("true", v, err) && v.IsBool() && v.AsBool());
    CHECK(Json::Parse("  -12.5e1 ", v, err) && v.IsNumber() && v.AsNumber() == -125.0);
    CHECK(Json::Parse("null", v, err) && v.IsNull());
    CHECK(Json::Parse("\"hi\"", v, err) && v.IsString() && v.AsString() == "hi");
    CHECK(Json::Parse("", v, err) == false);
    CHECK(Json::Parse("1 2", v, err) == false && err.find("trailing") != std::string::npos);
}

static void TestStrings() {
    Json::Value v; std::string err;
    // Escapes incl. a backslash and a surrogate pair (U+1F600).
    CHECK(Json::Parse("\"a\\\\b\\\"c\\n\\u00e9\\ud83d\\ude00\"", v, err));
    CHECK(v.AsString() == "a\\b\"c\n\xC3\xA9\xF0\x9F\x98\x80");
    // Round trip
    const std::string dumped = v.Dump(0);
    Json::Value v2;
    CHECK(Json::Parse(dumped, v2, err) && v2.AsString() == v.AsString());
    // Unterminated string fails with an offset > 0
    CHECK(Json::Parse("\"abc", v, err) == false);
    const size_t off = err.find("offset ");
    CHECK(off != std::string::npos && std::atoi(err.c_str() + off + 7) > 0);
    // Windows-style paths with escaped backslashes
    CHECK(Json::Parse("\"C:\\\\Program Files\\\\x.exe\"", v, err) && v.AsString() == "C:\\Program Files\\x.exe");
}

static void TestContainers() {
    Json::Value v; std::string err;
    const char* text = R"( {"a": [1, 2, {"b": false}], "c": "x", "empty": {} } )";
    CHECK(Json::Parse(text, v, err) && v.IsObject());
    CHECK(v["a"].IsArray() && v["a"].Size() == 3);
    CHECK(v["a"].At(1).AsInt() == 2);
    CHECK(v["a"].At(2)["b"].IsBool() && !v["a"].At(2)["b"].AsBool(true));
    CHECK(v["missing"].IsNull());
    CHECK(v["missing"].AsInt(42) == 42);
    CHECK(v["c"].AsString("") == "x");
    CHECK(v.Has("empty") && v["empty"].IsObject() && v["empty"].Size() == 0);

    // Build + dump
    Json::Value root = Json::Value::MakeObject();
    root.Set("n", Json::Value::MakeNumber(3.5));
    Json::Value arr = Json::Value::MakeArray();
    arr.Push(Json::Value::MakeString("s"));
    arr.Push(Json::Value::MakeBool(true));
    root.Set("arr", std::move(arr));
    const std::string out = root.Dump(0);
    Json::Value back;
    CHECK(Json::Parse(out, back, err) && back["n"].AsNumber() == 3.5 && back["arr"].Size() == 2);

    // Malformed containers
    CHECK(Json::Parse("[1, 2", v, err) == false);
    CHECK(Json::Parse("{\"a\":}", v, err) == false);
    CHECK(Json::Parse("[1,,2]", v, err) == false);
    CHECK(Json::Parse("{\"a\":1,}", v, err) == false);
}

int main() {
    TestScalars();
    TestStrings();
    TestContainers();
    if (g_failed) { std::fprintf(stderr, "%d check(s) failed\n", g_failed); return 1; }
    std::puts("test_json: all checks passed");
    return 0;
}
