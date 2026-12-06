#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace hazkey_win {

class CandidateWindow {
public:
    static CandidateWindow& instance();

    void create(HINSTANCE instance);
    void destroy();

    void show(const std::vector<std::wstring>& items, int selected,
              const RECT& anchor, HWND foreground);
    void show(const std::vector<std::wstring>& items, int selected,
              const RECT& anchor, HWND foreground, int pageSize, int pageIndex);
    void hide();
    void moveSelection(int delta);
    void select(int index);
    void setPage(int pageIndex);
    void setOnSelect(std::function<void(int)> callback);

    bool visible() const { return visible_; }
    int selected() const { return selected_; }
    size_t count() const { return items_.size(); }
    int pageSize() const { return pageSize_; }
    int pageIndex() const { return pageIndex_; }
    int pageCount() const;

    CandidateWindow(const CandidateWindow&) = delete;
    CandidateWindow& operator=(const CandidateWindow&) = delete;

private:
    CandidateWindow() = default;
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    int effectivePageSize() const;
    int pageStart() const;

    HWND hwnd_ = nullptr;
    HINSTANCE instance_ = nullptr;
    HFONT font_ = nullptr;
    std::vector<std::wstring> items_;
    int selected_ = 0;
    int pageSize_ = 0;
    int pageIndex_ = 0;
    bool visible_ = false;
    std::function<void(int)> onSelect_;
};

}  // namespace hazkey_win
