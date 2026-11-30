#include "common/WinCompat.h"
#include "window/DockDropTarget.h"
#include "window/DockWindow.h"
#include "util/Logger.h"

#include <shellapi.h>
#include <string>
#include <utility>
#include <vector>

namespace NativeDock {

namespace {

bool HasFiles(IDataObject* data) {
    if (!data) return false;
    FORMATETC fmt{};
    fmt.cfFormat = CF_HDROP;
    fmt.ptd = nullptr;
    fmt.dwAspect = DVASPECT_CONTENT;
    fmt.lindex = -1;
    fmt.tymed = TYMED_HGLOBAL;
    return data->QueryGetData(&fmt) == S_OK;
}

std::vector<std::wstring> ExtractFiles(IDataObject* data) {
    std::vector<std::wstring> files;
    if (!data) return files;
    FORMATETC fmt{};
    fmt.cfFormat = CF_HDROP;
    fmt.ptd = nullptr;
    fmt.dwAspect = DVASPECT_CONTENT;
    fmt.lindex = -1;
    fmt.tymed = TYMED_HGLOBAL;

    STGMEDIUM med{};
    if (FAILED(data->GetData(&fmt, &med)) || !med.hGlobal) return files;

    HDROP drop = static_cast<HDROP>(GlobalLock(med.hGlobal));
    if (drop) {
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            const UINT len = DragQueryFileW(drop, i, nullptr, 0);
            if (len == 0) continue;
            std::wstring path(len, L'\0');
            DragQueryFileW(drop, i, path.data(), len + 1);
            files.push_back(std::move(path));
        }
        GlobalUnlock(med.hGlobal);
    }
    ReleaseStgMedium(&med);
    return files;
}

} // namespace

HRESULT STDMETHODCALLTYPE DockDropTarget::DragEnter(IDataObject* pDataObj, DWORD, POINTL pt, DWORD* pdwEffect) {
    if (!pdwEffect) return E_POINTER;
    m_hasFiles = HasFiles(pDataObj);
    if (!m_hasFiles) {
        *pdwEffect = DROPEFFECT_NONE;
        return S_OK;
    }
    POINT p{ pt.x, pt.y };
    m_owner.OnOleDragEnter(p);
    *pdwEffect = DROPEFFECT_COPY;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE DockDropTarget::DragOver(DWORD, POINTL pt, DWORD* pdwEffect) {
    if (!pdwEffect) return E_POINTER;
    if (!m_hasFiles) {
        *pdwEffect = DROPEFFECT_NONE;
        return S_OK;
    }
    POINT p{ pt.x, pt.y };
    const bool overApp = m_owner.OnOleDragOver(p);
    *pdwEffect = overApp ? DROPEFFECT_LINK : DROPEFFECT_COPY;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE DockDropTarget::DragLeave() {
    if (m_hasFiles) m_owner.OnOleDragLeave();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE DockDropTarget::Drop(IDataObject* pDataObj, DWORD, POINTL pt, DWORD* pdwEffect) {
    if (!pdwEffect) return E_POINTER;
    if (!m_hasFiles) {
        *pdwEffect = DROPEFFECT_NONE;
        return S_OK;
    }
    POINT p{ pt.x, pt.y };
    const bool overApp = m_owner.OnOleDragOver(p);
    const std::vector<std::wstring> files = ExtractFiles(pDataObj);
    m_owner.OnOleDrop(p, files, overApp);
    *pdwEffect = overApp ? DROPEFFECT_LINK : DROPEFFECT_COPY;
    return S_OK;
}

} // namespace NativeDock
