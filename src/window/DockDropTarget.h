#pragma once

#include "common/WinCompat.h"

#include <ole2.h>

namespace NativeDock {

class DockWindow;

// Accepts files / shortcuts dragged from Explorer onto the dock:
//   • over an app icon  → open the dropped files with that app
//   • anywhere else     → add them to the dock at the insertion point
class DockDropTarget : public IDropTarget {
public:
    explicit DockDropTarget(DockWindow& owner) : m_owner(owner) {}

    // IUnknown
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG r = --m_ref;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IDropTarget)) {
            *ppv = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    // IDropTarget
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* pDataObj, DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override;
    HRESULT STDMETHODCALLTYPE DragOver(DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override;
    HRESULT STDMETHODCALLTYPE DragLeave() override;
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* pDataObj, DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override;

private:
    DockWindow& m_owner;
    ULONG m_ref = 1;
    bool m_hasFiles = false;
};

} // namespace NativeDock
