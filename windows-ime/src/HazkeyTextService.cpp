#define INITGUID
#include <initguid.h>

#include "HazkeyTextService.h"

#include <algorithm>
#include <cwctype>
#include <utility>

#include "CandidateWindow.h"
#include "HazkeyClient.h"

namespace hazkey_win {

DEFINE_GUID(CLSID_HazkeyTextService, 0x3e5a6c21, 0x8f27, 0x4b1e, 0x9d3a,
            0x71c2, 0x4e5b, 0x8a09, 0xf3d7);
DEFINE_GUID(GUID_HazkeyJapaneseProfile, 0x8a4e2f61, 0x7c3d, 0x4f92, 0xb5a8,
            0x1e6d, 0x0c94, 0x2a71, 0xe3f5);

namespace {

class EditSession final : public ITfEditSession {
public:
    explicit EditSession(std::function<void(TfEditCookie, ITfContext*)> callback)
        : callback_(std::move(callback)), refCount_(1) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (riid == IID_IUnknown || riid == IID_ITfEditSession) {
            *ppv = static_cast<ITfEditSession*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override {
        return static_cast<ULONG>(InterlockedIncrement(&refCount_));
    }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG count = static_cast<ULONG>(InterlockedDecrement(&refCount_));
        if (count == 0) delete this;
        return count;
    }
    STDMETHODIMP DoEditSession(TfEditCookie ec) override {
        callback_(ec, context_);
        return S_OK;
    }

    void setContext(ITfContext* context) { context_ = context; }

private:
    std::function<void(TfEditCookie, ITfContext*)> callback_;
    ITfContext* context_ = nullptr;
    long refCount_;
};

bool isNavigationKey(WPARAM vk) {
    return vk == VK_UP || vk == VK_DOWN || vk == VK_RETURN || vk == VK_ESCAPE ||
           vk == VK_TAB;
}

}  // namespace

HazkeyTextService::HazkeyTextService() = default;
HazkeyTextService::~HazkeyTextService() = default;

STDMETHODIMP HazkeyTextService::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    *ppvObj = nullptr;
    if (riid == IID_IUnknown || riid == IID_ITfTextInputProcessor ||
        riid == IID_ITfTextInputProcessorEx) {
        *ppvObj = static_cast<ITfTextInputProcessorEx*>(this);
    } else if (riid == IID_ITfKeyEventSink) {
        *ppvObj = static_cast<ITfKeyEventSink*>(this);
    } else if (riid == IID_ITfCompositionSink) {
        *ppvObj = static_cast<ITfCompositionSink*>(this);
    } else {
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) HazkeyTextService::AddRef() {
    return static_cast<ULONG>(InterlockedIncrement(&refCount_));
}

STDMETHODIMP_(ULONG) HazkeyTextService::Release() {
    ULONG count = static_cast<ULONG>(InterlockedDecrement(&refCount_));
    if (count == 0) delete this;
    return count;
}

STDMETHODIMP HazkeyTextService::Activate(ITfThreadMgr* ptim, TfClientId tid) {
    return ActivateEx(ptim, tid, 0);
}

STDMETHODIMP HazkeyTextService::ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD) {
    threadMgr_ = ptim;
    clientId_ = tid;

    ComPtr<ITfKeystrokeMgr> keystrokeMgr;
    if (SUCCEEDED(threadMgr_->QueryInterface(IID_PPV_ARGS(&keystrokeMgr)))) {
        keystrokeMgr->AdviseKeyEventSink(tid, this, TRUE, &keySinkCookie_);
    }

    CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                     IID_PPV_ARGS(&categoryMgr_));
    if (categoryMgr_) {
        categoryMgr_->RegisterGUID(GUID_TFTYPE_INPUT, &inputAttribute_);
    }

    CandidateWindow::instance().create(static_cast<HINSTANCE>(
        GetModuleHandle(nullptr)));
    return S_OK;
}

