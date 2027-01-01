#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

// Czytnik Standard MIDI File: splaszcza sciezki do jednej listy z czasem w sekundach.
struct MidiFileEvent {
    double seconds = 0.0;
    double beat = 0.0; // cwiercnuty od poczatku
    uint8_t status = 0, d1 = 0, d2 = 0;
    int port = -1;              // -1 = wszystkie
    std::vector<uint8_t> sysex; // z bajtem F0
};

class MidiFile {
public:
    std::vector<MidiFileEvent> events;
    double duration = 0.0;
    // Zmiany tempa i metrum, zawsze z wpisem na poczatku. Beat to cwiercnuta.
    struct Tempo { double beat = 0.0, seconds = 0.0, bpm = 120.0; };
    struct Meter { double beat = 0.0; int numerator = 4, denominator = 4; double bar() const { return 4.0 * numerator / denominator; } };
    std::vector<Tempo> tempos{{}};
    std::vector<Meter> meters{{}};

    // Petla: od `from` do `to` (cwiercnuty), potem znowu od `from`.
    struct Loop { double from = 0.0, to = 0.0, fromSeconds = 0.0, toSeconds = 0.0; };
    std::optional<Loop> loop;   // wedlug znacznikow w pliku
    bool once = false;          // petla obejmuje sama cisze na koncu: utwor ma zagrac raz (dzingle RPG Makera)
    std::optional<Loop> repeat; // tylko w wyniku looped(): utwor konczy sie razem z petla

    std::set<int> ports; // porty, na ktorych graja nuty poza perkusja (kanal 10)

    explicit MidiFile(const std::filesystem::path& path) : MidiFile(read(path)) {}
    explicit MidiFile(std::vector<uint8_t> bytes) : data(std::move(bytes)) {
        if (data.size() > 20 && std::string_view(reinterpret_cast<const char*>(data.data()), 4) == "RIFF" && data[8] == 'R' && data[9] == 'M') // .rmi: zwykly plik MIDI w opakowaniu
            data.erase(data.begin(), data.begin() + 20);
        size_t p = 0;
        if (data.size() < 14 || data[0] != 'M' || data[1] != 'T')
            throw std::runtime_error("not a MIDI file");
        const int division = data[12] << 8 | data[13];
        if (division == 0 || (division & 0x8000 && (division & 0xFF) == 0))
            throw std::runtime_error("the MIDI file has a wrong time division");
        p = 8 + be32(4);
        std::vector<Raw> raw;
        while (p + 8 <= data.size()) {
            const size_t length = be32(p + 4);
            const bool track = data[p] == 'M' && data[p + 1] == 'T' && data[p + 2] == 'r' && data[p + 3] == 'k';
            const size_t end = std::min(data.size(), p + 8 + length);
            if (track)
                parseTrack(p + 8, end, raw);
            p = end;
        }
        std::ranges::stable_sort(raw, {}, &Raw::tick);
        const double ticksPerBeat = division & 0x8000 ? 0.5 * (256 - (division >> 8)) * (division & 0xFF) : division;
        double seconds = 0.0, tickSeconds = division & 0x8000 ? 1.0 / ((256 - (division >> 8)) * (division & 0xFF)) : 0.5 / division;
        uint64_t last = 0;
        for (Raw& r : raw) {
            seconds += static_cast<double>(r.tick - last) * tickSeconds;
            last = r.tick;
            if (r.tempo) {
                if (!(division & 0x8000)) {
                    tickSeconds = r.tempo * 1e-6 / division;
                    const double beat = static_cast<double>(r.tick) / ticksPerBeat;
                    if (tempos.back().beat >= beat) tempos.pop_back();
                    tempos.push_back({beat, seconds, 6e7 / r.tempo});
                }
                continue;
            }
            if (r.numerator) {
                const double beat = static_cast<double>(r.tick) / ticksPerBeat;
                if (meters.back().beat >= beat) meters.pop_back();
                meters.push_back({beat, r.numerator, r.denominator});
                continue;
            }
            r.event.seconds = seconds;
            r.event.beat = static_cast<double>(r.tick) / ticksPerBeat;
            events.push_back(std::move(r.event));
        }
        duration = seconds;
        data.clear();
        findLoop(ticksPerBeat, last);
    }

    // Kanaly roznych portow MIDI maja te same numery, a uklad jest jeden: gra port, ktory ma najwiecej nut. -1 = jest jeden.
    int mainPort() const {
        if (ports.size() < 2) return -1;
        std::map<int, int> notes;
        for (const auto& e : events)
            if ((e.status & 0xF0) == 0x90 && e.d2) notes[e.port]++;
        return std::ranges::max_element(notes, {}, [](const auto& n) { return n.second; })->first;
    }

    double secondsAt(double beat) const {
        const Tempo& t = tempoAt(beat);
        return t.seconds + (beat - t.beat) * 60.0 / t.bpm;
    }

