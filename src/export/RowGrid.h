#pragma once
#include "../midi/MidiFile.h"
#include "FtmFile.h"
#include <cmath>
#include <optional>
#include <stdexcept>

// ============================================================================
// Rzedy i patterny FamiTrackera dla utworu MIDI: rzad jest zawsze ta sama czescia cwiercnuty, pattern obejmuje cale takty,
// a zmiany tempa i metrum trafiaja na swoje miejsca. Zegar rzedow liczy sie tak samo jak w FamiTrackerze.
// ============================================================================
struct GridOptions {
    int hz = 240;
    int rowsPerBeat = 0;    // na cwiercnute, 0 = dobierz
    int barsPerPattern = 0; // 0 = dobierz
    bool exact = true;      // nuty obok rzedu zostaja na swoim miejscu (Gxx); false = kazda na najblizszym rzedzie
    bool loop = false;      // utwor bedzie sie powtarzal
};

class RowGrid {
public:
    struct Row {
        double beat = 0.0, beats = 0.25;
        long tick = 0;            // takt silnika, w ktorym rzad sie zaczyna
        int speed = 0, tempo = 0; // != 0: zmiana na tym rzedzie
    };
    struct Frame { size_t first = 0, rows = 0; };

    std::vector<Row> rows; // i jeden za koncem
    std::vector<Frame> frames;
    int hz, rowsPerBeat = 4, patternRows = 64, barRows = 16, beatRows = 4, speed = 6, tempo = 150;
    size_t loopFrame = 0; // dokad wraca zapetlony utwor
    int merged = 0; // ile patternow ma polaczone puste rzedy
    MidiFile song;  // te same zdarzenia przesuniete na zegar FamiTrackera

    RowGrid(const MidiFile& file, const GridOptions& o) : hz(o.hz), song(file), o(o) {
        measure(file);
        layOutBars(file);
        rowsPerBeat = o.rowsPerBeat ? o.rowsPerBeat : chooseRows(file);
        while (!layOutFrames(file)) {
            if (rowsPerBeat < 2) throw std::runtime_error("the song is too long for a FamiTracker module (128 frames)");
            rowsPerBeat /= rowsPerBeat % 2 ? 3 : 2;
        }
        runClock();
        warp(file);
    }

    size_t rowAt(long tick) const { // rzad, w ktorym jest takt
        const auto i = std::ranges::upper_bound(rows, tick, {}, &Row::tick);
        return std::min(rows.size() - 2, static_cast<size_t>(std::max<long long>(0, i - rows.begin() - 1)));
    }

private:
    struct Bar { double beat, beats; int numerator, denominator; };
    struct Group { size_t bar, bars; int step; }; // step: ile zwyklych rzedow miesci sie w jednym
    static constexpr double SNAP = 0.012;     // s; o tyle nuta moze sie przesunac, zeby zaczac sie rowno z rzedem
    static constexpr double TOGETHER = 0.045; // s; tyle rozjezdza sie akord grany na zywo
    static constexpr double SNAP_END = 0.035; // s; koniec nuty slychac mniej

    GridOptions o;
    std::vector<Bar> bars;
    double firstBeat = 0.0, lastBeat = 0.0;

    static bool isOn(const MidiFileEvent& e) { return (e.status & 0xF0) == 0x90 && e.d2; }
    static bool isOff(const MidiFileEvent& e) { return (e.status & 0xF0) == 0x80 || ((e.status & 0xF0) == 0x90 && !e.d2); }

    double secondsAt(double beat) const { return song.secondsAt(beat); }
    bool startsLoop(double beat) const { return song.repeat && std::abs(beat - song.repeat->from) < 1e-6; }

    void measure(const MidiFile& file) {
        bool any = false;
        for (const auto& e : file.events) {
            if (isOn(e) && !std::exchange(any, true)) firstBeat = e.beat;
            if (isOn(e) || isOff(e)) lastBeat = std::max(lastBeat, e.beat);
        }
        if (!any) throw std::runtime_error("the song has no notes");
    }

    void layOutBars(const MidiFile& file) {
        size_t meter = 0;
        const double from = song.repeat ? song.repeat->from : 1e18, stop = song.repeat ? song.repeat->to - 1e-6 : lastBeat + 0.5;
        for (double beat = 0.0; beat < stop;) {
            while (meter + 1 < file.meters.size() && file.meters[meter + 1].beat <= beat + 1e-6) meter++;
            const auto& m = file.meters[meter];
            double next = beat + m.bar();
            if (meter + 1 < file.meters.size()) next = std::min(next, file.meters[meter + 1].beat); // urwany takt
            for (double start = beat; start < std::min(next, stop) - 1e-6;) { // poczatek i koniec petli tez dziela takt
                double end = start < from - 1e-6 ? std::min(next, from) : next;
                if (song.repeat) end = std::min(end, song.repeat->to);
                if (end > firstBeat + 1e-6 || start >= from - 1e-6) bars.push_back({start, end - start, m.numerator, m.denominator}); // puste takty na poczatku pomijamy
                start = end;
            }
            beat = next;
        }
    }

