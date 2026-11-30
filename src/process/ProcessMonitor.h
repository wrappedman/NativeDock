#pragma once

#include <string>
#include <unordered_set>

namespace NativeDock {

class ProcessMonitor {
public:
    void Refresh();
    bool IsTargetRunning(const std::wstring& targetPath) const;

private:
    std::unordered_set<std::wstring> m_runningExeNames;
};

} // namespace NativeDock
