#pragma once

#include <windows.h>

#include <vector>

namespace hazkey_win {

class CandidateWindow {
public:
    static CandidateWindow& instance();

    void create(HINSTANCE instance);
    void destroy();

    void show(const std::vector<std::wstring>& items, int selected,
              const RECT& anchor, HWND foreground);
    void hide();
    void moveSelection(int delta);
    void select(int index);

    bool visible() const { return visible_; }
    int selected() const { return selected_; }
    size_t count() const { return items_.size(); }

    CandidateWindow(const CandidateWindow&) = delete;
    CandidateWindow& operator=(const CandidateWindow&) = delete;

private:
    CandidateWindow() = default;
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

    HWND hwnd_ = nullptr;
    HINSTANCE instance_ = nullptr;
    HFONT font_ = nullptr;
    std::vector<std::wstring> items_;
    int selected_ = 0;
    bool visible_ = false;
};

}  // namespace hazkey_win
