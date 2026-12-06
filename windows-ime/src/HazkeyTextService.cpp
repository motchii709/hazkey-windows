#define INITGUID
#include <initguid.h>

#include "HazkeyTextService.h"

#include <algorithm>
#include <cwctype>
#include <utility>

#include "CandidateWindow.h"
#include "HazkeyClient.h"

namespace hazkey_win {

DEFINE_GUID(CLSID_HazkeyTextService, 0x3e5a6c21, 0x8f27, 0x4b1e,
            0x9d, 0x3a, 0x71, 0xc2, 0x4e, 0x5b, 0x8a, 0x09);
DEFINE_GUID(GUID_HazkeyJapaneseProfile, 0x8a4e2f61, 0x7c3d, 0x4f92,
            0xb5, 0xa8, 0x1e, 0x6d, 0x0c, 0x94, 0x2a, 0x71);
// Display attribute applied to the composition (preedit) text. Apps that do
// not know this GUID render the text with default attributes.
DEFINE_GUID(GUID_HazkeyDisplayAttributeInput, 0x6f2b9d41, 0x3c8e, 0x4a57,
            0xb4, 0x19, 0x7d, 0x02, 0xe5, 0x8c, 0xa3, 0x61);

namespace {

// protocol/base.proto StatusCode
constexpr int32_t kStatusSuccess = 1;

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

// ITfContext::GetSelection returns a TF_SELECTION array; extract the first
// range (caller owns the returned reference).
ComPtr<ITfRange> selectionRange(ITfContext* context, TfEditCookie ec) {
    TF_SELECTION selection = {};
    ULONG fetched = 0;
    if (FAILED(context->GetSelection(ec, 0, 1, &selection, &fetched)) ||
        fetched == 0 || !selection.range) {
        return nullptr;
    }
    ComPtr<ITfRange> range;
    range.Attach(selection.range);
    return range;
}

}  // namespace

HazkeyTextService::HazkeyTextService() { noteTextServiceInstance(1); }
HazkeyTextService::~HazkeyTextService() { noteTextServiceInstance(-1); }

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
    // Re-activation (e.g. thread manager restart) must not leak the previous
    // key event sink advice or the new sink would receive duplicate events.
    // ITfKeystrokeMgr::UnadviseKeyEventSink takes the client id, not a cookie.
    if (keySinkAdvised_ && clientId_ != TF_CLIENTID_NULL && threadMgr_) {
        ComPtr<ITfKeystrokeMgr> oldKeystrokeMgr;
        if (SUCCEEDED(threadMgr_->QueryInterface(IID_PPV_ARGS(&oldKeystrokeMgr)))) {
            oldKeystrokeMgr->UnadviseKeyEventSink(clientId_);
        }
        keySinkAdvised_ = false;
    }

    threadMgr_ = ptim;
    clientId_ = tid;

    ComPtr<ITfKeystrokeMgr> keystrokeMgr;
    if (SUCCEEDED(threadMgr_->QueryInterface(IID_PPV_ARGS(&keystrokeMgr)))) {
        if (SUCCEEDED(keystrokeMgr->AdviseKeyEventSink(tid, this, TRUE))) {
            keySinkAdvised_ = true;
        }
    }

    CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                     IID_PPV_ARGS(&categoryMgr_));
    if (categoryMgr_) {
        categoryMgr_->RegisterGUID(GUID_HazkeyDisplayAttributeInput,
                                   &inputAttribute_);
    }

    CandidateWindow::instance().create(static_cast<HINSTANCE>(
        GetModuleHandle(nullptr)));
    CandidateWindow::instance().setOnSelect([this](int index) {
        // Mouse selection commits exactly like pressing Enter on the item.
        ComPtr<ITfDocumentMgr> documentMgr;
        ComPtr<ITfContext> context;
        if (threadMgr_ &&
            SUCCEEDED(threadMgr_->GetFocus(&documentMgr)) && documentMgr &&
            SUCCEEDED(documentMgr->GetTop(&context)) && context) {
            commitCandidate(context.Get(), index);
        }
    });
    return S_OK;
}

STDMETHODIMP HazkeyTextService::Deactivate() {
    if (keySinkAdvised_ && clientId_ != TF_CLIENTID_NULL && threadMgr_) {
        ComPtr<ITfKeystrokeMgr> keystrokeMgr;
        if (SUCCEEDED(threadMgr_->QueryInterface(IID_PPV_ARGS(&keystrokeMgr)))) {
            keystrokeMgr->UnadviseKeyEventSink(clientId_);
        }
        keySinkAdvised_ = false;
    }
    endActiveComposition();
    resetCompositionState();
    CandidateWindow::instance().hide();
    CandidateWindow::instance().setOnSelect(nullptr);
    categoryMgr_.Reset();
    threadMgr_.Reset();
    clientId_ = TF_CLIENTID_NULL;
    return S_OK;
}

