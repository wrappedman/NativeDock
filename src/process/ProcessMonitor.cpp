#include "ProcessMonitor.h"

#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cwctype>

namespace NativeDock {

namespace {

std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return s;
}

std::wstring ExtractFileName(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return ToLower((slash == std::wstring::npos) ? path : path.substr(slash + 1));
}

} // namespace

void ProcessMonitor::Refresh() {
    m_runningExeNames.clear();

    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(PROCESSENTRY32W);

    if (Process32FirstW(snapshot, &pe)) {
        do {
            m_runningExeNames.insert(ToLower(pe.szExeFile));
        } while (Process32NextW(snapshot, &pe));
    }

    CloseHandle(snapshot);
}

bool ProcessMonitor::IsTargetRunning(const std::wstring& targetPath) const {
    if (targetPath.empty()) return false;
    std::wstring exeName = ExtractFileName(targetPath);
    return m_runningExeNames.find(exeName) != m_runningExeNames.end();
}

} // namespace NativeDock
