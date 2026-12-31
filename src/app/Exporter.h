#pragma once
#include "../export/Cartridge.h"
#include "../export/FamiTracker.h"
#include "AudioFile.h"
#include <atomic>
#include <set>
#include <thread>

// ============================================================================
// Eksport utworow MIDI do plikow. Okno i wiersz polecen ustawiaja ExportSettings i wolaja to samo.
// ============================================================================
enum class Format { Wav, Mp3, Flac, Ogg, Ftm, Nsf, Nes };
inline constexpr std::array<const wchar_t*, 7> FORMAT_NAMES = {L"wav", L"mp3", L"flac", L"ogg", L"ftm", L"nsf", L"nes"};
inline bool isAudio(Format f) { return f <= Format::Ogg; }

struct ExportSettings {
    static constexpr int LEAST_HZ = 60, MOST_HZ = 400; // FamiTracker nie gra szybciej

    std::set<Format> formats;
    int hz = 240; // taktow na sekunde
    bool vrc6 = true, detune = true, loop = false;
    std::wstring title, artist, copyright; // pusty tytul: nazwa pliku
    // dzwiek
    int sampleRate = 44100;
    bool normalize = true;
    double seconds = 1e9;
    bool live = false; // dokladnie jak wtyczka, ktora dostaje zdarzenia na biezaco
    // FamiTracker
    int rowsPerBeat = 0, barsPerPattern = 0; // 0 = dobierz
    bool exact = true;
    // .nes
    bool screen = true, pad = true;
    std::filesystem::path folder; // pusty: obok utworu
};

struct ExportResult {
    Format format;
    std::filesystem::path path;
    bool ok = false;
    std::wstring note; // szczegoly albo powod niepowodzenia
};

struct ExportJob {
    std::filesystem::path song, folder;
    std::wstring name; // plikow wynikowych, bez rozszerzenia
    std::filesystem::path exact; // != "": jeden plik o tej nazwie
    std::filesystem::path target(Format f) const { return !exact.empty() ? exact : folder / (name + L"." + FORMAT_NAMES[static_cast<size_t>(f)]); }
};

// Pliki i foldery (z podfolderami) jako lista utworow.
inline std::vector<std::filesystem::path> findSongs(const std::vector<std::filesystem::path>& from) {
    namespace fs = std::filesystem;
    std::vector<fs::path> out;
    const auto isMidi = [](const fs::path& p) {
        std::wstring e = p.extension().wstring();
        std::ranges::transform(e, e.begin(), [](wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c; });
        return e == L".mid" || e == L".midi" || e == L".kar" || e == L".rmi";
    };
    for (const auto& p : from) {
        std::error_code e;
        if (!fs::is_directory(p, e)) {
            out.push_back(fs::absolute(p, e));
            continue;
        }
        std::vector<fs::path> inside;
        for (fs::recursive_directory_iterator i(p, fs::directory_options::skip_permission_denied, e), end; !e && i != end; i.increment(e)) {
            std::error_code ignored;
            if (isMidi(i->path()) && i->is_regular_file(ignored)) inside.push_back(fs::absolute(i->path(), ignored));
        }
        std::ranges::sort(inside);
        out.insert(out.end(), inside.begin(), inside.end());
    }
    return out;
}

inline std::vector<ExportJob> makeJobs(const std::vector<std::filesystem::path>& songs, const ExportSettings& s) {
    std::vector<ExportJob> jobs;
    std::set<std::wstring> used; // dwa utwory o tej samej nazwie nie moga sie nadpisac
    for (const auto& song : songs) {
        ExportJob j{song, s.folder.empty() ? song.parent_path() : s.folder, song.stem().wstring(), {}};
        const std::wstring name = j.name;
        const auto key = [&] {
            std::wstring k = (j.folder / j.name).wstring();
            CharLowerBuffW(k.data(), static_cast<DWORD>(k.size()));
            return k;
        };
        for (int i = 2; !used.insert(key()).second; i++) j.name = name + L" (" + std::to_wstring(i) + L")";
        jobs.push_back(std::move(j));
    }
    return jobs;
}