STDMETHODIMP HazkeyTextService::OnSetFocus(BOOL fForeground) {
    if (!fForeground) {
        // End the composition in its own context, then drop all
        // composition/candidate state so nothing can commit into a different
        // document, and reset the server-side composing text.
        endActiveComposition();
        resetCompositionState();
    }
    return S_OK;
}

bool HazkeyTextService::sendRequest(const std::string& request, Response& response) {
    return HazkeyClient::instance().transact(request, response);
}

bool HazkeyTextService::runEditSession(
    ITfContext* context, const std::function<void(TfEditCookie, ITfContext*)>& callback) {
    if (!context || clientId_ == TF_CLIENTID_NULL) return false;
    ComPtr<EditSession> session(new EditSession(callback));
    session->setContext(context);
    HRESULT sessionResult = E_FAIL;
    HRESULT hr = context->RequestEditSession(clientId_, session.Get(),
                                              TF_ES_SYNC | TF_ES_READWRITE,
                                              &sessionResult);
    return SUCCEEDED(hr) && SUCCEEDED(sessionResult);
}

bool HazkeyTextService::beginComposition(ITfContext* context, TfEditCookie ec) {
    if (composing_) return true;
    ComPtr<ITfRange> selection = selectionRange(context, ec);
    if (!selection) return false;
    selection->SetText(ec, 0, L"", 0);

    // ITfContextComposition::StartComposition takes the composition range
    // directly; there are no SetStart/SetEnd calls.
    ComPtr<ITfContextComposition> compositionServices;
    if (FAILED(context->QueryInterface(IID_PPV_ARGS(&compositionServices))) ||
        !compositionServices) {
        ComPtr<ITfContextOwnerCompositionServices> ownerServices;
        if (FAILED(context->QueryInterface(IID_PPV_ARGS(&ownerServices))) ||
            !ownerServices) {
            return false;
        }
        compositionServices = ownerServices;
    }
    ComPtr<ITfComposition> composition;
    if (FAILED(compositionServices->StartComposition(ec, selection.Get(), this,
                                                    &composition)) ||
        !composition) {
        return false;
    }

    composition_ = composition;
    composing_ = true;
    // Remember the context that owns this composition so focus loss can end
    // it in the right document. QI gives us a properly AddRef'd pointer.
    activeContext_ = nullptr;
    ComPtr<ITfContext> contextRef;
    if (SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(&contextRef)))) {
        activeContext_ = contextRef;
    }
    preedit_.clear();
    liveText_.clear();
    liveTextIndex_ = -1;
    candidates_.clear();
    selectedCandidate_ = 0;
    candidatePageSize_ = 0;
    candidatePageIndex_ = 0;
    candidateMode_ = false;
    directConversionMode_ = false;
    cursorMoving_ = false;
    return true;
}

void HazkeyTextService::setCompositionAttribute(TfEditCookie ec, ITfContext* context) {
    if (!composition_ || inputAttribute_ == TF_INVALID_GUIDATOM) return;
    ComPtr<ITfRange> range;
    if (FAILED(composition_->GetRange(&range))) return;
    ComPtr<ITfProperty> property;
    if (FAILED(context->GetProperty(GUID_PROP_ATTRIBUTE, &property))) return;
    // GUID_PROP_ATTRIBUTE stores a TfGuidAtom as a VT_I4 VARIANT.
    VARIANT var;
    VariantInit(&var);
    var.vt = VT_I4;
    var.lVal = static_cast<LONG>(inputAttribute_);
    property->SetValue(ec, range.Get(), &var);
}

void HazkeyTextService::setPreedit(TfEditCookie ec, ITfContext* context,
                                   const std::wstring& text) {
    if (!composition_) return;
    ComPtr<ITfRange> range;
    if (FAILED(composition_->GetRange(&range))) return;
    range->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));
    range->Collapse(ec, TF_ANCHOR_END);
    // ITfComposition has ShiftEnd (not SetEnd): extend the composition end
    // to the caret.
    composition_->ShiftEnd(ec, range.Get());
    setCompositionAttribute(ec, context);
}

void HazkeyTextService::endComposition(TfEditCookie ec, ITfContext*) {
    if (!composition_) return;
    composition_->EndComposition(ec);
    composition_.Reset();
    activeContext_ = nullptr;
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
    liveText_.clear();
    liveTextIndex_ = -1;
    candidates_.clear();
    directConversionMode_ = false;
    cursorMoving_ = false;
}

