// Sprawdza moduly FamiTrackera (rzedy, takty, tempo, nuty, limity) i program NesVrc6Export.
// Uzycie: export_test [NesVrc6Export.exe]
#include "../src/export/FamiTracker.h"
#include <cstring>
#include <iostream>
#include <process.h>

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) failures++, std::cout << "BLAD: " << what << "\n";
}

struct Song { // 96 krokow na cwiercnute
    std::vector<std::pair<int, std::vector<uint8_t>>> events;
    void note(int at, int length, int channel, int key, int velocity = 100) {
        events.push_back({at, {static_cast<uint8_t>(0x90 | channel), static_cast<uint8_t>(key), static_cast<uint8_t>(velocity)}});
        events.push_back({at + length, {static_cast<uint8_t>(0x80 | channel), static_cast<uint8_t>(key), 0}});
    }
    void program(int channel, int p) { events.push_back({0, {static_cast<uint8_t>(0xC0 | channel), static_cast<uint8_t>(p)}}); }
    void tempo(int at, double bpm) {
        const int us = static_cast<int>(std::lround(6e7 / bpm));
        events.push_back({at, {0xFF, 0x51, 3, static_cast<uint8_t>(us >> 16), static_cast<uint8_t>(us >> 8), static_cast<uint8_t>(us)}});
    }
    void meter(int at, int n, int power) { events.push_back({at, {0xFF, 0x58, 4, static_cast<uint8_t>(n), static_cast<uint8_t>(power), 24, 8}}); }

    std::filesystem::path save(const char* name) const {
        auto list = events;
        std::ranges::stable_sort(list, {}, [](const auto& e) { return std::pair(e.first, (e.second[0] & 0xF0) == 0x90); });
        std::vector<uint8_t> track;
        int now = 0;
        const auto delta = [&](int v) {
            if (v >= 1 << 14) track.push_back(static_cast<uint8_t>(0x80 | v >> 14));
            if (v >= 1 << 7) track.push_back(static_cast<uint8_t>(0x80 | (v >> 7 & 127)));
            track.push_back(static_cast<uint8_t>(v & 127));
        };
        for (const auto& [at, bytes] : list) delta(at - std::exchange(now, at)), track.insert(track.end(), bytes.begin(), bytes.end());
        track.insert(track.end(), {0, 0xFF, 0x2F, 0});
        std::vector<uint8_t> out = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96, 'M', 'T', 'r', 'k'};
        for (int i = 3; i >= 0; i--) out.push_back(static_cast<uint8_t>(track.size() >> (8 * i)));
        out.insert(out.end(), track.begin(), track.end());
        const auto path = std::filesystem::temp_directory_path() / (std::string("nesvrc6_") + std::to_string(_getpid()) + "_" + name + ".mid");
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
        return path;
    }
};

// 4 takty 4/4 w tempie 120, potem 4 takty 3/4 w tempie 90: melodia, bas i perkusja.
Song waltzAfterMarch() {
    Song s;
    s.program(0, 80), s.program(1, 33);
    s.tempo(0, 120), s.meter(0, 4, 2), s.tempo(16 * 96, 90), s.meter(16 * 96, 3, 2);
    for (int i = 0; i < 28; i++) s.note(i * 96, 80, 0, 60 + i % 12), s.note(i * 96, 90, 1, 36 + i % 5), s.note(i * 96, 20, 9, i % 2 ? 38 : 36);
    s.note(4 * 96 + 48, 40, 9, 42);
    return s;
}

std::vector<int> notesAt(const FamiTrackerExport& e, size_t row) { // z patternow, tak jak przeczyta je FamiTracker
    std::vector<int> out;
    size_t f = 0;
    while (f + 1 < e.grid.frames.size() && e.grid.frames[f + 1].first <= row) f++;
    for (size_t c = 0; c < static_cast<size_t>(e.module.channels()); c++) {
        const auto& cell = e.module.patterns[c][static_cast<size_t>(e.module.frames[f][c])][row - e.grid.frames[f].first];
        if (cell.note && cell.note <= 12) out.push_back(cell.octave * 12 + cell.note - 1);
    }
    return out;
}

