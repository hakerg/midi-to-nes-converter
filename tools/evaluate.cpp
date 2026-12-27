// Liczy metryki aranzacji dla listy plikow MIDI (sciezki UTF-8, po jednej w wierszu; po tabulatorze
// opcjonalnie numer kanalu melodii).
//   evaluate <lista> [--router perceptual|oldest|converter] [--params plik] [--seconds N] [--csv plik]
//                    [--lookahead takty]  podglad akordu, 0 = bez
//   evaluate <lista> --serve            wektory parametrow ze stdin, sredni wynik na stdout (strojenie)
//   evaluate <lista> --dump plik.bin    cechy kanalow do nauki rozpoznawania melodii
#include "common/BaselineRouters.h"
#include "common/Metrics.h"
#include "common/ParamsFile.h"
#include <atomic>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

struct Song {
    std::filesystem::path path;
    int melody = -1;
    std::unique_ptr<MidiFile> file;
};

static void parallel(size_t count, const std::function<void(size_t)>& job) {
    std::atomic<size_t> next = 0;
    std::vector<std::jthread> pool;
    const unsigned threads = std::max(1u, std::thread::hardware_concurrency() * 3 / 4);
    for (unsigned t = 0; t < threads; t++)
        pool.emplace_back([&] {
            for (size_t i; (i = next++) < count;) job(i);
        });
}

struct Result {
    Scores scores;
    float labelOnline = -1, labelHindsight = -1;
    std::vector<float> features;
};

template <class Router> static Result run(const Song& song, const RouterParams& params, double limit, bool dump, int lookahead) {
    auto arranger = std::make_unique<BasicArranger<Router>>();
    arranger->router.params = params;
    Metrics metrics;
    metrics.knownMelody = song.melody;
    Result result;
    std::vector<int> online;
    size_t next = 0, announced = 0;
    const auto& events = song.file->events;
    double first = 0;
    for (const auto& e : events)
        if ((e.status & 0xF0) == 0x90) { first = e.seconds; break; }
    const double end = std::min(song.file->duration + 0.5, first + limit);
    int noiseId = 0, sampleId = 0;
    for (long tick = 0; tick * static_cast<double>(Arranger::DT) < end; tick++) {
        const double now = tick * static_cast<double>(Arranger::DT);
        const double horizon = now + lookahead * static_cast<double>(Arranger::DT);
        for (; lookahead > 0 && announced < events.size() && events[announced].seconds <= horizon; announced++) {
            const MidiFileEvent& e = events[announced];
            e.status == 0xF0 ? arranger->announce(e.sysex) : arranger->announce(e.status, e.d1, e.d2, std::ceil(e.seconds / Arranger::DT) * Arranger::DT);
        }
        while (next < events.size() && events[next].seconds <= now) {
            const MidiFileEvent& e = events[next++];
            if (e.status == 0xF0) { arranger->sysEx(e.sysex); continue; }
            if ((e.status & 0xF0) == 0x90 && e.d2) {
                const MidiChannel& c = arranger->midi.channels[e.status & 15];
                const auto sound = c.drums ? drums::fromKit(c.program, e.d1) : drums::fromProgram(c.program, e.d1);
                const auto rest = [&](const DrumHit& h) {
                    return h.sound ? std::max(0.0f, 1.0f - static_cast<float>(now - h.start) / h.sound->seconds()) * h.sound->weight *
                                         static_cast<float>(h.velocity) / 127.0f : 0.0f;
                };
                const float left = sound ? rest(sound->usesSample() ? arranger->sampleHit : arranger->noiseHit) : 0.0f;
                arranger->midiMessage(e.status, e.d1, e.d2);
                if (sound) {
                    const bool played = arranger->sampleHit.hitId != sampleId || arranger->noiseHit.hitId != noiseId;
                    sampleId = arranger->sampleHit.hitId;
                    noiseId = arranger->noiseHit.hitId;
                    metrics.drum(sound->weight * static_cast<float>(e.d2) / 127.0f, played, left);
                }
                continue;
            }
            arranger->midiMessage(e.status, e.d1, e.d2);
        }
        arranger->tick();
        if (tick % Metrics::FRAME_TICKS == 0) {
            metrics.capture(*arranger);
            if (song.melody >= 0) {
                int best = -1;
                for (int c = 0; c < 16; c++)
                    if (arranger->analyzer.active(c, now) && (best < 0 || arranger->analyzer.melody(c) > arranger->analyzer.melody(best))) best = c;
                online.push_back(best);
            }
        }
        if (dump && tick % 240 == 0 && arranger->analyzer.active(song.melody, now)) {
            int active = 0;
            for (int c = 0; c < 16; c++) active += arranger->analyzer.active(c, now);
            if (active >= 2) {
                result.features.push_back(static_cast<float>(song.melody));
                for (int c = 0; c < 16; c++) {
                    const bool on = arranger->analyzer.active(c, now);
                    result.features.push_back(on ? 1.0f : 0.0f);
                    result.features.push_back(static_cast<float>(arranger->analyzer.family(c)));
                    const auto f = on ? arranger->analyzer.features(c) : ChannelAnalyzer::Features{};
                    result.features.insert(result.features.end(), f.begin(), f.end());
                }
            }
        }
    }
    result.scores = metrics.finish();
    if (song.melody >= 0) {
        float a = 0, b = 0, n = 0;
        for (size_t f = 0; f < online.size(); f++) {
            if (!metrics.soundsAt(f, song.melody)) continue;
            n++;
            a += online[f] == song.melody;
            b += metrics.melodyGuess[f] == song.melody;
        }
        result.labelOnline = a / std::max(1.0f, n);
        result.labelHindsight = b / std::max(1.0f, n);
    }
    return result;
}

