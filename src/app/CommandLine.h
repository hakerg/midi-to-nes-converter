#pragma once
#include "Exporter.h"

// ============================================================================
// Wiersz polecen: te same ustawienia co w oknie. Kod wyjscia: 0 = wszystko zapisane, 1 = cos sie nie udalo, 2 = zle uzycie.
// ============================================================================
class CommandLine {
public:
    explicit CommandLine(std::vector<std::wstring> args) : args(std::move(args)) {}

    // Same pliki albo nic: ma sie otworzyc okno.
    bool wantsWindow() const { return std::ranges::none_of(args, [](const std::wstring& a) { return a.starts_with(L"-"); }); }

    int run() try {
        parse();
        if (help) return say(HELP), 0;
        if (pipe || length) return serve();
        const std::vector<ExportJob> jobs = plan();
        if (!overwrite)
            if (const auto there = existingFiles(jobs, s); !there.empty())
                throw Usage(there.front().wstring() + (there.size() > 1 ? L" and " + std::to_wstring(there.size() - 1) + L" more files already exist" : L" already exists") + L"; add --overwrite to replace");
        size_t failed = 0, ready = 0;
        ExportRun run(jobs, s, [&](size_t i, double, const std::vector<ExportResult>* results) {
            if (!results) return;
            ready++;
            for (const auto& r : *results) {
                failed += !r.ok;
                if (r.ok && quiet) continue;
                const std::wstring counter = jobs.size() > 1 ? L"[" + std::to_wstring(ready) + L"/" + std::to_wstring(jobs.size()) + L"] " : L"";
                say(counter + (r.ok ? r.path.wstring() : jobs[i].song.wstring() + L" -> " + FORMAT_NAMES[static_cast<size_t>(r.format)]) + (r.ok ? L": " : L": FAILED: ") + r.note + L"\n", !r.ok);
            }
        });
        run.wait();
        return failed ? 1 : 0;
    } catch (const Usage& e) {
        say(e.text + L"\nUse --help to see the options.\n", true);
        return 2;
    }

private:
    // Utwor ze standardowego wejscia, wynik na standardowe wyjscie; nic nie trafia na dysk.
    int serve() const {
        std::vector<uint8_t> song, out;
        std::array<uint8_t, 65536> part{};
        for (DWORD n = 0; ReadFile(GetStdHandle(STD_INPUT_HANDLE), part.data(), static_cast<DWORD>(part.size()), &n, nullptr) && n;) song.insert(song.end(), part.begin(), part.begin() + n);
        const MidiFile file(std::move(song));
        if (length) {
            const std::string text = std::to_string(file.duration);
            out.assign(text.begin(), text.end());
        } else {
            Take take(file, {.tickRate = static_cast<double>(s.hz), .vrc6 = s.vrc6, .detune = s.detune, .audioRate = s.sampleRate, .seconds = s.seconds, .progress = {}});
            if (s.normalize) Exporter::normalize(take.audio);
            out = audio::wav(take.audio, s.sampleRate);
        }
        for (size_t at = 0; at < out.size();) {
            DWORD n = 0;
            if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), out.data() + at, static_cast<DWORD>(std::min<size_t>(out.size() - at, 1 << 20)), &n, nullptr)) return 1; // odtwarzacz juz nie slucha
            at += n;
        }
        return 0;
    }

    struct Usage { std::wstring text; };
    std::vector<std::wstring> args;
    ExportSettings s;
    std::vector<std::filesystem::path> inputs;
    std::filesystem::path output;
    bool help = false, overwrite = false, quiet = false, pipe = false, length = false;

    static constexpr const wchar_t* HELP =
        LR"(Exports MIDI songs as played by an NES with the VRC6 chip.

NesVrc6Export                             open the window
NesVrc6Export song.mid ...                open the window with these songs
NesVrc6Export [options] song.mid ...      export; a folder means all songs in it

  -f, --format LIST      wav, mp3, flac, ogg, ftm, nsf, nes (comma separated);
                         without it the extension of --output decides
  -o, --output PATH      a file for one song and one format, otherwise a folder
                         (default: next to each song)
  -y, --overwrite        replace files that already exist
  -q, --quiet            print only errors

Sound:
  --rate HZ              ticks per second, 60-400 (default 240)
  --no-vrc6              only the channels of the NES itself
  --no-detune            do not tune equal tones slightly apart
  --loop                 ftm, nsf, nes: repeat between the loop markers of the MIDI file,
                         or from the beginning if it has none
  --title, --artist, --copyright TEXT      (default title: the file name)

wav, mp3, flac, ogg:
  --sample-rate HZ       default 44100
  --no-normalize         keep the level of the chip instead of a peak of -1 dB
  --seconds N            only the beginning

ftm:
  --row LENGTH           length of a row: auto, 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32,
                         1/32T, 1/64 (T = triplet)
  --bars N               bars in a pattern: 1-16 (default: about 64 rows)
  --no-exact             put every note on the nearest row, without Gxx

nes:
  --no-screen            without the piano roll
  --no-pad               without the controller