inline std::vector<std::filesystem::path> existingFiles(const std::vector<ExportJob>& jobs, const ExportSettings& s) {
    std::vector<std::filesystem::path> out;
    std::error_code e;
    for (const auto& j : jobs)
        for (const Format f : s.formats)
            if (std::filesystem::exists(j.target(f), e)) out.push_back(j.target(f));
    return out;
}

class Exporter {
public:
    using Progress = std::function<bool(double)>; // 0..1; false przerywa

    Exporter(const ExportJob& job, const ExportSettings& settings, Progress progress) : job(job), s(settings), progress(std::move(progress)) {}

    std::vector<ExportResult> run() {
        std::vector<ExportResult> results;
        std::optional<MidiFile> file;
        std::string broken;
        try {
            file.emplace(job.song);
            if (std::ranges::none_of(file->events, [](const auto& e) { return (e.status & 0xF0) == 0x90 && e.d2; })) broken = "the song has no notes";
        } catch (const std::exception& e) {
            broken = std::filesystem::exists(job.song) ? e.what() : "file not found";
        }
        for (const Format f : s.formats) {
            ExportResult r{f, job.target(f), false, {}};
            try {
                if (!broken.empty()) throw std::runtime_error(broken);
                std::error_code e;
                if (!r.path.parent_path().empty()) std::filesystem::create_directories(r.path.parent_path(), e);
                r.note = make(f, *file, r.path);
                r.ok = true;
            } catch (const Cancelled&) {
                throw;
            } catch (const std::exception& e) {
                r.note = wide(e.what());
            }
            results.push_back(std::move(r));
            step++;
        }
        return results;
    }

private:
    const ExportJob& job;
    const ExportSettings& s;
    Progress progress;
    size_t step = 0;
    std::vector<float> sound; // wspolny dla formatow dzwieku

    bool report(double x) const { return !progress || progress((static_cast<double>(step) + std::clamp(x, 0.0, 1.0)) / static_cast<double>(s.formats.size())); }

    std::wstring title() const { return s.title.empty() ? job.song.stem().wstring() : s.title; }

    Take play(const MidiFile& file, double tickRate, int audioRate = 0, size_t mostSampleBytes = 0) const {
        TakeOptions t;
        t.tickRate = s.live ? Arranger::TICK_RATE : tickRate, t.vrc6 = s.vrc6, t.detune = s.detune, t.audioRate = audioRate, t.seconds = s.seconds, t.live = s.live;
        if (mostSampleBytes) t.mostSamples = stream::MAX_SAMPLES, t.mostSampleBytes = mostSampleBytes;
        t.progress = [this](double x) { return report(x * 0.95); };
        return Take(file, t);
    }

    // Najpierw plik obok, potem zamiana: nieudany eksport nie niszczy poprzedniego.
    template <class Write> static void replace(const std::filesystem::path& path, Write&& write) {
        std::filesystem::path part = path;
        part.replace_filename(path.stem().wstring() + L".part" + path.extension().wstring());
        try {
            write(part);
            if (!MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) throw std::runtime_error("cannot write the file: it is open in another program or the folder is read-only");
        } catch (...) {
            DeleteFileW(part.c_str());
            throw;
        }
    }
    static void save(const std::filesystem::path& path, const std::vector<uint8_t>& data) {
        replace(path, [&](const std::filesystem::path& p) {
            std::ofstream f(p, std::ios::binary);
            f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            if (!f.flush()) throw std::runtime_error("cannot write the file");
        });
    }

    static std::wstring number(size_t n) { return std::to_wstring(n); }
    static std::wstring otherPorts(int skipped) { return skipped ? L"; " + std::to_wstring(skipped) + L" notes for a second synthesizer (MIDI port) left out" : L""; }