    // Najrzadsze rzedy, przy ktorych nuty trafiaja w siatke prawie tak czesto, jak sie w ogole da, i nie zlewaja sie w jednym rzedzie.
    int chooseRows(const MidiFile& file) const {
        struct Score { int rows; double hits = 0.0, lost = 0.0; };
        std::vector<Score> scores;
        for (const int rows : {4, 3, 6, 8, 12, 16}) {
            double hits = 0.0, chance = 0.0, lost = 0.0;
            int count = 0, steps = 0;
            std::array<double, 16> last;
            last.fill(-1.0);
            for (const auto& e : file.events) {
                if (!isOn(e)) continue;
                const double x = e.beat * rows, rowSeconds = (secondsAt(e.beat + 1.0 / rows) - secondsAt(e.beat));
                const double tolerance = std::min(0.25, SNAP / rowSeconds);
                count++;
                chance += 2.0 * tolerance;
                hits += std::abs(x - std::round(x)) <= tolerance;
                double& before = last[e.status & 15u];
                if (before >= 0.0 && secondsAt(e.beat) - secondsAt(before) > TOGETHER) steps++, lost += std::floor(x + tolerance) == std::floor(before * rows + tolerance);
                before = e.beat;
            }
            chance /= count, hits /= count;
            scores.push_back({rows, chance < 0.95 ? std::max(0.0, (hits - chance) / (1.0 - chance)) : 0.0, steps ? lost / steps : 0.0});
        }
        const double best = std::ranges::max(scores, {}, &Score::hits).hits;
        const Score* fallback = &*std::ranges::max_element(scores, {}, &Score::hits);
        for (const Score& s : scores) {
            if (best > 0.4 && s.hits < 0.72 * best) continue; // ponizej 0,4 utwor nagrano bez siatki
            if (s.lost <= 0.025) return s.rows;
            if (s.lost < fallback->lost - 0.01) fallback = &s;
        }
        return fallback->rows;
    }

    size_t rowsIn(const Bar& b) const { return std::max<size_t>(1, static_cast<size_t>(std::lround(b.beats * rowsPerBeat))); }

    // false: nie miesci sie w 128 patternach.
    bool layOutFrames(const MidiFile& file) {
        // Zajete rzedy kazdego taktu.
        std::vector<std::vector<bool>> busy;
        for (const Bar& b : bars) busy.emplace_back(rowsIn(b));
        for (const auto& e : file.events) {
            if (!isOn(e) && !isOff(e)) continue;
            auto b = std::ranges::upper_bound(bars, e.beat + 1e-6, {}, &Bar::beat);
            if (b == bars.begin()) continue;
            --b;
            const auto rows = static_cast<long>(rowsIn(*b));
            const double x = (e.beat - b->beat) / b->beats * static_cast<double>(rows);
            const double rowSeconds = (secondsAt(b->beat + b->beats) - secondsAt(b->beat)) / static_cast<double>(rows);
            const bool near = std::abs(x - std::round(x)) * rowSeconds <= (isOn(e) ? SNAP : SNAP_END);
            const long r = near || !o.exact ? std::lround(x) : static_cast<long>(x);
            if (r < rows) busy[static_cast<size_t>(b - bars.begin())][static_cast<size_t>(std::max(0l, r))] = true;
        }
        size_t longest = 1;
        for (const Bar& b : bars) longest = std::max(longest, rowsIn(b));
        const Bar& usual = commonBar();
        if (longest > ftm::MAX_ROWS) return false;

        size_t count = static_cast<size_t>(o.barsPerPattern);
        if (!count)
            for (count = 8; count > 1 && count * rowsIn(usual) > 64;) count /= 2;
        for (;; count *= 2) {
            if (count > 1 && count * rowsIn(usual) > ftm::MAX_ROWS) return false;
            std::vector<Group> groups;
            for (size_t i = 0; i < bars.size(); i++) {
                const bool room = !groups.empty() && groups.back().bars < count && !startsLoop(bars[i].beat) && bars[groups.back().bar].beats == bars[i].beats
                                  && (groups.back().bars + 1) * rowsIn(bars[i]) <= (o.barsPerPattern ? ftm::MAX_ROWS : std::max(count * rowsIn(usual), rowsIn(bars[i])));
                if (room) groups.back().bars++;
                else groups.push_back({i, 1, 1});
            }
            // Za duzo patternow: dwa sasiednie, w ktorych co drugi rzad jest pusty, zajmuja jeden.
            merged = 0;
            for (bool changed = true; changed && groups.size() > ftm::MAX_FRAMES;) {
                changed = false;
                std::vector<Group> next;
                for (size_t i = 0; i < groups.size(); i++) {
                    const bool pair = i + 1 < groups.size() && groups.size() - (i - next.size()) > ftm::MAX_FRAMES && canMerge(groups[i], groups[i + 1], busy);
                    if (!pair) {
                        next.push_back(groups[i]);
                        continue;
                    }
                    next.push_back({groups[i].bar, groups[i].bars + groups[i + 1].bars, groups[i].step * 2});
                    i++;
                    changed = true;
                }
                groups = std::move(next);
            }
            if (groups.size() > ftm::MAX_FRAMES) continue;
            build(groups, usual);
            return true;
        }
    }