void HazkeyTextService::commitText(TfEditCookie ec, ITfContext* context,
                                   const std::wstring& text) {
    ComPtr<ITfRange> range;
    if (composition_) {
        composition_->GetRange(&range);
    } else {
        range = selectionRange(context, ec);
    }
    if (!range) return;
    range->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));
    range->Collapse(ec, TF_ANCHOR_END);
}

void HazkeyTextService::refreshPreedit(ITfContext* context) {
    // The composing text changed, so any previous live_text/candidates are
    // stale until the next queryCandidates response arrives.
    liveText_.clear();
    liveTextIndex_ = -1;
    Response response;
    if (!sendRequest(encodeGetComposingString(0, preedit_), response) ||
        !response.hasText) {
        return;
    }
    preedit_ = response.text;
    // Show live_text when the server provides a conversion result, like
    // HazkeyState::showCandidateList does.
    std::wstring display = liveText_.empty() ? preedit_ : liveText_;
    runEditSession(context, [this, display](TfEditCookie ec, ITfContext* ctx) {
        setPreedit(ec, ctx, display);
    });
}

void HazkeyTextService::showCandidates(ITfContext* context) {
    if (candidates_.empty()) {
        CandidateWindow::instance().hide();
        return;
    }
    RECT anchor = caretAnchor(context);
    CandidateWindow::instance().show(candidates_, selectedCandidate_, anchor,
                                     GetForegroundWindow(), candidatePageSize_,
                                     candidatePageIndex_);
}

void HazkeyTextService::queryCandidates(ITfContext* context, bool isSuggest) {
    Response response;
    if (!sendRequest(encodeGetCandidates(isSuggest), response) ||
        !response.hasCandidates) {
        candidates_.clear();
        liveText_.clear();
        liveTextIndex_ = -1;
        candidateMode_ = false;
        CandidateWindow::instance().hide();
        return;
    }
    candidates_.clear();
    for (const auto& candidate : response.candidates.candidates) {
        candidates_.push_back(fromUtf8(candidate.text));
    }
    liveText_ = fromUtf8(response.candidates.liveText);
    // live_text_index is only meaningful together with live_text; the proto
    // default of 0 would otherwise look like a valid index.
    liveTextIndex_ = liveText_.empty()
                         ? -1
                         : response.candidates.liveTextIndex;
    candidatePageSize_ = response.candidates.pageSize > 0
                             ? response.candidates.pageSize
                             : static_cast<int32_t>(candidates_.size());
    // Upstream clamps the page size to the number of selection keys (10).
    candidatePageSize_ = std::min(candidatePageSize_, 10);
    if (candidatePageSize_ <= 0) candidatePageSize_ = 1;
    candidatePageIndex_ = 0;
    selectedCandidate_ = 0;

    // For non-predict (conversion) candidates upstream highlights the whole
    // preedit instead of showing live_text.
    std::wstring display =
        (isSuggest && !liveText_.empty()) ? liveText_ : preedit_;
    runEditSession(context, [this, display](TfEditCookie ec, ITfContext* ctx) {
        setPreedit(ec, ctx, display);
    });
    showCandidates(context);
}

void HazkeyTextService::commitCandidate(ITfContext* context, int index) {
    if (index < 0 || index >= static_cast<int>(candidates_.size())) return;
    std::wstring candidateText = candidates_[index];

    // Only commit/re-compose when the server accepted the prefix completion;
    // otherwise the original romaji would be duplicated.
    Response prefixResponse;
    if (!sendRequest(encodePrefixComplete(index), prefixResponse) ||
        prefixResponse.status != kStatusSuccess) {
        refreshPreedit(context);
        queryCandidates(context, true);
        return;
    }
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
    liveText_.clear();
    liveTextIndex_ = -1;
    CandidateWindow::instance().hide();

    if (!remaining.empty()) {
        bool started = false;
        runEditSession(context, [this, &started](TfEditCookie ec, ITfContext* ctx) {
            started = beginComposition(ctx, ec);
        });
        if (started) {
            preedit_ = remaining;
            runEditSession(context, [this, remaining](TfEditCookie ec, ITfContext* ctx) {
                setPreedit(ec, ctx, remaining);
            });
        } else {
            preedit_.clear();
        }
    } else {
        preedit_.clear();
    }
    sendRequest(encodeSaveLearningData(), prefixResponse);
}