    std::wstring make(Format f, const MidiFile& file, const std::filesystem::path& path) {
        switch (f) {
        case Format::Ftm: return makeModule(file, path);
        case Format::Nsf:
        case Format::Nes: return makeCartridge(file, path, f == Format::Nsf);
        default: return makeAudio(file, path, f);
        }
    }

    std::wstring note; // o ostatnio zagranym utworze
    std::wstring makeAudio(const MidiFile& file, const std::filesystem::path& path, Format f) {
        if (f != Format::Wav && audio::findFfmpeg().empty()) audio::encode(path, {}, s.sampleRate, {}, {}, [] { return true; }); // od razu blad
        if (sound.empty()) {
            Take take = play(file, s.hz, s.sampleRate);
            sound = std::move(take.audio);
            note = number(static_cast<size_t>(take.seconds()) / 60) + L":" + (static_cast<int>(take.seconds()) % 60 < 10 ? L"0" : L"") + number(static_cast<size_t>(take.seconds()) % 60) + otherPorts(take.skipped);
            float peak = 0.0f;
            for (const float x : sound) peak = std::max(peak, std::abs(x));
            if (s.normalize && !s.live && peak > 0.0f)
                for (float& x : sound) x *= 0.891f / peak; // -1 dB
        }
        const audio::Tags tags{title(), s.artist, s.copyright};
        replace(path, [&](const std::filesystem::path& p) {
            if (f == Format::Wav) return audio::writeWav(p, sound, s.sampleRate);
            const std::vector<std::wstring> codec = f == Format::Mp3 ? std::vector<std::wstring>{L"-c:a", L"libmp3lame", L"-q:a", L"0"}
                                                  : f == Format::Ogg ? std::vector<std::wstring>{L"-c:a", L"libvorbis", L"-q:a", L"7"}
                                                                     : std::vector<std::wstring>{L"-c:a", L"flac", L"-sample_fmt", L"s32"};
            if (!audio::encode(p, sound, s.sampleRate, codec, tags, [this] { return report(0.97); })) throw Cancelled();
        });
        return note;
    }

    std::wstring loopNote(const MidiFile& file) const {
        if (!s.loop) return L"";
        if (file.once) return L"; plays once, as marked in the file";
        if (!file.loop) return L"; no loop markers in the file, starts again from the beginning";
        const auto time = [](double seconds) {
            wchar_t text[32];
            swprintf(text, 32, L"%d:%04.1f", static_cast<int>(seconds) / 60, std::fmod(seconds, 60.0));
            return std::wstring(text);
        };
        return L"; loop " + time(file.loop->fromSeconds) + L" - " + time(file.loop->toSeconds) + L", as marked in the file";
    }

    std::wstring makeModule(const MidiFile& file, const std::filesystem::path& path) {
        FamiTrackerOptions o;
        o.grid = {s.hz, s.rowsPerBeat, s.barsPerPattern, s.exact};
        o.vrc6 = s.vrc6, o.detune = s.detune, o.loop = s.loop;
        o.title = ascii(title()), o.artist = ascii(s.artist), o.copyright = ascii(s.copyright);
        o.progress = [this](double x) { return report(x * 0.95); };
        const auto e = FamiTrackerExport::make(file, o);
        save(path, e->module.file());
        const auto& i = e->info;
        std::wstring text = L"row = " + rowName(i.rowsPerBeat) + L", " + number(e->module.frames.size()) + L" patterns of " + std::to_wstring(e->module.rows) + L" rows, " + number(e->module.instruments.size()) + L" instruments";
        if (s.rowsPerBeat && s.rowsPerBeat != i.rowsPerBeat) text += L" (longer rows than chosen, to fit in 128 patterns)";
        if (i.denser) text += L"; shorter rows in " + std::to_wstring(i.denser) + (i.denser == 1 ? L" bar" : L" bars") + L", for the fast notes there";
        if (i.merged) text += L"; empty rows left out in " + std::to_wstring(i.merged) + L" patterns to fit in 128";
        if (i.lost) text += L"; " + std::to_wstring(i.lost) + L" of " + std::to_wstring(i.notes) + L" notes were too short for these rows";
        text += loopNote(file);
        return text + otherPorts(i.skipped);
    }