For other programs, such as foobar2000 (the song comes in standard input):
  --pipe                 write a WAV file to standard output
  --length               write only the length of the song in seconds
)";

    static void say(const std::wstring& text, bool error = false) {
        const HANDLE h = GetStdHandle(error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
        DWORD n = 0;
        if (GetConsoleMode(h, &n)) {
            WriteConsoleW(h, text.data(), static_cast<DWORD>(text.size()), &n, nullptr);
        } else {
            const std::string bytes = utf8(text);
            WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr);
        }
    }

    static std::optional<Format> formatOf(std::wstring name) {
        std::ranges::transform(name, name.begin(), towlower);
        for (size_t i = 0; i < FORMAT_NAMES.size(); i++)
            if (name == FORMAT_NAMES[i]) return static_cast<Format>(i);
        return {};
    }
    static int whole(const std::wstring& option, const std::wstring& text, int least, int most) {
        wchar_t* end = nullptr;
        const long v = std::wcstol(text.c_str(), &end, 10);
        if (text.empty() || *end || v < least || v > most) throw Usage{option + L" needs a number from " + std::to_wstring(least) + L" to " + std::to_wstring(most)};
        return static_cast<int>(v);
    }

    void parse() {
        for (size_t i = 0; i < args.size(); i++) {
            std::wstring a = args[i];
            if (!a.starts_with(L"-")) {
                inputs.emplace_back(a);
                continue;
            }
            std::optional<std::wstring> given; // --opcja=wartosc
            if (const size_t at = a.find(L'='); a.starts_with(L"--") && at != std::wstring::npos) given = a.substr(at + 1), a.resize(at);
            const auto value = [&] {
                if (given) return *std::exchange(given, {});
                if (i + 1 >= args.size()) throw Usage{a + L" needs a value"};
                return args[++i];
            };
            if (a == L"-h" || a == L"--help") help = true;
            else if (a == L"-f" || a == L"--format") {
                std::wstring list = value() + L",";
                for (size_t from = 0, to; (to = list.find(L',', from)) != std::wstring::npos; from = to + 1) {
                    if (to == from) continue;
                    const auto f = formatOf(list.substr(from, to - from));
                    if (!f) throw Usage{L"unknown format: " + list.substr(from, to - from)};
                    s.formats.insert(*f);
                }
            } else if (a == L"-o" || a == L"--output") output = value();
            else if (a == L"-y" || a == L"--overwrite") overwrite = true;
            else if (a == L"-q" || a == L"--quiet") quiet = true;
            else if (a == L"--rate") s.hz = whole(a, value(), ExportSettings::LEAST_HZ, ExportSettings::MOST_HZ);
            else if (a == L"--no-vrc6") s.vrc6 = false;
            else if (a == L"--no-detune") s.detune = false;
            else if (a == L"--loop") s.loop = true;
            else if (a == L"--title") s.title = value();
            else if (a == L"--artist") s.artist = value();
            else if (a == L"--copyright") s.copyright = value();
            else if (a == L"--sample-rate") s.sampleRate = whole(a, value(), 8000, 192000);
            else if (a == L"--no-normalize") s.normalize = false;
            else if (a == L"--seconds") s.seconds = parseSeconds(value());
            else if (a == L"--row") s.rowsPerBeat = rowsOf(value());
            else if (a == L"--bars") s.barsPerPattern = whole(a, value(), 1, 16);
            else if (a == L"--no-exact") s.exact = false;
            else if (a == L"--no-screen") s.screen = false;
            else if (a == L"--no-pad") s.pad = false;
            else if (a == L"--pipe") pipe = true;
            else if (a == L"--length") length = true;
            else throw Usage{L"unknown option: " + a};
            if (given) throw Usage{a + L" takes no value"};
        }
    }
    static double parseSeconds(const std::wstring& text) {
        wchar_t* end = nullptr;
        const double v = std::wcstod(text.c_str(), &end);
        if (text.empty() || *end || !(v > 0.0)) throw Usage{L"--seconds needs a positive number"};
        return v;
    }
    static int rowsOf(const std::wstring& text) {
        if (text == L"auto") return 0;
        for (const int rows : {1, 2, 3, 4, 6, 8, 12, 16}) {
            std::wstring name = Exporter::rowName(rows);
            if (name == text) return rows;
            std::ranges::transform(name, name.begin(), towlower);
            if (name == text) return rows;
        }
        throw Usage{L"unknown length of a row: " + text};
    }

    std::vector<ExportJob> plan() {
        if (inputs.empty()) throw Usage{L"no songs given"};
        std::error_code e;
        const bool one = inputs.size() == 1 && !std::filesystem::is_directory(inputs[0], e);
        std::filesystem::path file;
        if (!output.empty()) {
            const std::wstring extension = output.extension().wstring();
            const auto f = formatOf(extension.empty() ? L"" : extension.substr(1));
            if (one && f && !std::filesystem::is_directory(output, e) && (s.formats.empty() || (s.formats.size() == 1 && s.formats.contains(*f)))) {
                s.formats = {*f};
                file = std::filesystem::absolute(output, e);
            } else {
                s.folder = std::filesystem::absolute(output, e);
            }
        }
        if (s.formats.empty()) throw Usage{L"choose the format with --format or with the extension of --output"};
        const auto songs = findSongs(inputs);
        if (songs.empty()) throw Usage{L"no MIDI files there"};
        auto jobs = makeJobs(songs, s);
        if (!file.empty()) jobs[0].exact = file;
        return jobs;
    }
};