STDMETHODIMP HazkeyTextService::Deactivate() {
    if (keySinkCookie_ && threadMgr_) {
        ComPtr<ITfKeystrokeMgr> keystrokeMgr;
        if (SUCCEEDED(threadMgr_->QueryInterface(IID_PPV_ARGS(&keystrokeMgr)))) {
            keystrokeMgr->UnadviseKeyEventSink(keySinkCookie_);
        }
        keySinkCookie_ = 0;
    }
    CandidateWindow::instance().hide();
    if (composition_ && threadMgr_) {
        ComPtr<ITfDocumentMgr> documentMgr;
        if (SUCCEEDED(threadMgr_->GetFocus(&documentMgr)) && documentMgr) {
            ComPtr<ITfContext> context;
            if (SUCCEEDED(documentMgr->GetTop(&context)) && context) {
                runEditSession(context.Get(), [this](TfEditCookie ec, ITfContext* ctx) {
                    endComposition(ec, ctx);
                });
            }
        }
    }
    composition_.Reset();
    composing_ = false;
    categoryMgr_.Reset();
    threadMgr_.Reset();
    clientId_ = TF_CLIENTID_NULL;
    return S_OK;
}

STDMETHODIMP HazkeyTextService::OnSetFocus(BOOL fForeground) {
    if (!fForeground) {
        CandidateWindow::instance().hide();
    }
    return S_OK;
}

bool HazkeyTextService::sendRequest(const std::string& request, Response& response) {
    return HazkeyClient::instance().transact(request, response);
}

void HazkeyTextService::runEditSession(
    ITfContext* context, const std::function<void(TfEditCookie, ITfContext*)>& callback) {
    if (!context || clientId_ == TF_CLIENTID_NULL) return;
    ComPtr<EditSession> session(new EditSession(callback));
    session->setContext(context);
    HRESULT sessionResult = E_FAIL;
    context->RequestEditSession(clientId_, session.Get(),
                                TF_ES_SYNC | TF_ES_READWRITE, &sessionResult);
}

void HazkeyTextService::beginComposition(ITfContext* context, TfEditCookie ec) {
    if (composing_) return;
    ComPtr<ITfRange> selection;
    if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, &selection))) return;
    selection->SetText(ec, 0, L"", 0);

    ComPtr<ITfComposition> composition;
    if (FAILED(context->StartComposition(this, &composition))) return;
    composition->SetStart(selection.Get());
    composition->SetEnd(selection.Get());

    composition_ = composition;
    composing_ = true;
    preedit_.clear();
    candidates_.clear();
    selectedCandidate_ = 0;
    candidateMode_ = false;
}

void HazkeyTextService::setCompositionAttribute(TfEditCookie ec, ITfContext* context) {
    if (!composition_ || inputAttribute_ == TF_INVALID_GUIDATOM) return;
    ComPtr<ITfRange> range;
    if (FAILED(composition_->GetRange(&range))) return;
    ComPtr<ITfProperty> property;
    if (FAILED(context->GetProperty(GUID_PROP_ATTRIBUTE, &property))) return;
    TF_ATTRIBUTE attribute = {};
    attribute.guidAtom = inputAttribute_;
    property->SetValue(ec, range.Get(), sizeof(attribute), &attribute);
}

void HazkeyTextService::setPreedit(TfEditCookie ec, ITfContext* context,
                                   const std::wstring& text) {
    if (!composition_) return;
    ComPtr<ITfRange> range;
    if (FAILED(composition_->GetRange(&range))) return;
    range->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));
    range->Collapse(ec, TF_ANCHOR_END);
    composition_->SetEnd(range.Get());
    setCompositionAttribute(ec, context);
}

void HazkeyTextService::endComposition(TfEditCookie, ITfContext* context) {
    if (!composition_) return;
    composition_->EndComposition(context);
    composition_.Reset();
    composing_ = false;
    candidateMode_ = false;
    CandidateWindow::instance().hide();
}

void HazkeyTextService::cancelComposition(TfEditCookie ec, ITfContext* context) {
    if (!composition_) return;
    ComPtr<ITfRange> range;
    composition_->GetRange(&range);
    if (range) range->SetText(ec, 0, L"", 0);
    endComposition(ec, context);
    preedit_.clear();
    candidates_.clear();
}

void HazkeyTextService::commitText(TfEditCookie ec, ITfContext* context,
                                   const std::wstring& text) {
    ComPtr<ITfRange> range;
    if (composition_) {
        composition_->GetRange(&range);
    } else if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, &range))) {
        return;
    }
    if (!range) return;
    range->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));
    range->Collapse(ec, TF_ANCHOR_END);
}

