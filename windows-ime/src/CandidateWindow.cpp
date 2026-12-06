#include "CandidateWindow.h"

#include <algorithm>

namespace hazkey_win {

namespace {
constexpr const wchar_t* kWindowClass = L"HazkeyCandidateWindow";
constexpr int kItemHeight = 26;
constexpr int kFooterHeight = 22;
constexpr int kPadding = 6;
constexpr int kLabelWidth = 16;
// Upstream defaultSelectionKeys has 10 entries; labels are shown only while
// every visible row maps to one of them.
constexpr int kMaxLabeledRows = 10;

bool classRegistered = false;
}  // namespace

CandidateWindow& CandidateWindow::instance() {
    static CandidateWindow window;
    return window;
}

void CandidateWindow::create(HINSTANCE instance) {
    if (hwnd_) return;
    instance_ = instance;
    if (!classRegistered) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = windowProc;
        wc.hInstance = instance;
        wc.lpszClassName = kWindowClass;
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        RegisterClassW(&wc);
        classRegistered = true;
    }

    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                            kWindowClass, L"Hazkey", WS_POPUP,
                            0, 0, 1, 1, nullptr, nullptr, instance, nullptr);
    font_ = CreateFontW(18, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                        SHIFTJIS_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Yu Gothic UI");
    ShowWindow(hwnd_, SW_HIDE);
}

void CandidateWindow::destroy() {
    if (font_) DeleteObject(font_);
    font_ = nullptr;
    if (hwnd_) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
}

int CandidateWindow::effectivePageSize() const {
    if (pageSize_ > 0) return pageSize_;
    return static_cast<int>(items_.size());
}

int CandidateWindow::pageStart() const {
    if (items_.empty()) return 0;
    return std::clamp(pageIndex_, 0, pageCount() - 1) * effectivePageSize();
}

int CandidateWindow::pageCount() const {
    if (items_.empty()) return 0;
    const int size = effectivePageSize();
    if (size <= 0) return 1;
    return (static_cast<int>(items_.size()) + size - 1) / size;
}