void HazkeyTextService::inputCharacter(ITfContext* context, WCHAR ch) {
    // Upstream: in direct-conversion mode the next inputable key commits the
    // converted preedit and starts a fresh composition.
    if (directConversionMode_) {
        commitComposingAndReset(context);
    }
    if (!composing_) {
        bool started = false;
        runEditSession(context, [this, &started](TfEditCookie ec, ITfContext* ctx) {
            started = beginComposition(ctx, ec);
        });
        if (!started) return;
        Response response;
        // Send the real left context instead of a hardcoded empty string.
        std::wstring leftContext = readLeftContext(context);
        int32_t anchor = static_cast<int32_t>(toUtf8(leftContext).size());
        sendRequest(encodeNewComposingText(), response);
        sendRequest(encodeSetContext(leftContext, anchor), response);
    }

    Response response;
    sendRequest(encodeInputChar(std::wstring(1, ch)), response);
    refreshPreedit(context);
    queryCandidates(context, true);
}

void HazkeyTextService::directCharactorConversion(ITfContext* context, int charType) {
    Response response;
    if (!sendRequest(encodeGetComposingString(charType, preedit_), response) ||
        !response.hasText) {
        return;
    }
    preedit_ = response.text;
    liveText_.clear();
    liveTextIndex_ = -1;
    candidates_.clear();
    candidateMode_ = false;
    directConversionMode_ = true;
    CandidateWindow::instance().hide();
    runEditSession(context, [this](TfEditCookie ec, ITfContext* ctx) {
        setPreedit(ec, ctx, preedit_);
    });
}

void HazkeyTextService::commitComposingAndReset(ITfContext* context) {
    std::wstring text = liveText_.empty() ? preedit_ : liveText_;
    if (composing_ || !text.empty()) {
        runEditSession(context, [this, text](TfEditCookie ec, ITfContext* ctx) {
            if (composing_) endComposition(ec, ctx);
            commitText(ec, ctx, text);
        });
    }
    Response response;
    sendRequest(encodeNewComposingText(), response);
    preedit_.clear();
    liveText_.clear();
    liveTextIndex_ = -1;
    candidates_.clear();
    selectedCandidate_ = 0;
    candidatePageSize_ = 0;
    candidatePageIndex_ = 0;
    candidateMode_ = false;
    directConversionMode_ = false;
    cursorMoving_ = false;
    CandidateWindow::instance().hide();
}

void HazkeyTextService::enterCandidateMode(ITfContext* context, bool nonPredict) {
    if (candidates_.empty()) {
        candidateMode_ = false;
        CandidateWindow::instance().hide();
        return;
    }
    candidateMode_ = true;
    selectedCandidate_ = 0;
    candidatePageIndex_ = 0;
    if (nonPredict) {
        // Upstream showNonPredictCandidateList: the first candidate covers the
        // whole preedit, so the live-text index no longer applies.
        liveTextIndex_ = -1;
    }
    CandidateWindow::instance().select(0);
    showCandidates(context);
}

void HazkeyTextService::pageCandidates(int delta) {
    auto& window = CandidateWindow::instance();
    int pageCount = window.pageCount();
    if (pageCount <= 1) return;
    int next = candidatePageIndex_ + delta;
    next = std::clamp(next, 0, pageCount - 1);
    if (next == candidatePageIndex_) return;
    candidatePageIndex_ = next;
    window.setPage(next);
    // Move the selection to the first candidate of the new page.
    selectedCandidate_ = std::min(next * candidatePageSize_,
                                  static_cast<int>(candidates_.size()) - 1);
    if (selectedCandidate_ < 0) selectedCandidate_ = 0;
    window.select(selectedCandidate_);
}

void HazkeyTextService::resetCompositionState() {
    // Only reset the server when there was composing state; otherwise every
    // focus loss would pay a (possibly multi-second) connect roundtrip.
    bool hadState = composing_ || candidateMode_ || !preedit_.empty() ||
                    !liveText_.empty() || !candidates_.empty();
    CandidateWindow::instance().hide();
    composition_.Reset();
    activeContext_ = nullptr;
    composing_ = false;
    candidateMode_ = false;
    preedit_.clear();
    liveText_.clear();
    liveTextIndex_ = -1;
    candidates_.clear();
    selectedCandidate_ = 0;
    candidatePageSize_ = 0;
    candidatePageIndex_ = 0;
    directConversionMode_ = false;
    cursorMoving_ = false;
    // The server keeps a single global composing text; reset it so stale
    // romaji cannot leak into the next focused document.
    if (hadState) {
        Response response;
        sendRequest(encodeNewComposingText(), response);
    }
}