void HazkeyTextService::refreshPreedit(ITfContext* context) {
    Response response;
    if (!sendRequest(encodeGetComposingString(0, preedit_), response) ||
        !response.hasText) {
        return;
    }
    preedit_ = response.text;
    std::wstring text = preedit_;
    runEditSession(context, [this, text](TfEditCookie ec, ITfContext* ctx) {
        setPreedit(ec, ctx, text);
    });
}

void HazkeyTextService::showCandidates(ITfContext*) {
    if (candidates_.empty()) {
        CandidateWindow::instance().hide();
        return;
    }
    POINT point = {};
    GetCursorPos(&point);
    RECT anchor = {point.x, point.y, point.x, point.y};
    CandidateWindow::instance().show(candidates_, selectedCandidate_, anchor,
                                     GetForegroundWindow());
}

void HazkeyTextService::queryCandidates(ITfContext* context, bool isSuggest) {
    Response response;
    if (!sendRequest(encodeGetCandidates(isSuggest), response) ||
        !response.hasCandidates) {
        candidates_.clear();
        CandidateWindow::instance().hide();
        return;
    }
    candidates_.clear();
    for (const auto& candidate : response.candidates.candidates) {
        candidates_.push_back(fromUtf8(candidate.text));
    }
    selectedCandidate_ = 0;
    showCandidates(context);
}

void HazkeyTextService::commitCandidate(ITfContext* context, int index) {
    if (index < 0 || index >= static_cast<int>(candidates_.size())) return;
    std::wstring candidateText = candidates_[index];

    Response prefixResponse;
    sendRequest(encodePrefixComplete(index), prefixResponse);
    Response remainingResponse;
    std::wstring remaining;
    if (sendRequest(encodeGetComposingString(0, L""), remainingResponse) &&
        remainingResponse.hasText) {
        remaining = remainingResponse.text;
    }

    runEditSession(context, [this, candidateText](TfEditCookie ec, ITfContext* ctx) {
        endComposition(ec, ctx);
        commitText(ec, ctx, candidateText);
    });

    candidates_.clear();
    candidateMode_ = false;
    CandidateWindow::instance().hide();

    if (!remaining.empty()) {
        preedit_ = remaining;
        runEditSession(context, [this, remaining](TfEditCookie ec, ITfContext* ctx) {
            beginComposition(ctx, ec);
            setPreedit(ec, ctx, remaining);
        });
    } else {
        preedit_.clear();
    }
    sendRequest(encodeSaveLearningData(), prefixResponse);
}

WCHAR HazkeyTextService::charFromKey(WPARAM wParam, LPARAM lParam) {
    UINT virtualKey = static_cast<UINT>(wParam);
    HWND foreground = GetForegroundWindow();
    DWORD processId = 0;
    UINT threadId = foreground ? GetWindowThreadProcessId(foreground, &processId) : 0;
    HKL layout = GetKeyboardLayout(threadId);
    UINT scanCode = MapVirtualKeyExW(virtualKey, MAPVK_VK_TO_VSC, layout);

    BYTE keyboardState[256] = {};
    if (!GetKeyboardState(keyboardState)) return 0;
    if (lParam & (1 << 24)) keyboardState[VK_SHIFT] = 0x80;
    if (lParam & (1 << 29)) keyboardState[VK_CONTROL] = 0x80;
    if (lParam & (1 << 30)) keyboardState[VK_MENU] = 0x80;

    WCHAR characters[8] = {};
    int count = ToUnicodeEx(virtualKey, scanCode, keyboardState, characters, 8, 0, layout);
    return count > 0 ? characters[0] : 0;
}

bool HazkeyTextService::isPrintable(WCHAR ch) {
    return ch >= L' ' && ch != 0x7f && !std::iswcntrl(ch);
}

STDMETHODIMP HazkeyTextService::OnTestKeyDown(ITfContext* pic, WPARAM wParam,
                                              LPARAM lParam, BOOL* pfEaten) {
    *pfEaten = FALSE;
    if (!pic) return S_OK;

    if (candidateMode_ && isNavigationKey(wParam)) {
        *pfEaten = TRUE;
        return S_OK;
    }

    WCHAR ch = charFromKey(wParam, lParam);
    if (isPrintable(ch)) {
        *pfEaten = TRUE;
        return S_OK;
    }
    if (composing_ && (wParam == VK_BACK || wParam == VK_DELETE ||
                       wParam == VK_RETURN || wParam == VK_ESCAPE ||
                       wParam == VK_SPACE || wParam == VK_LEFT || wParam == VK_RIGHT)) {
        *pfEaten = TRUE;
    }
    return S_OK;
}

