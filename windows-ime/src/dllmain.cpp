#include <windows.h>
#include <msctf.h>
#include <wrl/client.h>

#include <atomic>
#include <cwchar>

#include "CandidateWindow.h"
#include "HazkeyTextService.h"

using Microsoft::WRL::ComPtr;

namespace {

constexpr LANGID kJapanese = 0x0411;

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved);

// Number of outstanding LockServer(TRUE) calls; the DLL must stay loaded
// while it is non-zero.
std::atomic<long> g_serverLockCount{0};

// Number of live HazkeyTextService instances.
std::atomic<long> g_liveTextServices{0};

class HazkeyClassFactory final : public IClassFactory {
public:
    static HazkeyClassFactory& instance() {
        static HazkeyClassFactory factory;
        return factory;
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override {
        return refCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    }
    STDMETHODIMP_(ULONG) Release() override {
        // The singleton is never destroyed; the count may reach zero between
        // uses, which is fine because DllGetClassObject hands out the same
        // static instance.
        return refCount_.fetch_sub(1, std::memory_order_relaxed) - 1;
    }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        auto* service = new hazkey_win::HazkeyTextService();
        HRESULT hr = service->QueryInterface(riid, ppv);
        service->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        if (lock) {
            g_serverLockCount.fetch_add(1, std::memory_order_relaxed);
        } else {
            g_serverLockCount.fetch_sub(1, std::memory_order_relaxed);
        }
        return S_OK;
    }

    // S_OK only when no client holds a factory/interface reference (beyond
    // the static instance itself), no text service instance is alive, and
    // the server is not locked.
    static bool canUnload() {
        return g_serverLockCount.load(std::memory_order_relaxed) <= 0 &&
               g_liveTextServices.load(std::memory_order_relaxed) <= 0 &&
               instance().refCount_.load(std::memory_order_relaxed) <= 1;
    }

private:
    std::atomic<ULONG> refCount_{1};
};

std::wstring moduleDirectory() {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&DllMain), &module);
    wchar_t path[MAX_PATH] = {};
    if (!module || GetModuleFileNameW(module, path, MAX_PATH) == 0) return {};
    std::wstring result(path);
    size_t slash = result.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring{} : result.substr(0, slash + 1);
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    switch (reason) {
        case DLL_PROCESS_ATTACH:
            DisableThreadLibraryCalls(module);
            break;
        case DLL_PROCESS_DETACH:
            hazkey_win::CandidateWindow::instance().destroy();
            break;
        default:
            break;
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (rclsid != hazkey_win::CLSID_HazkeyTextService) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    return HazkeyClassFactory::instance().QueryInterface(riid, ppv);
}

namespace hazkey_win {

void noteTextServiceInstance(int delta) {
    g_liveTextServices.fetch_add(delta, std::memory_order_relaxed);
}

}  // namespace hazkey_win

STDAPI DllCanUnloadNow() {
    return HazkeyClassFactory::canUnload() ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer() {
    ComPtr<ITfInputProcessorProfiles> profiles;
    HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles));
    if (FAILED(hr)) return hr;

    profiles->Register(hazkey_win::CLSID_HazkeyTextService);

    std::wstring icon = moduleDirectory() + L"hazkey.dll";
    const wchar_t description[] = L"Hazkey Japanese Input";
    profiles->AddLanguageProfile(hazkey_win::CLSID_HazkeyTextService, kJapanese,
                                 hazkey_win::GUID_HazkeyJapaneseProfile,
                                 description, static_cast<ULONG>(wcslen(description)),
                                 icon.c_str(), static_cast<ULONG>(icon.size()), 0);
    profiles->EnableLanguageProfile(hazkey_win::CLSID_HazkeyTextService, kJapanese,
                                    hazkey_win::GUID_HazkeyJapaneseProfile, TRUE);

    std::wstring serverPath = moduleDirectory() + L"hazkey-server.exe";
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Hazkey", 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(key, L"ServerPath", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(serverPath.c_str()),
                       static_cast<DWORD>((serverPath.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
    }

    return S_OK;
}

STDAPI DllUnregisterServer() {
    ComPtr<ITfInputProcessorProfiles> profiles;
    HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles));
    if (SUCCEEDED(hr)) {
        profiles->Unregister(hazkey_win::CLSID_HazkeyTextService);
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Hazkey");
    return S_OK;
}
