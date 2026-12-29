#pragma once
#include "../ui/Canvas.h"
#include <string>

// Napisy: okno i nazwy plikow w UTF-16, moduly i kartridze w zwyklym ASCII.
inline std::wstring wide(const std::string& s, UINT page = CP_UTF8) {
    std::wstring out(static_cast<size_t>(MultiByteToWideChar(page, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(page, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()));
    return out;
}
inline std::string utf8(const std::wstring& s) {
    std::string out(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
    return out;
}
inline std::string ascii(const std::wstring& s) { // litery bez ogonkow, reszta jako ?
    std::string out;
    std::wstring parts(s.size() * 4 + 4, L'\0');
    parts.resize(s.empty() ? 0 : static_cast<size_t>(std::max(0, FoldStringW(MAP_COMPOSITE, s.data(), static_cast<int>(s.size()), parts.data(), static_cast<int>(parts.size())))));
    for (const wchar_t c : parts) {
        if (c >= 0x300 && c < 0x370) continue;
        if (c == L'\u0142' || c == L'\u0141') out += c == L'\u0142' ? 'l' : 'L';
        else if (c == L'\u2013' || c == L'\u2014') out += '-';
        else if (c == L'\u2018' || c == L'\u2019') out += '\'';
        else out += c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '?';
    }
    return out;
}