STDMETHODIMP HazkeyTextService::OnKeyDown(ITfContext* pic, WPARAM wParam,
                                          LPARAM lParam, BOOL* pfEaten) {
    *pfEaten = FALSE;
    if (!pic) return S_OK;

    if (candidateMode_) {
        if (wParam == VK_UP || wParam == VK_DOWN) {
            *pfEaten = TRUE;
            CandidateWindow::instance().moveSelection(wParam == VK_UP ? -1 : 1);
            selectedCandidate_ = CandidateWindow::instance().selected();
            showCandidates(pic);
            return S_OK;
        }
        if (wParam == VK_RETURN) {
            *pfEaten = TRUE;
            commitCandidate(pic, selectedCandidate_);
            return S_OK;
        }
        if (wParam == VK_ESCAPE) {
            *pfEaten = TRUE;
            candidateMode_ = false;
            CandidateWindow::instance().hide();
            return S_OK;
        }
    }

    WCHAR ch = charFromKey(wParam, lParam);
    bool printable = isPrintable(ch);
    if (!composing_ && !printable) return S_OK;
    *pfEaten = TRUE;

    if (wParam == VK_ESCAPE) {
        runEditSession(pic, [this](TfEditCookie ec, ITfContext* ctx) {
            cancelComposition(ec, ctx);
        });
        return S_OK;
    }
    if (wParam == VK_RETURN) {
        std::wstring text = preedit_;
        if (text.empty()) {
            Response response;
            if (sendRequest(encodeGetComposingString(0, L""), response) && response.hasText) {
                text = response.text;
            }
        }
        runEditSession(pic, [this, text](TfEditCookie ec, ITfContext* ctx) {
            endComposition(ec, ctx);
            commitText(ec, ctx, text);
        });
        preedit_.clear();
        candidates_.clear();
        return S_OK;
    }
    if (wParam == VK_BACK) {
        Response response;
        sendRequest(encodeDeleteLeft(), response);
        refreshPreedit(pic);
        queryCandidates(pic, true);
        return S_OK;
    }
    if (wParam == VK_DELETE) {
        Response response;
        sendRequest(encodeDeleteRight(), response);
        refreshPreedit(pic);
        queryCandidates(pic, true);
        return S_OK;
    }
    if (wParam == VK_SPACE) {
        if (!candidates_.empty()) {
            candidateMode_ = true;
            selectedCandidate_ = 0;
            CandidateWindow::instance().select(0);
            showCandidates(pic);
            return S_OK;
        }
    }
    if (wParam == VK_LEFT || wParam == VK_RIGHT) {
        Response response;
        sendRequest(encodeMoveCursor(wParam == VK_LEFT ? -1 : 1), response);
        refreshPreedit(pic);
        return S_OK;
    }
    if (!printable) return S_OK;

    if (!composing_) {
        runEditSession(pic, [this](TfEditCookie ec, ITfContext* ctx) {
            beginComposition(ctx, ec);
        });
        Response response;
        sendRequest(encodeNewComposingText(), response);
        sendRequest(encodeSetContext(L"", 0), response);
    }

    Response response;
    sendRequest(encodeInputChar(std::wstring(1, ch)), response);
    refreshPreedit(pic);
    queryCandidates(pic, true);
    return S_OK;
}

STDMETHODIMP HazkeyTextService::OnTestKeyUp(ITfContext*, WPARAM, LPARAM, BOOL* pfEaten) {
    *pfEaten = FALSE;
    return S_OK;
}

STDMETHODIMP HazkeyTextService::OnKeyUp(ITfContext*, WPARAM, LPARAM, BOOL* pfEaten) {
    *pfEaten = FALSE;
    return S_OK;
}

STDMETHODIMP HazkeyTextService::OnPreservedKey(ITfContext*, REFGUID, BOOL* pfEaten) {
    *pfEaten = FALSE;
    return S_OK;
}

STDMETHODIMP HazkeyTextService::OnCompositionTerminated(TfEditCookie,
                                                         ITfComposition* pComposition) {
    if (composition_ && composition_.Get() == pComposition) {
        composition_.Reset();
        composing_ = false;
    }
    return S_OK;
}

}  // namespace hazkey_win