int wmain(int argc, wchar_t** argv) try {
    if (argc < 2) { std::cerr << "evaluate <lista> [opcje], patrz naglowek pliku\n"; return 1; }
    std::wstring router = L"perceptual", csv, dump, paramFile;
    double seconds = 1e9;
    bool serve = false;
    int lookahead = Arranger::LOOKAHEAD_TICKS;
    for (int i = 2; i < argc; i++) {
        const std::wstring a = argv[i];
        if (a == L"--serve") serve = true;
        else if (i + 1 >= argc) throw std::runtime_error("brak wartosci opcji");
        else if (a == L"--router") router = argv[++i];
        else if (a == L"--csv") csv = argv[++i];
        else if (a == L"--dump") dump = argv[++i];
        else if (a == L"--params") paramFile = argv[++i];
        else if (a == L"--lookahead") lookahead = std::stoi(argv[++i]);
        else if (a == L"--seconds") seconds = std::stod(argv[++i]);
        else throw std::runtime_error("nieznana opcja");
    }
    std::vector<Song> songs;
    std::ifstream list(argv[1]);
    for (std::string line; std::getline(list, line);) {
        if (line.empty()) continue;
        Song s;
        const size_t tab = line.find('\t');
        if (tab != std::string::npos) s.melody = std::stoi(line.substr(tab + 1));
        const std::string p = line.substr(0, tab);
        s.path = std::filesystem::path(std::u8string(p.begin(), p.end()));
        songs.push_back(std::move(s));
    }
    parallel(songs.size(), [&](size_t i) {
        try { songs[i].file = std::make_unique<MidiFile>(songs[i].path); } catch (const std::exception&) {}
    });
    std::erase_if(songs, [](const Song& s) { return !s.file || s.file->events.empty(); });

    RouterParams params;
    if (!paramFile.empty())
        params = loadParams(paramFile);
    const auto evaluateAll = [&](const RouterParams& p) {
        std::vector<Result> r(songs.size());
        parallel(songs.size(), [&](size_t i) {
            r[i] = router == L"oldest"      ? run<baseline::StealOldest>(songs[i], p, seconds, false, lookahead)
                   : router == L"converter" ? run<baseline::ConverterRules>(songs[i], p, seconds, false, lookahead)
                                            : run<NoteRouter>(songs[i], p, seconds, !dump.empty(), lookahead);
        });
        return r;
    };
    if (serve) {
        for (const auto& e : RouterParams::entries()) std::cout << e.name << ' ' << params.*e.field << ' ' << e.min << ' ' << e.max << '\n';
        std::cout << "end " << songs.size() << std::endl;
        for (std::string line; std::getline(std::cin, line);) {
            std::istringstream in(line);
            for (const auto& e : RouterParams::entries()) in >> params.*e.field;
            const auto r = evaluateAll(params);
            for (const Result& x : r) std::cout << x.scores.total() << ' ';
            std::cout << std::endl;
        }
        return 0;
    }
    const auto results = evaluateAll(params);
    if (!dump.empty()) {
        std::ofstream f(std::filesystem::path(dump), std::ios::binary);
        for (size_t i = 0; i < results.size(); i++) {
            const auto& x = results[i].features;
            constexpr size_t row = 1 + 16 * (2 + ChannelAnalyzer::FEATURES);
            for (size_t k = 0; k + row <= x.size(); k += row) {
                const auto id = static_cast<float>(i);
                f.write(reinterpret_cast<const char*>(&id), 4);
                f.write(reinterpret_cast<const char*>(x.data() + k), row * 4);
            }
        }
    }
    Scores mean;
    float total = 0, a = 0, b = 0, labels = 0;
    for (const Result& r : results) {
        for (size_t k = 0; k < Scores::COUNT; k++) mean.value[k] += r.scores.value[k] / static_cast<float>(results.size());
        total += r.scores.total() / static_cast<float>(results.size());
        if (r.labelOnline >= 0) { a += r.labelOnline; b += r.labelHindsight; labels++; }
    }
    std::cout << std::fixed << std::setprecision(4) << "songs " << results.size() << "  total " << total;
    for (size_t k = 0; k < Scores::COUNT; k++) std::cout << "  " << Scores::NAMES[k] << ' ' << mean.value[k];
    std::cout << '\n';
    if (labels > 0) std::cout << "melodia rozpoznana: online " << a / labels << ", z perspektywy calego utworu " << b / labels << '\n';
    if (!csv.empty()) {
        std::ofstream f{std::filesystem::path(csv)};
        f << "file,total";
        for (const char* n : Scores::NAMES) f << ',' << n;
        f << '\n';
        for (size_t i = 0; i < results.size(); i++) {
            const std::u8string name = songs[i].path.filename().u8string();
            f << '"' << std::string(name.begin(), name.end()) << "\"," << results[i].scores.total();
            for (const float v : results[i].scores.value) f << ',' << v;
            f << '\n';
        }
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