    // Utwor uciety na koncu petli. Gdy miedzy jej poczatkiem a kreska taktowa nic sie nie zaczyna, cala petla przesuwa sie na kreske:
    // brzmi tak samo, a modul moze zaczac tam pattern.
    MidiFile looped() const {
        MidiFile out = *this;
        if (!loop) return out;
        double shift = 0.0;
        const auto [before, after] = barLines(loop->from);
        if (loop->from - before < 0.02 && !startsIn(before, loop->from)) shift = before - loop->from;
        else if (!startsIn(loop->from, after)) shift = after - loop->from;
        const double end = std::min(loop->to, loop->to + shift);
        std::erase_if(out.meters, [&](const Meter& m) { return m.beat >= end - EPSILON && m.beat > 0.0; });
        std::erase_if(out.tempos, [&](const Tempo& t) { return t.beat >= end - EPSILON && t.beat > 0.0; });
        if (const double bpm = tempoAt(loop->from).bpm; shift > 0.0 && out.tempos.back().bpm != bpm) out.tempos.push_back({end, out.secondsAt(end), bpm}); // to juz przesuniety poczatek petli
        Loop r{loop->from + shift, loop->to + shift};
        r.fromSeconds = out.secondsAt(r.from), r.toSeconds = out.duration = out.secondsAt(r.to);
        out.repeat = r;
        std::erase_if(out.events, [&](const MidiFileEvent& e) { return e.beat >= end - EPSILON; });
        std::map<std::tuple<int, int, int>, int> held;
        for (const auto& e : out.events) {
            const int kind = e.status & 0xF0;
            if (kind != 0x80 && kind != 0x90) continue;
            int& n = held[{e.port, e.status & 15, e.d1}];
            n = kind == 0x90 && e.d2 ? n + 1 : std::max(0, n - 1);
        }
        for (const auto& [key, n] : held)
            for (int i = 0; i < n; i++) {
                MidiFileEvent off;
                off.seconds = r.toSeconds, off.beat = r.to, off.status = static_cast<uint8_t>(0x80 | std::get<1>(key)), off.d1 = static_cast<uint8_t>(std::get<2>(key)), off.port = std::get<0>(key);
                out.events.push_back(std::move(off));
            }
        return out;
    }

private:
    static constexpr double EPSILON = 1e-6; // cwiercnuty

    static std::vector<uint8_t> read(const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }

    const Tempo& tempoAt(double beat) const {
        const auto t = std::ranges::upper_bound(tempos, beat, {}, &Tempo::beat);
        return t == tempos.begin() ? *t : *std::prev(t);
    }
    bool startsIn(double a, double b) const {
        return std::ranges::any_of(events, [&](const MidiFileEvent& e) { return (e.status & 0xF0) == 0x90 && e.d2 && e.beat >= a - EPSILON && e.beat < b - EPSILON; });
    }
    std::pair<double, double> barLines(double at) const { // ostatnia nie pozniej niz `at` i nastepna
        size_t meter = 0;
        for (double beat = 0.0;;) {
            while (meter + 1 < meters.size() && meters[meter + 1].beat <= beat + EPSILON) meter++;
            double next = beat + meters[meter].bar();
            if (meter + 1 < meters.size()) next = std::min(next, meters[meter + 1].beat);
            if (next > at + EPSILON) return {beat, next};
            beat = next;
        }
    }

    // --- petla ---
    enum class Mark { Start, End, Again, C110, C111, C116, C117 }; // Again: samo "Loop"
    struct Found { Mark mark; uint64_t tick; };
    std::vector<Found> marks;
    uint64_t trackEnd = 0;

    void readText(uint64_t tick, size_t p, size_t n) {
        std::string s;
        for (size_t i = 0; i < n; i++)
            if (const char c = static_cast<char>(data[p + i]); (c >= 'a' && c <= 'z') || c == '[' || c == ']') s += c;
            else if (c >= 'A' && c <= 'Z') s += static_cast<char>(c - 'A' + 'a');
        const auto ends = [&](std::initializer_list<const char*> list) { return std::ranges::any_of(list, [&](const char* x) { return s.ends_with(x); }); };
        if (s == "[" || ends({"loopstart", "loopbegin", "startloop", "beginloop"})) marks.push_back({Mark::Start, tick});
        else if (s == "]" || ends({"loopend", "endloop"})) marks.push_back({Mark::End, tick});
        else if (s == "loop") marks.push_back({Mark::Again, tick});
    }

