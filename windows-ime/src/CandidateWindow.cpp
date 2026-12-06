#include "CandidateWindow.h"

#include <algorithm>

namespace hazkey_win {

namespace {
constexpr const wchar_t* kWindowClass = L"HazkeyCandidateWindow";
constexpr int kItemHeight = 26;
constexpr int kPadding = 6;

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
            for (size_t i = 0; i < window.items_.size(); ++i) {
                RECT row = {client.left + kPadding,
                            client.top + kPadding + static_cast<int>(i) * kItemHeight,
                            client.right - kPadding,
                            client.top + kPadding + static_cast<int>(i + 1) * kItemHeight};
                if (static_cast<int>(i) == window.selected_) {
                    HBRUSH highlight = CreateSolidBrush(RGB(0, 96, 200));
                    FillRect(dc, &row, highlight);
                    DeleteObject(highlight);
                    SetTextColor(dc, RGB(255, 255, 255));
                } else {
                    SetTextColor(dc, RGB(32, 32, 32));
                }
                SetBkMode(dc, TRANSPARENT);
                DrawTextW(dc, window.items_[i].c_str(), -1, &row,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
            if (oldFont) SelectObject(dc, oldFont);
            EndPaint(hwnd, &paint);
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
    if (!hwnd_) return;
    items_ = items;
    selected_ = std::clamp(selected, 0, static_cast<int>(items_.size()) - 1);
    if (items_.empty()) {
        hide();
        return;
    }

    int width = 160;
    HDC dc = GetDC(hwnd_);
    HFONT oldFont = font_ ? static_cast<HFONT>(SelectObject(dc, font_)) : nullptr;
    for (const auto& item : items_) {
        SIZE size = {};
        GetTextExtentPoint32W(dc, item.c_str(), static_cast<int>(item.size()), &size);
        width = std::max(width, size.cx + kPadding * 2 + 8);
    }
    if (oldFont) SelectObject(dc, oldFont);
    ReleaseDC(hwnd_, dc);

    int height = static_cast<int>(items_.size()) * kItemHeight + kPadding * 2;
    RECT workArea = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    width = std::min(width, workArea.right - workArea.left);
    height = std::min(height, workArea.bottom - workArea.top);

    int x = anchor.right;
    if (x + width > workArea.right) x = anchor.left - width;
    x = std::clamp(x, workArea.left, workArea.right - width);
    int y = anchor.bottom;
    if (y + height > workArea.bottom) y = anchor.top - height;
    y = std::clamp(y, workArea.top, workArea.bottom - height);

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
    int next = (selected_ + delta + static_cast<int>(items_.size())) %
               static_cast<int>(items_.size());
    if (next != selected_) {
        selected_ = next;
        InvalidateRect(hwnd_, nullptr, TRUE);
    }
}

void CandidateWindow::select(int index) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    if (index != selected_) {
        selected_ = index;
        InvalidateRect(hwnd_, nullptr, TRUE);
    }
}

}  // namespace hazkey_win