void HazkeyTextService::endActiveComposition() {
    if (!composing_) return;
    // Prefer the context the composition was started in; fall back to the
    // currently focused document.
    ComPtr<ITfContext> context = activeContext_;
    if (!context && threadMgr_) {
        ComPtr<ITfDocumentMgr> documentMgr;
        if (SUCCEEDED(threadMgr_->GetFocus(&documentMgr)) && documentMgr) {
            documentMgr->GetTop(&context);
        }
    }
    if (!context) return;
    runEditSession(context.Get(), [this](TfEditCookie ec, ITfContext* ctx) {
        endComposition(ec, ctx);
    });
}

std::wstring HazkeyTextService::readLeftContext(ITfContext* context, int maxChars) {
    std::wstring result;
    runEditSession(context, [maxChars, &result](TfEditCookie ec, ITfContext* ctx) {
        ComPtr<ITfRange> range = selectionRange(ctx, ec);
        if (!range) return;
        ComPtr<ITfRange> clone;
        if (FAILED(range->Clone(&clone)) || !clone) return;
        LONG moved = 0;
        // Negative cchReq expands the range start toward the document start.
        // pcch may be reported as a signed or unsigned count depending on the
        // application, so normalize to a magnitude.
        if (FAILED(clone->ShiftStart(ec, -maxChars, &moved, nullptr)) || moved == 0) {
            return;
        }
        LONG count = moved < 0 ? -moved : moved;
        if (count > maxChars) count = maxChars;
        std::vector<WCHAR> buffer(static_cast<size_t>(count) + 1, L'\0');
        ULONG written = 0;
        if (FAILED(clone->GetText(ec, 0, buffer.data(),
                                 static_cast<ULONG>(count), &written)) ||
            written == 0) {
            return;
        }
        result.assign(buffer.data(), written);
    });
    return result;
}

RECT HazkeyTextService::caretAnchor(ITfContext* context) {
    RECT anchor = {};
    bool haveAnchor = false;
    runEditSession(context, [this, &anchor, &haveAnchor](TfEditCookie ec,
                                                         ITfContext* ctx) {
        ComPtr<ITfContextView> view;
        if (FAILED(ctx->GetActiveView(&view)) || !view) return;
        ComPtr<ITfRange> range = selectionRange(ctx, ec);
        if (!range) return;
        BOOL clipped = FALSE;
        RECT rect = {};
        if (SUCCEEDED(view->GetTextExt(ec, range.Get(), &rect, &clipped))) {
            anchor = rect;
            haveAnchor = true;
        }
    });
    if (haveAnchor) return anchor;
    POINT point = {};
    GetCursorPos(&point);
    return RECT{point.x, point.y, point.x, point.y};
}