void limits(const FamiTrackerExport& e, const std::string& name) {
    const ftm::Module& m = e.module;
    check(m.frames.size() <= ftm::MAX_FRAMES && !m.frames.empty(), name + ": liczba patternow");
    check(static_cast<size_t>(m.rows) <= ftm::MAX_ROWS, name + ": rzedy w patternie");
    check(m.instruments.size() <= size_t{ftm::MAX_INSTRUMENTS}, name + ": liczba instrumentow");
    for (const auto& list : m.patterns)
        for (const auto& p : list)
            for (const auto& c : p) {
                check(c.effects.size() <= ftm::MAX_EFFECTS, name + ": liczba efektow");
                check(c.instrument == ftm::NO_INSTRUMENT || c.instrument < static_cast<int>(m.instruments.size()), name + ": instrument");
                check(c.note >= 0 && c.note <= 14 && c.octave < 8, name + ": nuta");
            }
    for (const auto& in : m.instruments) // kazda probka wraca na srodek ze swojego poziomu
        for (const auto& [key, k] : in.keys) {
            const auto& sample = m.samples[static_cast<size_t>(k.sample)];
            int level = k.level;
            for (const uint8_t b : sample.data)
                for (int i = 0; i < 8; i++) level += b >> i & 1 ? (level < 126 ? 2 : 0) : level > 1 ? -2 : 0;
            check(std::abs(level - ftm::DPCM_REST) <= 2, name + ": probka " + sample.name + " od " + std::to_string(k.level) + " konczy na " + std::to_string(level));
            check(sample.data.size() <= 4081 && sample.data.size() % 16 == 1, name + ": dlugosc probki " + sample.name);
        }
    check(m.samples.size() <= 64, name + ": liczba probek");
    for (const auto& chip : m.sequences)
        for (const auto& kind : chip)
            for (const auto& s : kind) check(!s.items.empty() && s.items.size() <= ftm::MAX_ITEMS, name + ": dlugosc makra");
}

