#include "HazkeyProtocol.h"

#include <windows.h>

#include <cstring>
#include <limits>
#include <string_view>

namespace hazkey_win {
namespace {

void putVarint(std::string& out, uint64_t value) {
    while (value >= 0x80) {
        out.push_back(static_cast<char>((value & 0x7f) | 0x80));
        value >>= 7;
    }
    out.push_back(static_cast<char>(value));
}

void putTag(std::string& out, uint32_t field, uint32_t wireType) {
    putVarint(out, (static_cast<uint64_t>(field) << 3) | wireType);
}

void putVarintField(std::string& out, uint32_t field, uint64_t value) {
    putTag(out, field, 0);
    putVarint(out, value);
}

void putBytes(std::string& out, const std::string& value) {
    putVarint(out, value.size());
    out.append(value);
}

void putBytesField(std::string& out, uint32_t field, const std::string& value) {
    putTag(out, field, 2);
    putBytes(out, value);
}

std::string message(std::string payload) {
    std::string out;
    putBytes(out, payload);
    return out;
}

class Reader {
public:
    Reader(const std::string& data) : data_(data) {}

    bool readVarint(uint64_t& value) {
        value = 0;
        unsigned shift = 0;
        while (pos_ < data_.size() && shift < 64) {
            uint8_t byte = static_cast<uint8_t>(data_[pos_++]);
            value |= static_cast<uint64_t>(byte & 0x7f) << shift;
            if ((byte & 0x80) == 0) return true;
            shift += 7;
        }
        return false;
    }

    bool readTag(uint32_t& field, uint32_t& wireType) {
        uint64_t tag = 0;
        if (!readVarint(tag) || tag == 0) return false;
        field = static_cast<uint32_t>(tag >> 3);
        wireType = static_cast<uint32_t>(tag & 7);
        return field != 0;
    }

    bool readBytes(std::string& value) {
        uint64_t length = 0;
        if (!readVarint(length)) return false;
        if (length > data_.size() - pos_) return false;
        value.assign(data_.data() + pos_, static_cast<size_t>(length));
        pos_ += static_cast<size_t>(length);
        return true;
    }

    void skip(uint32_t wireType) {
        switch (wireType) {
            case 0: {
                uint64_t ignored = 0;
                readVarint(ignored);
                break;
            }
            case 1:
                pos_ += 8;
                break;
            case 2: {
                std::string ignored;
                readBytes(ignored);
                break;
            }
            case 5:
                pos_ += 4;
                break;
            default:
                pos_ = data_.size();
                break;
        }
        if (pos_ > data_.size()) pos_ = data_.size();
    }

