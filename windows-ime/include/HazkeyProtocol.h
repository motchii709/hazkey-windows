#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace hazkey_win {

// protocol/*.proto と同じフィールド番号を使う最小限の protobuf 実装。
// libprotobuf への依存を避けるため、必要な型だけをエンコード/デコードする。

std::string toUtf8(const std::wstring& wide);
std::wstring fromUtf8(const std::string& utf8);

std::string encodeNewComposingText();
std::string encodeSetContext(const std::wstring& context, int32_t anchor);
std::string encodeInputChar(const std::wstring& text);
std::string encodeDeleteLeft();
std::string encodeDeleteRight();
std::string encodePrefixComplete(int32_t index);
std::string encodeMoveCursor(int32_t offset);
std::string encodeGetCandidates(bool isSuggest);
std::string encodeGetComposingString(int32_t charType, const std::wstring& currentPreedit);
std::string encodeGetHiraganaWithCursor();
std::string encodeGetCurrentInputMode();
std::string encodeModifierEvent(int32_t modifierType, int32_t eventType);
std::string encodeGetConfig();
std::string encodeSaveLearningData();

struct Candidate {
    std::string text;
    std::string subHiragana;
};

struct CandidatesResult {
    std::vector<Candidate> candidates;
    std::string liveText;
    int32_t liveTextIndex = 0;
    int32_t pageSize = 0;
};

struct TextWithCursor {
    std::wstring beforeCursor;
    std::wstring onCursor;
    std::wstring afterCursor;
};

struct Response {
    int32_t status = 0;
    std::string errorMessage;
    bool hasText = false;
    std::wstring text;
    bool hasCandidates = false;
    CandidatesResult candidates;
    bool hasTextWithCursor = false;
    TextWithCursor textWithCursor;
    bool hasInputMode = false;
    bool inputModeIsDirect = false;
};

Response decodeResponse(const std::string& bytes);

}  // namespace hazkey_win