void modules() {
    const auto path = waltzAfterMarch().save("a");
    const MidiFile file(path);
    std::filesystem::remove(path);
    for (const int hz : {60, 240}) {
        FamiTrackerOptions o;
        o.grid.hz = hz;
        const auto made = FamiTrackerExport::make(file, o);
        const FamiTrackerExport& e = *made;
        const std::string name = std::to_string(hz) + " Hz";
        limits(e, name);
        check(e.info.lost == 0, name + ": zgubione nuty");
        check(e.info.delayed == 0, name + ": wszystkie nuty leza na rzedach");
        check(e.module.tempo * 24 == 120 * e.module.speed * e.info.rowsPerBeat, name + ": tempo na poczatku");
        double drift = 0.0;
        for (size_t r = 0; r + 1 < e.grid.rows.size(); r++) {
            const double beat = e.grid.rows[r].beat, seconds = beat <= 16.0 ? beat * 0.5 : 8.0 + (beat - 16.0) * 60.0 / 90.0;
            drift = std::max(drift, std::abs(static_cast<double>(e.grid.rows[r].tick) / hz - seconds));
        }
        check(drift < 0.06, name + ": rzedy rozchodza sie z utworem o " + std::to_string(drift) + " s");
        for (const auto& f : e.grid.frames) { // pattern zaczyna sie z taktem
            const double beat = e.grid.rows[f.first].beat, inBar = beat < 16.0 ? std::fmod(beat, 4.0) : std::fmod(beat - 16.0, 3.0);
            check(inBar < 1e-6, name + ": pattern zaczyna sie w srodku taktu");
        }
        for (int i = 0; i < 28; i++) {
            const auto row = std::ranges::find_if(e.grid.rows, [&](const auto& r) { return std::abs(r.beat - i) < 1e-6; });
            const auto notes = notesAt(e, static_cast<size_t>(row - e.grid.rows.begin()));
            check(std::ranges::contains(notes, 60 + i % 12 - 24), name + ": brak nuty melodii " + std::to_string(i));
        }
    }

    FamiTrackerOptions o;
    o.grid.rowsPerBeat = 3, o.grid.barsPerPattern = 2, o.grid.exact = false;
    const FamiTrackerExport chosen(file, o);
    limits(chosen, "wybrane rzedy");
    check(chosen.info.rowsPerBeat == 3 && chosen.module.rows == 24, "wybrane rzedy i takty");
    check(chosen.info.delayed == 0, "bez Gxx");

    Song fast; // jedna krotka przednutka zageszcza rzedy, a takt 12/4 z sama perkusja wciaz sie miesci
    fast.program(0, 80), fast.meter(0, 12, 2), fast.tempo(0, 90);
    for (int i = 0; i < 48; i++) fast.note(i * 96, 80, 0, 60 + i % 12), fast.note(i * 96, 20, 9, i % 2 ? 38 : 36);
    fast.note(20 * 96 + 82, 5, 9, 38), fast.note(20 * 96 + 88, 7, 9, 38);
    const auto quick = fast.save("g");
    const MidiFile quickFile(quick);
    std::filesystem::remove(quick);
    const auto dense = FamiTrackerExport::make(quickFile, {});
    limits(*dense, "przednutki");
    const auto& parked = dense->module.patterns[ftm::Triangle][static_cast<size_t>(dense->module.frames[0][ftm::Triangle])][0];
    check(parked.note == 11 && parked.octave == 0 && parked.effects == decltype(parked.effects){{ftm::Cut, 4}}, "trojkat na poczatku schodzi do zera");
    check(dense->info.lost == 0 && dense->info.moved == 0, "przednutki: kazda nuta ma swoj rzad");
    FamiTrackerOptions coarse;
    coarse.grid.rowsPerBeat = 4;
    check(FamiTrackerExport::make(quickFile, coarse)->info.lost > 0 && dense->info.rowsPerBeat > 4, "przednutki: rzedy sa gestsze");

    Song s; // za dlugi na 128 patternow po 64 rzedy: puste rzedy znikaja
    s.tempo(0, 200);
    for (int i = 0; i < 4 * 700; i++) s.note(i * 96, 80, 0, 50 + i * 7 % 30);
    s.note(97 * 96 + 24, 20, 0, 90);
    const auto long_ = s.save("b");
    const auto made = FamiTrackerExport::make(MidiFile(long_), {});
    std::filesystem::remove(long_);
    limits(*made, "dlugi utwor");
    check(made->info.lost < 5, "dlugi utwor: zgubione nuty");
    const auto& start = made->module.patterns[ftm::Dpcm][static_cast<size_t>(made->module.frames[0][ftm::Dpcm])][0];
    check(std::ranges::contains(start.effects, std::pair<ftm::Effect, uint8_t>(ftm::Dac, ftm::DPCM_REST)), "bez perkusji: poziom DPCM na poczatku");

    Song drums; // wszystkie probki zwyklego zestawu i zestawu elektronicznego
    drums.events.push_back({0, {0xC9, 0}});
    for (int k = 0; k < 53; k++) drums.note(k * 96, 40, 9, 35 + k);
    drums.events.push_back({53 * 96, {0xC9, 24}});
    for (int k = 0; k < 53; k++) drums.note((54 + k) * 96, 40, 9, 35 + k);
    for (int k = 0; k < 40; k++) drums.note(166 * 96 + k * 12, 10, 9, k % 3 ? 36 : 45); // przerywaja sie nawzajem
    drums.program(0, 47);
    for (int k = 0; k < 24; k++) drums.note((108 + 2 * k) * 96, 90, 0, 36 + k);
    const auto kit = drums.save("d");
    const auto beats = FamiTrackerExport::make(MidiFile(kit), {});
    std::filesystem::remove(kit);
    limits(*beats, "perkusja");
    check(beats->module.samples.size() > 10, "perkusja: liczba probek");
    check(std::ranges::any_of(beats->module.instruments.back().keys, [](const auto& k) { return k.second.level != ftm::DPCM_REST; }), "perkusja: uderzenia bez skoku");
}

