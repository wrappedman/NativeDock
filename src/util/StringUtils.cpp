#include "common/WinCompat.h"
#include "util/StringUtils.h"

#include <shlobj.h>
#include <algorithm>
#include <iterator>
#include <cstdarg>
#include <cstdio>
#include <cwctype>

namespace NativeDock {

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return s;
}

bool IEquals(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

bool IStartsWith(const std::wstring& s, const std::wstring& prefix) {
    if (s.size() < prefix.size()) return false;
    return _wcsnicmp(s.c_str(), prefix.c_str(), prefix.size()) == 0;
}

bool IEndsWith(const std::wstring& s, const std::wstring& suffix) {
    if (s.size() < suffix.size()) return false;
    return _wcsicmp(s.c_str() + (s.size() - suffix.size()), suffix.c_str()) == 0;
}

std::wstring NormalizePath(const std::wstring& path) {
    std::wstring p = path;
    std::replace(p.begin(), p.end(), L'/', L'\\');
    while (p.size() > 3 && p.back() == L'\\') p.pop_back();  // keep "C:\"
    return p;
}

std::wstring GetFileName(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? path : path.substr(slash + 1);
}

std::wstring GetDirectory(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    if (slash == 2 && path[1] == L':') return path.substr(0, 3);  // "C:\"
    return path.substr(0, slash);
}

std::wstring GetFileNameWithoutExt(const std::wstring& path) {
    std::wstring file = GetFileName(path);
    size_t dot = file.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) file.resize(dot);
    return file;
}

std::wstring GetExtension(const std::wstring& path) {
    std::wstring file = GetFileName(path);
    size_t dot = file.find_last_of(L'.');
    if (dot == std::wstring::npos) return {};
    return ToLower(file.substr(dot));
}

std::wstring ExpandEnv(const std::wstring& s) {
    if (s.empty() || s.find(L'%') == std::wstring::npos) return s;
    wchar_t buf[1024];
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf, 1024);
    if (n == 0 || n > 1024) return s;
    return std::wstring(buf, n - 1);
}

std::wstring SystemDirectory() {
    wchar_t buf[MAX_PATH]{};
    UINT n = GetSystemDirectoryW(buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        std::wstring win = WindowsDirectory();
        return win.empty() ? L"C:\\Windows\\System32" : win + L"\\System32";
    }
    return std::wstring(buf, n);
}

std::wstring WindowsDirectory() {
    wchar_t buf[MAX_PATH]{};
    UINT n = GetWindowsDirectoryW(buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L"C:\\Windows";
    return std::wstring(buf, n);
}

std::filesystem::path ExecutableDirectory() {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (n == 0) return {};
    return std::filesystem::path(std::wstring(buf, n)).parent_path();
}

std::wstring QuoteArgument(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    if (arg.find_first_of(L" \t") == std::wstring::npos && arg.front() != L'"') return arg;
    std::wstring out = L"\"";
    for (wchar_t c : arg) {
        if (c == L'"') out += L"\\\"";
        out += c;
    }
    out += L'"';
    return out;
}

int MulDivInt(int value, int numerator, int denominator) {
    if (denominator == 0) return value;
    return static_cast<int>(static_cast<long long>(value) * numerator / denominator);
}

std::wstring Format(const wchar_t* fmt, ...) {
    wchar_t buf[2048];
    va_list args;
    va_start(args, fmt);
    int n = _vsnwprintf(buf, static_cast<size_t>(std::size(buf)), fmt, args);
    va_end(args);
    if (n <= 0) return {};
    return std::wstring(buf, static_cast<size_t>(n));
}

std::string FormatA(const char* fmt, ...) {
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (n <= 0) return {};
    return std::string(buf, static_cast<size_t>(n));
}

std::wstring Trim(const std::wstring& s) {
    size_t b = 0, e = s.size();
    auto isws = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; };
    while (b < e && isws(s[b])) ++b;
    while (e > b && isws(s[e - 1])) --e;
    return s.substr(b, e - b);
}

} // namespace NativeDock