    // Znaczniki tekstowe, potem kontrolery: 116/117 (EMIDI, XMI), 110/111 (HMI), samo 111 (RPG Maker). Bez konca petla siega konca pliku.
    void findLoop(double ticksPerBeat, uint64_t lastEvent) {
        std::ranges::stable_sort(marks, {}, &Found::tick);
        const uint64_t end = std::max(trackEnd, lastEvent);
        const auto first = [&](Mark m, uint64_t after = 0) -> std::optional<uint64_t> {
            for (const Found& f : marks)
                if (f.mark == m && f.tick >= after) return f.tick;
            return {};
        };
        const auto last = [&](Mark m) -> std::optional<uint64_t> {
            for (size_t i = marks.size(); i-- > 0;)
                if (marks[i].mark == m) return marks[i].tick;
            return {};
        };
        uint64_t from = 0, to = 0;
        if (const auto start = first(Mark::Start); start || first(Mark::End)) {
            from = start.value_or(0);
            to = first(Mark::End, from + 1).value_or(first(Mark::Again, from + 1).value_or(end));
        } else if (const auto once = first(Mark::Again); once && first(Mark::Again, *once + 1)) { // "Loop" stoi przy kazdym powtorzeniu
            from = *once, to = *first(Mark::Again, *once + 1);
        } else if (const auto emidi = first(Mark::C116)) {
            from = *emidi, to = last(Mark::C117).value_or(end);
        } else if (const auto hmi = first(Mark::C110)) {
            from = *hmi, to = last(Mark::C111).value_or(0);
        } else if (const auto rpg = first(Mark::C111)) {
            from = *rpg, to = end;
        }
        marks.clear();
        Loop l{static_cast<double>(from) / ticksPerBeat, static_cast<double>(to) / ticksPerBeat};
        once = from > 0 && to == end && !startsIn(l.from, l.to);
        if (l.to < l.from + 1.0 || !startsIn(l.from, l.to)) return;
        l.fromSeconds = secondsAt(l.from), l.toSeconds = secondsAt(l.to);
        loop = l;
    }

    struct Raw {
        uint64_t tick = 0;
        uint32_t tempo = 0;
        MidiFileEvent event;
        int numerator = 0, denominator = 4;
    };
    std::vector<uint8_t> data;

    size_t be32(size_t p) const {
        return static_cast<size_t>(data[p]) << 24 | static_cast<size_t>(data[p + 1]) << 16 | static_cast<size_t>(data[p + 2]) << 8 | data[p + 3];
    }
    uint32_t vlq(size_t& p, size_t end) const {
        uint32_t v = 0;
        while (p < end) {
            const uint8_t b = data[p++];
            v = v << 7 | (b & 0x7F);
            if (!(b & 0x80))
                break;
        }
        return v;
    }
    void parseTrack(size_t p, size_t end, std::vector<Raw>& out) {
        uint64_t tick = 0;
        int port = 0;
        uint8_t running = 0;
        while (p < end) {
            tick += vlq(p, end);
            if (p >= end)
                break;
            uint8_t status = data[p];
            if (status & 0x80)
                p++;
            else
                status = running;
            if (status == 0xFF) {
                if (p >= end)
                    break;
                const uint8_t type = data[p++];
                const uint32_t n = vlq(p, end);
                if (type == 0x51 && n >= 3 && p + 3 <= end)
                    out.push_back({tick, static_cast<uint32_t>(data[p] << 16 | data[p + 1] << 8 | data[p + 2]), {}});
                if (type == 0x58 && n >= 2 && p + 2 <= end && data[p] && data[p] <= 32 && data[p + 1] <= 5)
                    out.push_back({tick, 0, {}, data[p], 1 << data[p + 1]});
                if ((type == 1 || type == 6 || type == 7) && n <= 64 && p + n <= end)
                    readText(tick, p, n);
                if (type == 0x21 && n >= 1 && p < end)
                    port = data[p];
                p += n;
                if (type == 0x2F) {
                    trackEnd = std::max(trackEnd, tick);
                    break;
                }
            } else if (status == 0xF0 || status == 0xF7) {
                const uint32_t n = vlq(p, end);
                if (status == 0xF0 && p + n <= end) {
                    Raw r{tick, 0, {}};
                    r.event.status = 0xF0;
                    r.event.sysex.push_back(0xF0);
                    r.event.sysex.insert(r.event.sysex.end(), data.begin() + static_cast<long long>(p), data.begin() + static_cast<long long>(p + n));
                    out.push_back(std::move(r));
                }
                p += n;
            } else if (status >= 0x80 && status < 0xF0) {
                running = status;
                Raw r{tick, 0, {}};
                r.event.status = status;
                r.event.port = port;
                const bool two = (status & 0xE0) != 0xC0;
                if (p + (two ? 2 : 1) > end)
                    break;
                r.event.d1 = data[p++];
                if (two)
                    r.event.d2 = data[p++];
                if ((status & 0xF0) == 0xB0) {
                    const int c = r.event.d1;
                    if (c == 110 || c == 111 || c == 117 || (c == 116 && r.event.d2 == 0)) // 116 z inna wartoscia: skonczona liczba powtorzen
                        marks.push_back({c == 110 ? Mark::C110 : c == 111 ? Mark::C111 : c == 116 ? Mark::C116 : Mark::C117, tick});
                }
                if ((status & 0xF0) == 0x90 && (status & 0x0F) != 9 && r.event.d2)
                    ports.insert(port);
                out.push_back(std::move(r));
            } else {
                break;
            }
        }
    }
};