LRESULT CALLBACK CandidateWindow::windowProc(HWND hwnd, UINT message,
                                             WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT paint = {};
            HDC dc = BeginPaint(hwnd, &paint);
            auto& window = instance();
            RECT client = {};
            GetClientRect(hwnd, &client);
            FillRect(dc, &client, reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1));

            HFONT oldFont = nullptr;
            if (window.font_) oldFont = static_cast<HFONT>(SelectObject(dc, window.font_));
            const int pageStart = window.pageStart();
            const int pageSize = window.effectivePageSize();
            const bool showLabels = pageSize <= kMaxLabeledRows;
            const int pageEnd = std::min(pageStart + pageSize,
                                         static_cast<int>(window.items_.size()));
            for (int i = pageStart; i < pageEnd; ++i) {
                const int row = i - pageStart;
                RECT item = {client.left + kPadding + (showLabels ? kLabelWidth : 0),
                             client.top + kPadding + row * kItemHeight,
                             client.right - kPadding,
                             client.top + kPadding + (row + 1) * kItemHeight};
                const bool isSelected = (i == window.selected_);
                if (isSelected) {
                    RECT rowRect = {client.left + kPadding,
                                    item.top, client.right - kPadding, item.bottom};
                    HBRUSH highlight = CreateSolidBrush(RGB(0, 96, 200));
                    FillRect(dc, &rowRect, highlight);
                    DeleteObject(highlight);
                    SetTextColor(dc, RGB(255, 255, 255));
                } else {
                    SetTextColor(dc, RGB(32, 32, 32));
                }
                SetBkMode(dc, TRANSPARENT);
                if (showLabels) {
                    // Selection-key label, like the fcitx5 classic UI.
                    const wchar_t label =
                        row < 9 ? static_cast<wchar_t>(L'1' + row) : L'0';
                    RECT labelRect = {client.left + kPadding, item.top,
                                      client.left + kPadding + kLabelWidth,
                                      item.bottom};
                    SetTextColor(dc, isSelected ? RGB(255, 255, 255) : RGB(96, 96, 96));
                    DrawTextW(dc, &label, 1, &labelRect,
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                    SetTextColor(dc, isSelected ? RGB(255, 255, 255) : RGB(32, 32, 32));
                }
                DrawTextW(dc, window.items_[static_cast<size_t>(i)].c_str(), -1, &item,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
            if (window.pageCount() > 1) {
                const std::wstring indicator = L"[" +
                    std::to_wstring(window.pageIndex_ + 1) + L"/" +
                    std::to_wstring(window.pageCount()) + L"]";
                RECT footer = {client.left + kPadding,
                               client.bottom - kFooterHeight,
                               client.right - kPadding,
                               client.bottom};
                SetTextColor(dc, RGB(96, 96, 96));
                SetBkMode(dc, TRANSPARENT);
                DrawTextW(dc, indicator.c_str(), -1, &footer,
                          DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }
            if (oldFont) SelectObject(dc, oldFont);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            auto& window = instance();
            const int y = static_cast<short>(HIWORD(lParam));
            const int rows = window.effectivePageSize();
            const int itemsHeight = std::min(rows,
                static_cast<int>(window.items_.size()) - window.pageStart()) * kItemHeight;
            if (y >= kPadding && y < kPadding + itemsHeight) {
                const int row = (y - kPadding) / kItemHeight;
                const int index = window.pageStart() + row;
                if (index >= 0 && index < static_cast<int>(window.items_.size()) &&
                    window.onSelect_) {
                    window.onSelect_(index);
                }
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            auto& window = instance();
            const short delta = static_cast<short>(HIWORD(wParam));
            if (delta > 0) {
                window.setPage(window.pageIndex_ - 1);
            } else if (delta < 0) {
                window.setPage(window.pageIndex_ + 1);
            }
            return 0;
        }
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        default:
            return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

void CandidateWindow::show(const std::vector<std::wstring>& items, int selected,
                           const RECT& anchor, HWND foreground) {
    show(items, selected, anchor, foreground,
         static_cast<int>(items.size()), 0);
}

void CandidateWindow::show(const std::vector<std::wstring>& items, int selected,
                           const RECT& anchor, HWND foreground,
                           int pageSize, int pageIndex) {
    if (!hwnd_) return;
    items_ = items;
    pageSize_ = pageSize > 0 ? pageSize : static_cast<int>(items_.size());
    if (items_.empty()) {
        hide();
        return;
    }
    selected_ = std::clamp(selected, 0, static_cast<int>(items_.size()) - 1);
    pageIndex_ = std::clamp(pageIndex, 0, pageCount() - 1);

    int width = 160;
    HDC dc = GetDC(hwnd_);
    HFONT oldFont = font_ ? static_cast<HFONT>(SelectObject(dc, font_)) : nullptr;
    const int pageStart = this->pageStart();
    const int pageEnd = std::min(pageStart + effectivePageSize(),
                                 static_cast<int>(items_.size()));
    const int gutter = effectivePageSize() <= kMaxLabeledRows ? kLabelWidth : 0;
    for (int i = pageStart; i < pageEnd; ++i) {
        SIZE size = {};
        GetTextExtentPoint32W(dc, items_[static_cast<size_t>(i)].c_str(),
                              static_cast<int>(items_[static_cast<size_t>(i)].size()), &size);
        width = std::max(width, static_cast<int>(size.cx) + kPadding * 2 + gutter + 8);
    }
    if (oldFont) SelectObject(dc, oldFont);
    ReleaseDC(hwnd_, dc);

    const int rows = pageEnd - pageStart;
    int height = rows * kItemHeight + kPadding * 2 +
                 (pageCount() > 1 ? kFooterHeight : 0);
    RECT workArea = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    width = std::min(width, static_cast<int>(workArea.right - workArea.left));
    height = std::min(height, static_cast<int>(workArea.bottom - workArea.top));

    int x = anchor.right;
    if (x + width > workArea.right) x = anchor.left - width;
    x = std::clamp(x, static_cast<int>(workArea.left),
                   static_cast<int>(workArea.right) - width);
    int y = anchor.bottom;
    if (y + height > workArea.bottom) y = anchor.top - height;
    y = std::clamp(y, static_cast<int>(workArea.top),
                   static_cast<int>(workArea.bottom) - height);

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (foreground) {
        SetWindowLongPtrW(hwnd_, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(foreground));
    }
    InvalidateRect(hwnd_, nullptr, TRUE);
    visible_ = true;
}

void CandidateWindow::hide() {
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
    items_.clear();
}

void CandidateWindow::moveSelection(int delta) {
    if (items_.empty()) return;
    const int next = (selected_ + delta + static_cast<int>(items_.size())) %
                     static_cast<int>(items_.size());
    if (next != selected_) {
        selected_ = next;
        pageIndex_ = selected_ / effectivePageSize();
        InvalidateRect(hwnd_, nullptr, TRUE);
    }
}

void CandidateWindow::select(int index) {
    if (items_.empty()) return;
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    const int page = index / effectivePageSize();
    if (index != selected_ || page != pageIndex_) {
        selected_ = index;
        pageIndex_ = page;
        InvalidateRect(hwnd_, nullptr, TRUE);
    }
}

void CandidateWindow::setPage(int pageIndex) {
    const int count = pageCount();
    if (count <= 0) return;
    const int next = std::clamp(pageIndex, 0, count - 1);
    if (next != pageIndex_) {
        pageIndex_ = next;
        InvalidateRect(hwnd_, nullptr, TRUE);
    }
}

void CandidateWindow::setOnSelect(std::function<void(int)> callback) {
    onSelect_ = std::move(callback);
}

}  // namespace hazkey_win