    bool eof() const { return pos_ >= data_.size(); }

private:
    const std::string& data_;
    size_t pos_ = 0;
};

std::string encodeStringField(uint32_t field, const std::string& value) {
    std::string out;
    putBytesField(out, field, value);
    return out;
}

}  // namespace

std::string toUtf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                   nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                        out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring fromUtf8(const std::string& utf8) {
    if (utf8.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                                   nullptr, 0);
    std::wstring out(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                        out.data(), size);
    return out;
}

std::string encodeNewComposingText() {
    std::string payload;
    putBytesField(payload, 1, message(""));
    return payload;
}

std::string encodeSetContext(const std::wstring& context, int32_t anchor) {
    std::string inner;
    putBytesField(inner, 1, toUtf8(context));
    putVarintField(inner, 2, static_cast<uint64_t>(anchor));
    std::string out;
    putBytesField(out, 2, message(inner));
    return out;
}

std::string encodeInputChar(const std::wstring& text) {
    std::string inner = encodeStringField(1, toUtf8(text));
    std::string out;
    putBytesField(out, 3, message(inner));
    return out;
}

std::string encodeDeleteLeft() {
    std::string out;
    putBytesField(out, 7, message(""));
    return out;
}

std::string encodeDeleteRight() {
    std::string out;
    putBytesField(out, 8, message(""));
    return out;
}

std::string encodePrefixComplete(int32_t index) {
    std::string inner;
    putVarintField(inner, 1, static_cast<uint64_t>(index));
    std::string out;
    putBytesField(out, 6, message(inner));
    return out;
}

std::string encodeMoveCursor(int32_t offset) {
    std::string inner;
    putVarintField(inner, 1, static_cast<uint64_t>(offset));
    std::string out;
    putBytesField(out, 5, message(inner));
    return out;
}

std::string encodeGetCandidates(bool isSuggest) {
    std::string inner;
    putVarintField(inner, 1, isSuggest ? 1 : 0);
    std::string out;
    putBytesField(out, 11, message(inner));
    return out;
}

std::string encodeGetComposingString(int32_t charType, const std::wstring& currentPreedit) {
    std::string inner;
    putVarintField(inner, 1, static_cast<uint64_t>(charType));
    putBytesField(inner, 2, toUtf8(currentPreedit));
    std::string out;
    putBytesField(out, 9, message(inner));
    return out;
}

std::string encodeGetHiraganaWithCursor() {
    std::string out;
    putBytesField(out, 10, message(""));
    return out;
}

std::string encodeGetCurrentInputMode() {
    std::string out;
    putBytesField(out, 12, message(""));
    return out;
}

std::string encodeModifierEvent(int32_t modifierType, int32_t eventType) {
    std::string inner;
    putVarintField(inner, 1, static_cast<uint64_t>(modifierType));
    putVarintField(inner, 2, static_cast<uint64_t>(eventType));
    std::string out;
    putBytesField(out, 4, message(inner));
    return out;
}

std::string encodeGetConfig() {
    std::string inner;
    std::string out;
    putBytesField(out, 100, message(inner));
    return out;
}

std::string encodeSaveLearningData() {
    std::string out;
    putBytesField(out, 13, message(""));
    return out;
}

Response decodeResponse(const std::string& bytes) {
    Response response;
    Reader reader(bytes);
    while (!reader.eof()) {
        uint32_t field = 0;
        uint32_t wireType = 0;
        if (!reader.readTag(field, wireType)) break;
        switch (field) {
            case 1: {
                uint64_t value = 0;
                if (reader.readVarint(value)) response.status = static_cast<int32_t>(value);
                break;
            }
            case 2: {
                std::string value;
                if (reader.readBytes(value)) response.errorMessage = std::move(value);
                break;
            }
            case 3: {
                std::string value;
                if (reader.readBytes(value)) {
                    response.hasText = true;
                    response.text = fromUtf8(value);
                }
                break;
            }
            case 4: {
                std::string value;
                if (!reader.readBytes(value)) break;
                response.hasCandidates = true;
                Reader candidates(value);
                while (!candidates.eof()) {
                    uint32_t cf = 0;
                    uint32_t cw = 0;
                    if (!candidates.readTag(cf, cw)) break;
                    if (cf == 1 && cw == 2) {
                        std::string candidateBytes;
                        if (!candidates.readBytes(candidateBytes)) break;
                        Candidate candidate;
                        Reader cr(candidateBytes);
                        while (!cr.eof()) {
                            uint32_t ff = 0;
                            uint32_t fw = 0;
                            if (!cr.readTag(ff, fw)) break;
                            std::string text;
                            if (ff == 1 && fw == 2 && cr.readBytes(text)) {
                                // Keep the raw UTF-8; consumers convert with
                                // fromUtf8 (candidate.text is std::string).
                                candidate.text = text;
                            } else if (ff == 2 && fw == 2 && cr.readBytes(text)) {
                                candidate.subHiragana = text;
                            } else {
                                cr.skip(fw);
                            }
                        }
                        response.candidates.candidates.push_back(std::move(candidate));
                    } else if (cf == 2 && cw == 2) {
                        std::string value2;
                        if (candidates.readBytes(value2)) {
                            response.candidates.liveText = value2;
                        }
                    } else if (cf == 3 && cw == 0) {
                        uint64_t v = 0;
                        if (candidates.readVarint(v)) {
                            response.candidates.liveTextIndex = static_cast<int32_t>(v);
                        }
                    } else if (cf == 4 && cw == 0) {
                        uint64_t v = 0;
                        if (candidates.readVarint(v)) {
                            response.candidates.pageSize = static_cast<int32_t>(v);
                        }
                    } else {
                        candidates.skip(cw);
                    }
                }
                break;
            }
            case 5: {
                std::string value;
                if (!reader.readBytes(value)) break;
                response.hasTextWithCursor = true;
                Reader twc(value);
                while (!twc.eof()) {
                    uint32_t tf = 0;
                    uint32_t tw = 0;
                    if (!twc.readTag(tf, tw)) break;
                    std::string text;
                    if (tw != 2 || !twc.readBytes(text)) {
                        twc.skip(tw);
                        continue;
                    }
                    if (tf == 1) response.textWithCursor.beforeCursor = fromUtf8(text);
                    else if (tf == 2) response.textWithCursor.onCursor = fromUtf8(text);
                    else if (tf == 3) response.textWithCursor.afterCursor = fromUtf8(text);
                }
                break;
            }
            case 6: {
                // CurrentInputModeInfo { InputMode input_mode = 1; }
                // DIRECT = 1 per protocol/commands.proto.
                std::string value;
                if (!reader.readBytes(value)) break;
                response.hasInputMode = true;
                Reader mode(value);
                uint32_t mf = 0;
                uint32_t mw = 0;
                uint64_t mv = 0;
                if (mode.readTag(mf, mw) && mf == 1 && mw == 0 &&
                    mode.readVarint(mv)) {
                    response.inputModeIsDirect = (mv == 1);
                }
                break;
            }
            default:
                reader.skip(wireType);
                break;
        }
    }
    return response;
}

}  // namespace hazkey_win
