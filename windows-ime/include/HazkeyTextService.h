#pragma once

#include <windows.h>
#include <msctf.h>
#include <wrl/client.h>

#include <functional>
#include <string>
#include <vector>

#include "HazkeyProtocol.h"

using Microsoft::WRL::ComPtr;

namespace hazkey_win {

EXTERN_C const GUID CLSID_HazkeyTextService;
EXTERN_C const GUID GUID_HazkeyJapaneseProfile;

// Implemented in dllmain.cpp; keeps the DLL loaded while text service
// instances are alive so DllCanUnloadNow cannot free it prematurely.
void noteTextServiceInstance(int delta);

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

    bool runEditSession(ITfContext* context,
                        const std::function<void(TfEditCookie, ITfContext*)>& callback);
    bool sendRequest(const std::string& request, Response& response);

    bool beginComposition(ITfContext* context, TfEditCookie ec);
    void setPreedit(TfEditCookie ec, ITfContext* context, const std::wstring& text);
    void endComposition(TfEditCookie ec, ITfContext* context);
    void cancelComposition(TfEditCookie ec, ITfContext* context);
    void commitText(TfEditCookie ec, ITfContext* context, const std::wstring& text);

    void refreshPreedit(ITfContext* context);
    void queryCandidates(ITfContext* context, bool isSuggest);
    void showCandidates(ITfContext* context);
    void commitCandidate(ITfContext* context, int index);

    // Mirrors HazkeyState::inputChar path: starts a composition if needed and
    // feeds one input character to the server.
    void inputCharacter(ITfContext* context, WCHAR ch);
    // Mirrors HazkeyState::directCharactorConversion (F6-F10 / Ctrl+U/I/O/P/T).
    void directCharactorConversion(ITfContext* context, int charType);
    // Commits the current preedit text and resets both the TSF composition and
    // the server-side composing text (upstream HazkeyState::reset()).
    void commitComposingAndReset(ITfContext* context);
    void enterCandidateMode(ITfContext* context, bool nonPredict);
    void pageCandidates(int delta);
    void resetCompositionState();
    void endActiveComposition();
    // Queries GetCurrentInputModeInfo for the server-side direct-input flag.
    bool serverInputModeIsDirect();

    // Reads up to maxChars characters before the caret for SetContext.
    std::wstring readLeftContext(ITfContext* context, int maxChars = 64);
    // Caret rect for anchoring the candidate window; falls back to cursor pos.
    RECT caretAnchor(ITfContext* context);

    static WCHAR charFromKey(WPARAM wParam, LPARAM lParam);
    static bool isPrintable(WCHAR ch);
    static bool isShiftKey(WPARAM wParam);
    static bool ctrlHeld();
    static bool shiftHeld();
    static bool altHeld();
    // Maps the top-row digit VKs to candidate indexes 0-9 ('1'->0 ... '0'->9),
    // mirroring upstream defaultSelectionKeys; -1 otherwise.
    static int digitIndexForKey(WPARAM wParam);
    // Maps VK_F6..VK_F10 to GetComposingString CharType (0-4), -1 otherwise.
    static int conversionCharTypeForKey(WPARAM wParam);
    // Maps 'U','I','O','P','T' to CharType (0-4); caller checks Ctrl is held.
    static int ctrlShortcutCharTypeForKey(WPARAM wParam);
    void setCompositionAttribute(TfEditCookie ec, ITfContext* context);

    long refCount_ = 1;
    ComPtr<ITfThreadMgr> threadMgr_;
    ComPtr<ITfCategoryMgr> categoryMgr_;
    TfClientId clientId_ = TF_CLIENTID_NULL;
    bool keySinkAdvised_ = false;
    TfGuidAtom inputAttribute_ = TF_INVALID_GUIDATOM;

    ComPtr<ITfComposition> composition_;
    ComPtr<ITfContext> activeContext_;
    std::wstring preedit_;
    std::wstring liveText_;
    int liveTextIndex_ = -1;
    std::vector<std::wstring> candidates_;
    int selectedCandidate_ = 0;
    int candidatePageSize_ = 0;
    int candidatePageIndex_ = 0;
    bool composing_ = false;
    bool candidateMode_ = false;
    bool directConversionMode_ = false;
    bool cursorMoving_ = false;
};

}  // namespace hazkey_win
