#pragma once

#include <string>
#include <filesystem>

namespace NativeDock {

// --- Encoding -------------------------------------------------------------
std::string  WideToUtf8(const std::wstring& w);
std::wstring Utf8ToWide(const std::string& s);

// --- Case-insensitive helpers --------------------------------------------
std::wstring ToLower(std::wstring s);
bool IEquals(const std::wstring& a, const std::wstring& b);
bool IStartsWith(const std::wstring& s, const std::wstring& prefix);
bool IEndsWith(const std::wstring& s, const std::wstring& suffix);

// --- Path helpers ----------------------------------------------------------
std::wstring GetFileName(const std::wstring& path);            // "C:\a\b.txt" -> "b.txt"
std::wstring GetDirectory(const std::wstring& path);           // "C:\a\b.txt" -> "C:\a"
std::wstring GetFileNameWithoutExt(const std::wstring& path);  // "C:\a\b.txt" -> "b"
std::wstring GetExtension(const std::wstring& path);           // "C:\a\b.txt" -> ".txt" (lower-case)
std::wstring NormalizePath(const std::wstring& path);          // slashes -> backslashes, no trailing slash
std::wstring ExpandEnv(const std::wstring& s);   // expands %VAR% references
std::wstring SystemDirectory();                                // %SystemRoot%\System32
std::wstring WindowsDirectory();                               // %SystemRoot%
std::filesystem::path ExecutableDirectory();
std::wstring QuoteArgument(const std::wstring& arg);

// --- Misc ------------------------------------------------------------------
std::wstring Trim(const std::wstring& s);         // strips leading/trailing whitespace
int MulDivInt(int value, int numerator, int denominator);
std::wstring Format(const wchar_t* fmt, ...);
std::string FormatA(const char* fmt, ...);

} // namespace NativeDock
