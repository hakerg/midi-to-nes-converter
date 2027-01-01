#pragma once
#include "Text.h"
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <span>
#include <stdexcept>
#include <vector>

// ============================================================================
// Zapis dzwieku: WAV wprost, a MP3, FLAC i OGG przez program ffmpeg, jesli jest w PATH albo obok eksportera.
// ============================================================================
namespace audio {

struct Tags { std::wstring title, artist, copyright; };

inline std::filesystem::path findFfmpeg() {
    std::array<wchar_t, 32768> found{};
    std::array<wchar_t, 32768> self{};
    GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size()));
    std::wstring where = std::filesystem::path(self.data()).parent_path().wstring();
    if (const DWORD n = GetEnvironmentVariableW(L"PATH", nullptr, 0)) {
        std::wstring path(n, L'\0');
        path.resize(GetEnvironmentVariableW(L"PATH", path.data(), n));
        where += L";" + path;
    }
    return SearchPathW(where.c_str(), L"ffmpeg.exe", nullptr, static_cast<DWORD>(found.size()), found.data(), nullptr) ? std::filesystem::path(found.data()) : std::filesystem::path();
}

inline int32_t sample24(float x) { return static_cast<int32_t>(std::lround(std::clamp(x, -1.0f, 1.0f) * 8388607.0f)); }

inline std::vector<uint8_t> wav(std::span<const float> x, int rate) { // 24 bity, mono
    const auto bytes = static_cast<uint32_t>(x.size() * 3);
    std::vector<uint8_t> out;
    out.reserve(44 + bytes + 1);
    const auto put = [&](uint32_t v, int n) { for (int i = 0; i < n; i++) out.push_back(static_cast<uint8_t>(v >> 8 * i)); };
    const auto text = [&](const char* s) { out.insert(out.end(), s, s + 4); };
    text("RIFF"), put(36 + bytes + bytes % 2, 4), text("WAVE"), text("fmt "), put(16, 4), put(1, 2), put(1, 2);
    put(static_cast<uint32_t>(rate), 4), put(static_cast<uint32_t>(rate) * 3, 4), put(3, 2), put(24, 2), text("data"), put(bytes, 4);
    for (const float v : x) put(static_cast<uint32_t>(sample24(v)), 3);
    if (bytes % 2) out.push_back(0);
    return out;
}

inline void writeWav(const std::filesystem::path& path, std::span<const float> x, int rate) {
    const auto out = wav(x, rate);
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!f.flush()) throw std::runtime_error("cannot write the file");
}

// Argument wiersza polecen w cudzyslowie wedlug zasad CommandLineToArgvW.
inline std::wstring quoted(const std::wstring& s) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (const wchar_t c : s) {
        if (c == L'\\') { slashes++; continue; }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    return out.append(slashes * 2, L'\\') + L"\"";
}

// `go` wolane miedzy kawalkami: false przerywa.
inline bool encode(const std::filesystem::path& path, std::span<const float> x, int rate, const std::vector<std::wstring>& codec, const Tags& tags, const std::function<bool()>& go) {
    const auto program = findFfmpeg();
    if (program.empty()) throw std::runtime_error("this format needs ffmpeg.exe: install it (winget install ffmpeg) or put it next to this program");
    std::vector<std::wstring> args = {program.wstring(), L"-y", L"-hide_banner", L"-loglevel", L"error", L"-f", L"f32le", L"-ar", std::to_wstring(rate), L"-ac", L"1", L"-i", L"-"};
    args.insert(args.end(), codec.begin(), codec.end());
    for (const auto& [name, value] : {std::pair{L"title", &tags.title}, std::pair{L"artist", &tags.artist}, std::pair{L"copyright", &tags.copyright}})
        if (!value->empty()) args.push_back(L"-metadata"), args.push_back(std::wstring(name) + L"=" + *value);
    args.push_back(path.wstring());
    std::wstring command;
    for (const auto& a : args) command += (command.empty() ? L"" : L" ") + quoted(a);

    HANDLE inRead = nullptr, inWrite = nullptr, errRead = nullptr, errWrite = nullptr;
    PROCESS_INFORMATION process{};
    {
        static std::mutex starting; // inny watek nie moze w tej chwili uruchomic programu, ktory odziedziczylby te uchwyty
        const std::lock_guard lock(starting);
        SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
        CreatePipe(&inRead, &inWrite, &inherit, 1 << 16);
        CreatePipe(&errRead, &errWrite, &inherit, 1 << 16);
        SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW start{};
        start.cb = sizeof start, start.dwFlags = STARTF_USESTDHANDLES;
        start.hStdInput = inRead, start.hStdOutput = errWrite, start.hStdError = errWrite;
        const bool ok = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process);
        CloseHandle(inRead), CloseHandle(errWrite);
        if (!ok) {
            CloseHandle(inWrite), CloseHandle(errRead);
            throw std::runtime_error("cannot start ffmpeg");
        }
    }
    bool cancelled = false;
    for (size_t at = 0; at < x.size();) {
        if (!go()) { cancelled = true; break; }
        const auto n = std::min<size_t>(x.size() - at, 1 << 16);
        DWORD written = 0;
        if (!WriteFile(inWrite, x.data() + at, static_cast<DWORD>(n * sizeof(float)), &written, nullptr)) break; // ffmpeg skonczyl z bledem
        at += n;
    }
    CloseHandle(inWrite);
    if (cancelled) TerminateProcess(process.hProcess, 1);
    std::string message;
    std::array<char, 512> part{};
    for (DWORD n = 0; ReadFile(errRead, part.data(), static_cast<DWORD>(part.size()), &n, nullptr) && n;) message.append(part.data(), n);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(errRead), CloseHandle(process.hProcess), CloseHandle(process.hThread);
    if (cancelled) return false;
    if (code) throw std::runtime_error("ffmpeg: " + (message.empty() ? "error " + std::to_string(code) : message.substr(0, message.find_first_of("\r\n"))));
    return true;
}

} // namespace audio