    const Bar& commonBar() const {
        const Bar* best = &bars.front();
        size_t most = 0;
        for (const Bar& b : bars)
            if (const auto n = static_cast<size_t>(std::ranges::count(bars, b.beats, &Bar::beats)); n > most) most = n, best = &b;
        return *best;
    }

    bool canMerge(const Group& a, const Group& b, const std::vector<std::vector<bool>>& busy) const {
        if (startsLoop(bars[b.bar].beat) || a.bars != b.bars || a.step != b.step || bars[a.bar].beats != bars[b.bar].beats) return false;
        const auto step = static_cast<size_t>(a.step * 2);
        if (rowsIn(bars[a.bar]) % step) return false;
        for (size_t i = a.bar; i < b.bar + b.bars; i++)
            for (size_t r = 0; r < busy[i].size(); r++)
                if (busy[i][r] && r % step) return false;
        return true;
    }

    void build(const std::vector<Group>& groups, const Bar& usual) {
        rows.clear(), frames.clear();
        patternRows = 1;
        for (const Group& g : groups) {
            Frame f{rows.size(), 0};
            if (startsLoop(bars[g.bar].beat)) loopFrame = frames.size();
            for (size_t i = g.bar; i < g.bar + g.bars; i++) {
                const size_t n = rowsIn(bars[i]) / static_cast<size_t>(g.step);
                for (size_t r = 0; r < n; r++) rows.push_back({bars[i].beat + bars[i].beats * static_cast<double>(r) / static_cast<double>(n), bars[i].beats / static_cast<double>(n)});
            }
            f.rows = rows.size() - f.first;
            merged += g.step > 1;
            patternRows = std::max(patternRows, static_cast<int>(f.rows));
            frames.push_back(f);
        }
        barRows = static_cast<int>(rowsIn(usual));
        const bool compound = usual.denominator == 8 && usual.numerator % 3 == 0; // 6/8 liczy sie na trzy osemki
        beatRows = std::max(1, static_cast<int>(std::lround(rowsPerBeat * (compound ? 1.5 : 4.0 / usual.denominator))));
    }

    // Tempo i speed, ktore daja `ratio` = tempo / speed; najchetniej takie, przy ktorym tempo to po prostu BPM.
    static std::pair<int, int> chooseTempo(double ratio, int natural, int current) {
        const auto fits = [&](int s) { return s >= 1 && s <= 31 && std::lround(ratio * s) >= 32 && std::lround(ratio * s) <= 255; };
        for (const int s : {current, natural, natural / 2, natural * 2})
            if (fits(s)) return {s, static_cast<int>(std::lround(ratio * s))};
        std::pair<int, int> best{1, std::clamp(static_cast<int>(std::lround(ratio)), 32, 255)};
        double error = 1e9;
        for (int s = 1; s <= 31; s++) {
            const int t = std::clamp(static_cast<int>(std::lround(ratio * s)), 32, 255);
            if (const double e = std::abs(t / (ratio * s) - 1.0); e < error - 0.002) error = e, best = {s, t};
        }
        return best;
    }

