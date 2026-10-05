#include "recycle_bin.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <shellapi.h>
#include <ShObjIdl.h>

#include <system_error>

namespace {
    // Releases a COM pointer at scope exit — keeps every early return leak-free
    template<typename T>
    struct ComPtr {
        T* p = nullptr;
        ~ComPtr() { if (p) p->Release(); }
        T** operator&() { return &p; }
        T*  operator->() const { return p; }
    };

    bool Fail(std::string* error, const std::string& what, const HRESULT hr) {
        if (error) *error = what + " (" + std::system_category().message(hr) + ")";
        return false;
    }
}

bool MoveToRecycleBin(const std::vector<std::filesystem::path>& paths, std::string* error) {
    if (paths.empty()) return true;

    // S_OK and S_FALSE (already initialised here) both need a matching
    // CoUninitialize; RPC_E_CHANGED_MODE means another apartment model is
    // already active on this thread — usable, but not ours to uninitialise
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) return Fail(error, "could not initialise COM", init);
    struct Uninit {
        bool active;
        ~Uninit() { if (active) CoUninitialize(); }
    } uninit{SUCCEEDED(init)};

    // Scoped so the COM objects are released before CoUninitialize
    {
        ComPtr<IFileOperation> operation;
        HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&operation));
        if (FAILED(hr)) return Fail(error, "could not create the shell file operation", hr);

        hr = operation->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI |
                                          FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE);
        if (FAILED(hr)) return Fail(error, "could not configure the shell file operation", hr);

        for (const std::filesystem::path& path : paths) {
            std::error_code      ec;
            std::filesystem::path absolute = std::filesystem::absolute(path, ec);
            if (ec) absolute = path;
            absolute.make_preferred(); // the shell wants backslashes

            ComPtr<IShellItem> item;
            hr = SHCreateItemFromParsingName(absolute.wstring().c_str(), nullptr, IID_PPV_ARGS(&item));
            if (FAILED(hr)) return Fail(error, "cannot find '" + path.generic_string() + "'", hr);

            hr = operation->DeleteItem(item.p, nullptr);
            if (FAILED(hr)) return Fail(error, "cannot queue '" + path.generic_string() + "'", hr);
        }

        hr = operation->PerformOperations();
        if (FAILED(hr)) return Fail(error, "the Recycle Bin operation failed", hr);

        BOOL aborted = FALSE;
        if (SUCCEEDED(operation->GetAnyOperationsAborted(&aborted)) && aborted) {
            if (error) *error = "the Recycle Bin operation was aborted (a file may be in use)";
            return false;
        }
    }
    return true;
}