// Kazdy rodzaj znacznikow, a w module: skok na poczatek petli, tempo i nuty po powrocie.
void loops() {
    const auto text = [](const char* s) {
        std::vector<uint8_t> e = {0xFF, 6, static_cast<uint8_t>(std::strlen(s))};
        e.insert(e.end(), s, s + std::strlen(s));
        return e;
    };
    const auto control = [](int c, int v) { return std::vector<uint8_t>{0xB0, static_cast<uint8_t>(c), static_cast<uint8_t>(v)}; };
    using Marks = std::vector<std::pair<int, std::vector<uint8_t>>>; // cwiercnuta, zdarzenie
    const auto song = [](const Marks& marks) {
        Song s = waltzAfterMarch();
        for (const auto& [beat, e] : marks) s.events.push_back({beat * 96, e});
        const auto path = s.save("e");
        MidiFile file(path);
        std::filesystem::remove(path);
        return file;
    };
    struct Case { const char* name; Marks marks; double from, to; }; // from < 0: bez petli
    const std::vector<Case> cases = {
        {"loopStart/loopEnd", {{4, text("loopStart")}, {25, text("loopEnd")}}, 4, 25},
        {"[ ]", {{8, text("[")}, {22, text("]")}}, 8, 22},
        {"track_LoopStart", {{8, text("SMF_x_Track_1_LoopStart")}}, 8, 27.9375},
        {"Loop Loop", {{4, text("Loop")}, {16, text("Loop")}, {27, text("Loop")}}, 4, 16},
        {"Begin Loop, Loop", {{4, text("Begin Loop")}, {16, text("Loop")}}, 4, 16},
        {"tylko Loop", {{4, text("Loop")}}, -1, 0},
        {"RPG Maker", {{8, control(111, 0)}}, 8, 27.9375},
        {"HMI", {{4, control(110, 0)}, {16, control(111, 0)}}, 4, 16},
        {"XMI", {{0, control(111, 127)}, {4, control(116, 0)}, {5, control(116, 2)}, {6, control(117, 127)}, {16, control(117, 127)}}, 4, 16},
        {"EMIDI bez petli", {{0, control(110, 127)}, {0, control(111, 4)}}, -1, 0},
        {"pusta", {{8, text("loopStart")}, {8, text("loopEnd")}}, 8, 27.9375},
    };
    for (const auto& c : cases) {
        const MidiFile file = song(c.marks);
        const std::string name = std::string("petla ") + c.name;
        check(file.loop.has_value() == (c.from >= 0), name + (file.loop ? ": niepotrzebna" : ": brak"));
        if (!file.loop || c.from < 0) continue;
        check(std::abs(file.loop->from - c.from) < 1e-6 && std::abs(file.loop->to - c.to) < 1e-6, name + ": " + std::to_string(file.loop->from) + " - " + std::to_string(file.loop->to));
        FamiTrackerOptions o;
        o.loop = true;
        const auto made = FamiTrackerExport::make(file, o);
        limits(*made, name);
        const auto& frame = made->grid.frames[made->grid.loopFrame];
        check(std::abs(made->grid.rows[frame.first].beat - c.from) < 1e-6 && std::abs(made->grid.rows.back().beat - c.to) < 1e-6, name + ": patterny nie pokrywaja petli");
        const auto& last = made->module.patterns[ftm::Dpcm][static_cast<size_t>(made->module.frames.back()[ftm::Dpcm])][made->grid.frames.back().rows - 1];
        check(std::ranges::contains(last.effects, std::pair(ftm::Jump, static_cast<uint8_t>(made->grid.loopFrame))), name + ": brak skoku");
        const auto& first = made->module.patterns[ftm::Dpcm][static_cast<size_t>(made->module.frames[made->grid.loopFrame][ftm::Dpcm])][0];
        const bool faster = std::ranges::any_of(first.effects, [](const auto& e) { return e.first == ftm::Speed; });
        check(faster == (c.from < 16 && c.to > 16), name + ": tempo po powrocie");
        const double seconds = c.to <= 16 ? (c.to - c.from) * 0.5 : (16 - c.from) * 0.5 + (c.to - 16) * 60.0 / 90.0, made_ = static_cast<double>(made->grid.rows.back().tick - made->take.loopTick) / 240.0;
        check(std::abs(made_ - seconds) < 0.05, name + ": dlugosc obiegu " + std::to_string(made_));
    }

    check(song({{28, control(111, 0)}}).once && !song({{28, control(111, 0)}}).loop && !song({}).once, "petla z samej ciszy: utwor gra raz");

    // Znacznik nieco przed taktem przesuwa sie na niego, a nuta trzymana przez poczatek petli zaczyna sie w nim od nowa.
    Song s;
    s.program(0, 16), s.program(1, 80);
    s.note(0, 8 * 96, 0, 48), s.note(8 * 96, 7 * 96, 0, 50);
    for (int i = 0; i < 16; i++) s.note(i * 96, 80, 1, 60 + i);
    s.events.push_back({4 * 96 - 10, text("loopStart")}), s.events.push_back({16 * 96 - 10, text("loopEnd")});
    const auto path = s.save("f");
    FamiTrackerOptions o;
    o.loop = true;
    const auto held = FamiTrackerExport::make(MidiFile(path), o);
    std::filesystem::remove(path);
    const size_t row = held->grid.frames[held->grid.loopFrame].first;
    check(std::abs(held->grid.rows[row].beat - 4.0) < 1e-6, "petla: poczatek na takcie");
    const auto notes = notesAt(*held, row);
    check(std::ranges::contains(notes, 48 - 24 + 12) && std::ranges::contains(notes, 64 - 24), "petla: trzymana nuta nie wraca"); // bas gra trojkat, zapisany oktawe wyzej
    check(std::abs(held->grid.rows.back().beat - 16.0) < 1e-6, "petla: koniec na takcie");
}

