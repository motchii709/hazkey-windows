#pragma once

#include <windows.h>
#include <msctf.h>
#include <wrl/client.h>

#include <functional>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace hazkey_win {

EXTERN_C const GUID CLSID_HazkeyTextService;
EXTERN_C const GUID GUID_HazkeyJapaneseProfile;

class HazkeyTextService final : public ITfTextInputProcessorEx,
                                public ITfKeyEventSink,
                                public ITfCompositionSink {
public:
    HazkeyTextService();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfTextInputProcessor
    STDMETHODIMP Activate(ITfThreadMgr* ptim, TfClientId tid) override;
    STDMETHODIMP Deactivate() override;

    // ITfTextInputProcessorEx
    STDMETHODIMP ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) override;

    // ITfKeyEventSink
    STDMETHODIMP OnSetFocus(BOOL fForeground) override;
    STDMETHODIMP OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam,
                               BOOL* pfEaten) override;
    STDMETHODIMP OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam,
                           BOOL* pfEaten) override;
    STDMETHODIMP OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam,
                             BOOL* pfEaten) override;
    STDMETHODIMP OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam,
                         BOOL* pfEaten) override;
    STDMETHODIMP OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) override;

    // ITfCompositionSink
    STDMETHODIMP OnCompositionTerminated(TfEditCookie ecWrite,
                                         ITfComposition* pComposition) override;

private:
    ~HazkeyTextService();

    void runEditSession(ITfContext* context,
                        const std::function<void(TfEditCookie, ITfContext*)>& callback);
    bool sendRequest(const std::string& request, Response& response);

    void beginComposition(ITfContext* context, TfEditCookie ec);
    void setPreedit(TfEditCookie ec, ITfContext* context, const std::wstring& text);
    void endComposition(TfEditCookie ec, ITfContext* context);
    void cancelComposition(TfEditCookie ec, ITfContext* context);
    void commitText(TfEditCookie ec, ITfContext* context, const std::wstring& text);

    void refreshPreedit(ITfContext* context);
    void queryCandidates(ITfContext* context, bool isSuggest);
    void showCandidates(ITfContext* context);
    void commitCandidate(ITfContext* context, int index);

    static WCHAR charFromKey(WPARAM wParam, LPARAM lParam);
    static bool isPrintable(WCHAR ch);
    void setCompositionAttribute(TfEditCookie ec, ITfContext* context);

    long refCount_ = 1;
    ComPtr<ITfThreadMgr> threadMgr_;
    ComPtr<ITfCategoryMgr> categoryMgr_;
    TfClientId clientId_ = TF_CLIENTID_NULL;
    DWORD keySinkCookie_ = 0;
    TfGuidAtom inputAttribute_ = TF_INVALID_GUIDATOM;

    ComPtr<ITfComposition> composition_;
    std::wstring preedit_;
    std::vector<std::wstring> candidates_;
    int selectedCandidate_ = 0;
    bool composing_ = false;
    bool candidateMode_ = false;
};

}  // namespace hazkey_win
