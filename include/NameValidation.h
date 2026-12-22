#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// Project names use UTF-8; comparisons are ASCII-case-insensitive, preserving
// the historical behavior for non-ASCII bytes without corrupting their encoding.
namespace NameValidation {
inline char foldAscii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}
struct FoldedLess {
    using is_transparent = void; // std::map heterogeneous lookup with string_view, no allocation
    bool operator()(std::string_view a, std::string_view b) const noexcept {
        const std::size_t common = a.size() < b.size() ? a.size() : b.size();
        for (std::size_t i = 0; i < common; ++i) {
            const char x = foldAscii(a[i]), y = foldAscii(b[i]);
            if (x != y) return x < y;
        }
        return a.size() < b.size();
    }
};
inline bool equalFolded(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (foldAscii(a[i]) != foldAscii(b[i])) return false;
    return true;
}
inline std::string fold(std::string_view text) {
    std::string result(text);
    for (char& c : result) c = foldAscii(c);
    return result;
}
inline bool validUtf8(std::string_view text) noexcept {
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) { ++i; continue; }
        std::size_t more = 0;
        unsigned int code = 0;
        unsigned int minimum = 0;
        if (c >= 0xC2 && c <= 0xDF) { more = 1; code = c & 0x1F; minimum = 0x80; }
        else if (c >= 0xE0 && c <= 0xEF) { more = 2; code = c & 0x0F; minimum = 0x800; }
        else if (c >= 0xF0 && c <= 0xF4) { more = 3; code = c & 0x07; minimum = 0x10000; }
        else return false;
        if (more >= text.size() - i) return false;
        for (std::size_t j = 1; j <= more; ++j) {
            const auto part = static_cast<unsigned char>(text[i + j]);
            if ((part & 0xC0) != 0x80) return false;
            code = (code << 6) | (part & 0x3F);
        }
        if (code < minimum || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return false;
        i += more + 1;
    }
    return true;
}
inline std::string truncate(std::string_view text, std::size_t maxBytes) {
    if (text.size() <= maxBytes) return std::string(text);
    std::size_t cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
    return std::string(text.substr(0, cut));
}
inline bool validName(std::string_view name) noexcept {
    if (name.empty() || name.size() > 128 || !validUtf8(name)) return false;
    for (char ch : name) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 32 || c == 127) return false;
    }
    return true;
}
} // namespace NameValidation