void program(const std::wstring& exe) {
    const auto song = waltzAfterMarch().save("c");
    const auto folder = std::filesystem::temp_directory_path() / ("nesvrc6_out_" + std::to_string(_getpid()));
    const auto run = [&](std::vector<std::wstring> args) {
        args.insert(args.begin(), L"\"" + exe + L"\"");
        std::vector<const wchar_t*> list;
        for (const auto& a : args) list.push_back(a.c_str());
        list.push_back(nullptr);
        return _wspawnv(_P_WAIT, exe.c_str(), list.data());
    };
    const auto quoted = [](const std::filesystem::path& p) { return L"\"" + p.wstring() + L"\""; };
    check(run({L"-q", L"-f", L"wav,ftm,nsf,nes", L"-o", quoted(folder), quoted(song)}) == 0, "program: eksport");
    for (const auto& [extension, magic] : {std::pair{".wav", "RIFF"}, std::pair{".ftm", "FamiTracker Module"}, std::pair{".nsf", "NESM\x1A"}, std::pair{".nes", "NES\x1A"}}) {
        std::ifstream in(folder / (song.stem().string() + extension), std::ios::binary);
        std::string head(std::strlen(magic), '\0');
        in.read(head.data(), static_cast<std::streamsize>(head.size()));
        check(head == magic, std::string("program: plik ") + extension);
    }
    std::cout << "(nastepne komunikaty o bledach sa oczekiwane)\n" << std::flush;
    check(run({L"-f", L"ftm", L"-o", quoted(folder), quoted(song)}) == 2, "program: nie nadpisuje bez pytania");
    check(run({L"-f", L"ftm", L"--row", L"1/7", quoted(song)}) == 2, "program: zla opcja");
    check(run({L"-f", L"nsf", L"-o", quoted(folder), quoted(folder / "brak.mid")}) == 1, "program: brak pliku");
    std::filesystem::remove_all(folder);
    std::filesystem::remove(song);
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    modules();
    loops();
    if (argc > 1) program(argv[1]);
    std::cout << (failures ? "NIEUDANE: " + std::to_string(failures) : "OK") << "\n";
    return failures ? 1 : 0;
}