WCHAR HazkeyTextService::charFromKey(WPARAM wParam, LPARAM lParam) {
    UINT virtualKey = static_cast<UINT>(wParam);
    // Prefer the layout of the thread that owns the foreground window (the
    // focused TSF context's UI thread in the common case). Fall back to the
    // calling thread's layout when there is no foreground window.
    HWND foreground = GetForegroundWindow();
    DWORD processId = 0;
    UINT threadId = foreground ? GetWindowThreadProcessId(foreground, &processId) : 0;
    HKL layout = threadId ? GetKeyboardLayout(threadId) : GetKeyboardLayout(0);
    if (!layout) layout = GetKeyboardLayout(0);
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

bool HazkeyTextService::isShiftKey(WPARAM wParam) {
    return wParam == VK_SHIFT || wParam == VK_LSHIFT || wParam == VK_RSHIFT;
}

bool HazkeyTextService::ctrlHeld() {
    return (GetKeyState(VK_CONTROL) & 0x8000) != 0;
}

bool HazkeyTextService::shiftHeld() {
    return (GetKeyState(VK_SHIFT) & 0x8000) != 0;
}

bool HazkeyTextService::altHeld() {
    return (GetKeyState(VK_MENU) & 0x8000) != 0;
}

int HazkeyTextService::digitIndexForKey(WPARAM wParam) {
    // Top-row digits only: upstream defaultSelectionKeys are bare 1..9,0.
    switch (wParam) {
        case '1': case '2': case '3': case '4': case '5':
        case '6': case '7': case '8': case '9':
            return static_cast<int>(wParam - '1');
        case '0':
            return 9;
        default:
            return -1;
    }
}

int HazkeyTextService::conversionCharTypeForKey(WPARAM wParam) {
    // Matches HazkeyState::functionKeyHandler / GetComposingString CharType.
    switch (wParam) {
        case VK_F6:  return 0;  // HIRAGANA
        case VK_F7:  return 1;  // KATAKANA_FULL
        case VK_F8:  return 2;  // KATAKANA_HALF
        case VK_F9:  return 3;  // ALPHABET_FULL
        case VK_F10: return 4;  // ALPHABET_HALF
        default:     return -1;
    }
}

int HazkeyTextService::ctrlShortcutCharTypeForKey(WPARAM wParam) {
    // Matches HazkeyState::ctrlShortcutHandler.
    switch (wParam) {
        case 'U': return 0;  // Hiragana
        case 'I': return 1;  // KatakanaFullwidth
        case 'O': return 2;  // KatakanaHalfwidth
        case 'P': return 3;  // RawFullwidth
        case 'T': return 4;  // RawHalfwidth
        default:  return -1;
    }
}

bool HazkeyTextService::serverInputModeIsDirect() {
    Response response;
    if (!sendRequest(encodeGetCurrentInputMode(), response) ||
        !response.hasInputMode) {
        return false;
    }
    return response.inputModeIsDirect;
}

STDMETHODIMP HazkeyTextService::OnTestKeyDown(ITfContext* pic, WPARAM wParam,
                                              LPARAM lParam, BOOL* pfEaten) {
    *pfEaten = FALSE;
    if (!pic) return S_OK;

    // Shift is always eaten so we can report press/release to the server
    // (ModifierEvent) for direct-input mode. The shifted character keys still
    // arrive with correct keyboard state.
    if (isShiftKey(wParam)) {
        *pfEaten = TRUE;
        return S_OK;
    }

    WCHAR ch = charFromKey(wParam, lParam);
    bool printable = isPrintable(ch);
    bool ctrl = ctrlHeld();
    int conversionType = conversionCharTypeForKey(wParam);
    int shortcutType = ctrl ? ctrlShortcutCharTypeForKey(wParam) : -1;

    if (candidateMode_) {
        // Every key eaten here must have a handler in OnKeyDown.
        if (wParam == VK_UP || wParam == VK_DOWN || wParam == VK_TAB ||
            wParam == VK_SPACE || wParam == VK_LEFT || wParam == VK_RIGHT ||
            wParam == VK_PRIOR || wParam == VK_NEXT || wParam == VK_RETURN ||
            wParam == VK_ESCAPE || wParam == VK_BACK ||
            wParam == VK_CONVERT || conversionType >= 0 || shortcutType >= 0 ||
            (!ctrl && !shiftHeld() && digitIndexForKey(wParam) >= 0) || printable) {
            *pfEaten = TRUE;
        }
        return S_OK;
    }

    if (composing_) {
        if (printable || wParam == VK_BACK || wParam == VK_DELETE ||
            wParam == VK_RETURN || wParam == VK_ESCAPE || wParam == VK_SPACE ||
            wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_TAB ||
            wParam == VK_UP || wParam == VK_DOWN || wParam == VK_PRIOR ||
            wParam == VK_NEXT || wParam == VK_CONVERT ||
            wParam == VK_NONCONVERT || conversionType >= 0 || shortcutType >= 0 ||
            (altHeld() && !ctrl && digitIndexForKey(wParam) >= 0)) {
            *pfEaten = TRUE;
        }
        return S_OK;
    }

    if (printable) {
        *pfEaten = TRUE;
    }
    return S_OK;
}

STDMETHODIMP HazkeyTextService::OnKeyDown(ITfContext* pic, WPARAM wParam,
                                          LPARAM lParam, BOOL* pfEaten) {
    *pfEaten = FALSE;
    if (!pic) return S_OK;

    Response response;

    // Shift press -> ModifierEvent PRESS so the server can toggle
    // direct-input mode (upstream HazkeyState::keyEvent shift handling).
    if (isShiftKey(wParam)) {
        *pfEaten = TRUE;
        sendRequest(encodeModifierEvent(1 /* SHIFT */, 1 /* PRESS */), response);
        return S_OK;
    }

    bool ctrl = ctrlHeld();
    int conversionType = conversionCharTypeForKey(wParam);
    int shortcutType = ctrl ? ctrlShortcutCharTypeForKey(wParam) : -1;
    int directType = conversionType >= 0 ? conversionType : shortcutType;

    if (candidateMode_) {
        if (wParam == VK_UP || wParam == VK_DOWN) {
            *pfEaten = TRUE;
            CandidateWindow::instance().moveSelection(wParam == VK_UP ? -1 : 1);
            selectedCandidate_ = CandidateWindow::instance().selected();
            candidatePageIndex_ = CandidateWindow::instance().pageIndex();
            showCandidates(pic);
            return S_OK;
        }
        if (wParam == VK_TAB || wParam == VK_SPACE) {
            // Upstream: Tab/Space advance the candidate cursor (Shift reverses).
            *pfEaten = TRUE;
            int delta = shiftHeld() ? -1 : 1;
            CandidateWindow::instance().moveSelection(delta);
            selectedCandidate_ = CandidateWindow::instance().selected();
            candidatePageIndex_ = CandidateWindow::instance().pageIndex();
            showCandidates(pic);
            return S_OK;
        }
        if (wParam == VK_LEFT || wParam == VK_PRIOR) {
            *pfEaten = TRUE;
            pageCandidates(-1);
            return S_OK;
        }
        if (wParam == VK_RIGHT || wParam == VK_NEXT) {
            *pfEaten = TRUE;
            pageCandidates(1);
            return S_OK;
        }
        if (wParam == VK_RETURN) {
            *pfEaten = TRUE;
            commitCandidate(pic, selectedCandidate_);
            return S_OK;
        }
        if (wParam == VK_ESCAPE || wParam == VK_BACK) {
            // Back to the predict candidate list, like upstream
            // showPreeditCandidateList().
            *pfEaten = TRUE;
            candidateMode_ = false;
            queryCandidates(pic, true);
            return S_OK;
        }
        if (directType >= 0) {
            *pfEaten = TRUE;
            directCharactorConversion(pic, directType);
            return S_OK;
        }
        if (wParam == VK_CONVERT) {
            // Henkan while candidates are focused: refresh conversion
            // candidates and keep the list focused.
            *pfEaten = TRUE;
            queryCandidates(pic, false);
            candidatePageIndex_ = 0;
            selectedCandidate_ = 0;
            CandidateWindow::instance().select(0);
            showCandidates(pic);
            return S_OK;
        }
        if (!ctrl && !shiftHeld() && digitIndexForKey(wParam) >= 0) {
            // Upstream candidateKeyEvent: bare digits (and Alt+digits) select
            // the candidate at that position of the current page and commit.
            // Every digit is eaten, in or out of range, so the app never
            // inserts the literal digit while the candidate list is focused.
            *pfEaten = TRUE;
            int digit = digitIndexForKey(wParam);
            int global = candidatePageIndex_ * candidatePageSize_ + digit;
            if (global >= 0 && global < static_cast<int>(candidates_.size())) {
                commitCandidate(pic, global);
            }
            return S_OK;
        }
        // Printable input while the candidate list is focused: upstream
        // commits the current preedit, resets, then feeds the new character.
        WCHAR ch = charFromKey(wParam, lParam);
        if (isPrintable(ch)) {
            *pfEaten = TRUE;
            commitComposingAndReset(pic);
            inputCharacter(pic, ch);
        }
        return S_OK;
    }

    WCHAR ch = charFromKey(wParam, lParam);
    bool printable = isPrintable(ch);

    if (!composing_) {
        if (!printable) return S_OK;
        *pfEaten = TRUE;
        inputCharacter(pic, ch);
        return S_OK;
    }

    if (wParam == VK_ESCAPE) {
        *pfEaten = TRUE;
        runEditSession(pic, [this](TfEditCookie ec, ITfContext* ctx) {
            cancelComposition(ec, ctx);
        });
        Response resetResponse;
        sendRequest(encodeNewComposingText(), resetResponse);
        liveText_.clear();
        liveTextIndex_ = -1;
        cursorMoving_ = false;
        return S_OK;
    }
    if (wParam == VK_RETURN) {
        *pfEaten = TRUE;
        // Commit the displayed preedit (live_text when present) like
        // HazkeyPreedit::commitPreedit, then complete the live prefix if any.
        std::wstring text = liveText_.empty() ? preedit_ : liveText_;
        if (liveTextIndex_ >= 0) {
            sendRequest(encodePrefixComplete(liveTextIndex_), response);
        }
        runEditSession(pic, [this, text](TfEditCookie ec, ITfContext* ctx) {
            endComposition(ec, ctx);
            commitText(ec, ctx, text);
        });
        Response resetResponse;
        sendRequest(encodeNewComposingText(), resetResponse);
        preedit_.clear();
        liveText_.clear();
        liveTextIndex_ = -1;
        candidates_.clear();
        selectedCandidate_ = 0;
        candidateMode_ = false;
        directConversionMode_ = false;
        cursorMoving_ = false;
        CandidateWindow::instance().hide();
        return S_OK;
    }
    if (wParam == VK_BACK) {
        *pfEaten = TRUE;
        sendRequest(encodeDeleteLeft(), response);
        refreshPreedit(pic);
        queryCandidates(pic, true);
        return S_OK;
    }
    if (wParam == VK_DELETE) {
        *pfEaten = TRUE;
        sendRequest(encodeDeleteRight(), response);
        refreshPreedit(pic);
        queryCandidates(pic, true);
        return S_OK;
    }
    if (wParam == VK_SPACE) {
        *pfEaten = TRUE;
        if (!directConversionMode_ && shiftHeld() &&
            !serverInputModeIsDirect()) {
            // Shift+Space inserts a literal space (upstream preeditKeyEvent).
            sendRequest(encodeInputChar(L" "), response);
            refreshPreedit(pic);
            queryCandidates(pic, true);
            return S_OK;
        }
        // Space requests the real conversion candidates (is_suggest=false),
        // fixing the previously unreachable kana->kanji path.
        queryCandidates(pic, false);
        enterCandidateMode(pic, true);
        return S_OK;
    }
    if (wParam == VK_TAB || wParam == VK_UP || wParam == VK_DOWN) {
        // Focus the predict candidate list (upstream preeditKeyEvent).
        *pfEaten = TRUE;
        bool hadCandidates = !candidates_.empty();
        if (!hadCandidates) {
            queryCandidates(pic, false);
        }
        // nonPredict is true only when we just fetched conversion candidates.
        enterCandidateMode(pic, !hadCandidates);
        return S_OK;
    }
    if (wParam == VK_LEFT || wParam == VK_RIGHT) {
        *pfEaten = TRUE;
        // Upstream only moves right after the cursor has moved left once.
        if (wParam == VK_LEFT || cursorMoving_) {
            if (wParam == VK_LEFT) cursorMoving_ = true;
            sendRequest(encodeMoveCursor(wParam == VK_LEFT ? -1 : 1), response);
            refreshPreedit(pic);
        }
        return S_OK;
    }
    if (wParam == VK_PRIOR || wParam == VK_NEXT) {
        // Page keys have no meaning outside candidate mode; upstream eats
        // them without action.
        *pfEaten = TRUE;
        return S_OK;
    }
    if (wParam == VK_CONVERT) {
        // Henkan: show conversion candidates, like Space.
        *pfEaten = TRUE;
        queryCandidates(pic, false);
        enterCandidateMode(pic, true);
        return S_OK;
    }
    if (wParam == VK_NONCONVERT) {
        // Muhenkan: cancel the composition, like Escape.
        *pfEaten = TRUE;
        runEditSession(pic, [this](TfEditCookie ec, ITfContext* ctx) {
            cancelComposition(ec, ctx);
        });
        Response resetResponse;
        sendRequest(encodeNewComposingText(), resetResponse);
        liveText_.clear();
        liveTextIndex_ = -1;
        cursorMoving_ = false;
        return S_OK;
    }
    if (altHeld() && !ctrl && digitIndexForKey(wParam) >= 0) {
        // Upstream preeditKeyEvent: Alt+digit picks from the predict list.
        // The key is eaten even when the index is out of range, like the
        // upstream filterAndAccept fallthrough.
        *pfEaten = TRUE;
        int digit = digitIndexForKey(wParam);
        if (digit < candidatePageSize_ && digit < static_cast<int>(candidates_.size())) {
            commitCandidate(pic, digit);
        }
        return S_OK;
    }
    if (directType >= 0) {
        *pfEaten = TRUE;
        directCharactorConversion(pic, directType);
        return S_OK;
    }
    if (printable) {
        *pfEaten = TRUE;
        inputCharacter(pic, ch);
        return S_OK;
    }
    return S_OK;
}

STDMETHODIMP HazkeyTextService::OnTestKeyUp(ITfContext* pic, WPARAM wParam,
                                             LPARAM lParam, BOOL* pfEaten) {
    *pfEaten = FALSE;
    if (pic && isShiftKey(wParam)) {
        // Must match OnTestKeyDown so OnKeyUp is invoked for the release.
        *pfEaten = TRUE;
    }
    return S_OK;
}

STDMETHODIMP HazkeyTextService::OnKeyUp(ITfContext* pic, WPARAM wParam,
                                        LPARAM lParam, BOOL* pfEaten) {
    *pfEaten = FALSE;
    if (!pic || !isShiftKey(wParam)) return S_OK;
    *pfEaten = TRUE;
    Response response;
    sendRequest(encodeModifierEvent(1 /* SHIFT */, 2 /* RELEASE */), response);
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
        activeContext_ = nullptr;
        composing_ = false;
        candidateMode_ = false;
        CandidateWindow::instance().hide();
    }
    return S_OK;
}

}  // namespace hazkey_win