    std::wstring makeCartridge(const MidiFile& file, const std::filesystem::path& path, bool nsf) {
        const cartridge::Options o{ascii(title()), ascii(s.artist), ascii(s.copyright), s.loop && !file.once, s.screen, s.pad};
        const MidiFile song = s.loop ? file.looped() : file;
        std::vector<double> rates;
        const auto rate = [&](int hz) { return nsf ? cartridge::nsfTickRate(hz) : cartridge::nesTickRate(hz); };
        for (const int hz : {s.hz, 240, 180, 120, 60})
            if (rates.empty() || rate(hz) < rates.back() - 0.1) rates.push_back(rate(hz));
        // Za duzy utwor dostaje najpierw prostsza perkusje, potem mniej taktow na sekunde.
        const std::array<size_t, 2> sampleBytes = nsf ? std::array<size_t, 2>{256 * 1024, 64 * 1024} : std::array<size_t, 2>{64 * 1024, 20 * 1024};
        for (size_t attempt = 0;; attempt++) {
            const size_t i = attempt / 2;
            const Take take = play(song, rates[i], 0, sampleBytes[attempt % 2]);
            try {
                const cartridge::Builder b(take, o, nsf);
                const auto data = nsf ? b.nsfFile() : b.nesFile();
                save(path, data);
                std::wstring text = number((data.size() + 1023) / 1024) + L" KB at " + std::to_wstring(std::lround(rates[i])) + L" Hz";
                if (i) text += L" (the song is too long for " + std::to_wstring(s.hz) + L" Hz)";
                text += loopNote(file);
                return text + otherPorts(take.skipped);
            } catch (const cartridge::TooBig&) {
                if (attempt + 1 == 2 * rates.size()) throw;
            }
        }
    }

public:
    static std::wstring rowName(int rowsPerBeat) {
        return rowsPerBeat % 3 ? L"1/" + std::to_wstring(rowsPerBeat * 4) : L"1/" + std::to_wstring(rowsPerBeat / 3 * 8) + L"T";
    }
};

// Wszystkie utwory, kilka naraz. `update(numer, postep, wynik)`; wynik != nullptr, gdy utwor gotowy. Wolane z roznych watkow, ale nie rownoczesnie.
class ExportRun {
public:
    using Update = std::function<void(size_t job, double progress, const std::vector<ExportResult>* results)>;

    ExportRun(std::vector<ExportJob> jobs, ExportSettings settings, Update update) : jobs(std::move(jobs)), settings(std::move(settings)), update(std::move(update)) {
        const size_t count = std::clamp<size_t>(std::thread::hardware_concurrency() / 2, 1, 8);
        for (size_t i = 0; i < std::min(count, this->jobs.size()); i++) threads.emplace_back([this] { work(); });
    }
    ~ExportRun() { cancel(); }
    void cancel() { stop = true; }
    void wait() { threads.clear(); } // jthread czeka
    bool finished() const { return done == jobs.size(); }
    bool cancelled() const { return stop; }

private:
    std::vector<ExportJob> jobs;
    ExportSettings settings;
    Update update;
    std::mutex lock;
    std::atomic<size_t> next = 0, done = 0;
    std::atomic<bool> stop = false;
    std::vector<std::jthread> threads;

    void work() {
        for (size_t i; (i = next++) < jobs.size(); done++) {
            if (stop) continue;
            try {
                double last = -1.0;
                const auto results = Exporter(jobs[i], settings, [&](double x) {
                    if (x - last > 0.01) {
                        const std::lock_guard guard(lock);
                        update(i, last = x, nullptr);
                    }
                    return !stop;
                }).run();
                const std::lock_guard guard(lock);
                update(i, 1.0, &results);
            } catch (const Cancelled&) {
            }
        }
    }
};