    void runClock() {
        long tick = 0;
        int accumulator = 0, s = 0, t = 0, loopSpeed = 0, loopTempo = 0;
        Row& back = rows[frames[loopFrame].first];
        for (Row& r : rows) {
            const double bpm = 60.0 * r.beats / (secondsAt(r.beat + r.beats) - secondsAt(r.beat)), ratio = bpm / (24.0 * r.beats);
            const double now = s ? static_cast<double>(t) / s : 0.0;
            if (!s || std::abs(ratio / now - 1.0) > 0.015) {
                const auto [ns, nt] = chooseTempo(ratio, std::max(1, static_cast<int>(std::lround(24.0 * r.beats))), s);
                if (!s) speed = ns, tempo = nt;
                else {
                    if (ns != s) r.speed = ns;
                    if (nt != t) r.tempo = nt;
                }
                s = ns, t = nt;
            }
            if (&r == &back) loopSpeed = s, loopTempo = t;
            r.tick = tick;
            const int down = t * 24 / s;
            do {
                if (accumulator <= 0) accumulator += 60 * hz - t * 24 % s;
                accumulator -= down;
                tick++;
            } while (accumulator > 0);
        }
        if (o.loop && s != loopSpeed) back.speed = loopSpeed; // po powrocie tempo ma byc takie jak za pierwszym razem
        if (o.loop && t != loopTempo) back.tempo = loopTempo;
        rows.push_back({rows.back().beat + rows.back().beats, rows.back().beats, tick});
    }

    double tickAt(double beat) const { // moze byc przed poczatkiem albo za koncem
        auto r = std::ranges::upper_bound(rows, beat, {}, &Row::beat);
        if (r == rows.begin()) return 0.0;
        if (--r; r + 1 == rows.end()) return static_cast<double>(r->tick) + (beat - r->beat) * hz * 0.5;
        return static_cast<double>(r->tick) + (beat - r->beat) / r->beats * static_cast<double>((r + 1)->tick - r->tick);
    }
    long nearestRow(double tick) const {
        const size_t i = rowAt(static_cast<long>(tick));
        const long a = rows[i].tick, b = rows[i + 1].tick;
        return tick - static_cast<double>(a) <= static_cast<double>(b) - tick ? a : b;
    }

    void warp(const MidiFile& file) {
        const size_t n = file.events.size();
        std::vector<double> at(n);
        std::map<std::pair<int, int>, std::pair<double, double>> down; // klawisz -> poczatek nuty w pliku i na rzedzie
        std::array<double, 256> lastOn, nextOn;
        lastOn.fill(-1.0), nextOn.fill(1e18);
        const auto channel = [](const MidiFileEvent& e) { return static_cast<size_t>((std::max(0, e.port) & 15) << 4 | (e.status & 15)); };
        const auto snapped = [&](double t, double limit) {
            const auto row = static_cast<double>(nearestRow(t));
            return !o.exact || std::abs(row - t) <= limit * hz ? row : std::round(t);
        };
        for (size_t i = 0; i < n; i++) {
            const auto& e = file.events[i];
            const double t = tickAt(e.beat);
            const size_t c = channel(e);
            const std::pair key{static_cast<int>(c), static_cast<int>(e.d1)};
            if (isOn(e)) {
                at[i] = snapped(t, SNAP);
                lastOn[c] = at[i], down[key] = {t, at[i]};
                continue;
            }
            at[i] = t;
            if (isOff(e) && down.contains(key)) {
                const auto [from, start] = down[key];
                const double end = snapped(t, std::min(SNAP_END, 0.3 * (t - from) / hz));
                at[i] = end > start ? end : o.exact ? std::max(start + 1.0, std::round(t)) : static_cast<double>(rows[std::min(rows.size() - 1, rowAt(static_cast<long>(start)) + 1)].tick);
            }
            at[i] = std::max(at[i], e.status == 0xF0 ? 0.0 : lastOn[c]);
        }
        // Zmiana ustawien sprzed nuty nie moze wypasc po niej.
        double nextAny = 1e18;
        for (size_t i = n; i-- > 0;) {
            const auto& e = file.events[i];
            const size_t c = channel(e);
            if (isOn(e)) nextOn[c] = std::min(nextOn[c], at[i]), nextAny = std::min(nextAny, at[i]);
            else at[i] = std::min(at[i], e.status == 0xF0 ? nextAny : nextOn[c]);
        }
        for (size_t i = 0; i < n; i++) song.events[i].seconds = at[i] / hz;
        std::ranges::stable_sort(song.events, {}, &MidiFileEvent::seconds);
        song.duration = static_cast<double>(rows.back().tick) / hz;
        if (song.repeat) song.repeat->fromSeconds = static_cast<double>(rows[frames[loopFrame].first].tick) / hz, song.repeat->toSeconds = song.duration;
    }
};
