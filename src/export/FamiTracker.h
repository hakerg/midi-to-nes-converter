#pragma once
#include "FtmFile.h"
#include "InstrumentNames.h"
#include "RowGrid.h"
#include "Take.h"
#include <limits>
#include <numeric>
#include <span>
#include <tuple>

// ============================================================================
// Utwor jako modul FamiTrackera: nuty na rzedach, brzmienie w instrumentach, a w kolumnach tylko to, co sie zmienia.
// ----------------------------------------------------------------------------
// Najpierw RowGrid przesuwa zdarzenia MIDI na zegar FamiTrackera i silnik gra taki utwor (Take). Z nagrania powstaja kolejno:
//   odcinki      jedna nuta na kanale (Span)
//   instrumenty  typowa obwiednia programu jako makro glosnosci, do tego wypelnienie
//   zapis        nuty, a na kolejnych rzedach poprawki: nasladuje granie FamiTrackera i dopisuje glosnosc albo wysokosc
//                dopiero, gdy ta odbiega od nagrania
// ============================================================================
struct FamiTrackerOptions {
    GridOptions grid;
    bool vrc6 = true, detune = true, loop = false;
    std::string title, artist, copyright;
    std::function<bool(double)> progress;
};

class FamiTrackerExport {
    FamiTrackerOptions o;

public:
    RowGrid grid;
    Take take; // utwor na zegarze FamiTrackera
    ftm::Module module;
    struct Info {
        int notes = 0, lost = 0; // lost: druga nuta kanalu w tym samym rzedzie
        int moved = 0;           // zagrane o rzad pozniej z tego samego powodu
        int delayed = 0;         // nuty z Gxx
        int skipped = 0, merged = 0, rowsPerBeat = 0;
        int denser = 0; // takty z krotszymi rzedami niz reszta
    } info;
    std::vector<size_t> crowded; // rzedy, w ktorych nuta przepadla albo sie przesunela

    FamiTrackerExport(const MidiFile& file, const FamiTrackerOptions& options) : FamiTrackerExport(RowGrid(file, options.grid), options) {}
    FamiTrackerExport(RowGrid rows, const FamiTrackerOptions& options) : o(options), grid(std::move(rows)), take(grid.song, takeOptions(options)) {
        info.skipped = take.skipped, info.merged = grid.merged, info.rowsPerBeat = grid.rowsPerBeat;
        for (const GridPart& p : grid.parts) info.denser += static_cast<double>(p.rows) > p.beats * grid.rowsPerBeat + 1.0;
        module.title = o.title, module.artist = o.artist, module.copyright = o.copyright;
        module.vrc6 = o.vrc6, module.hz = grid.hz, module.speed = grid.speed, module.tempo = grid.tempo;
        module.rows = grid.patternRows, module.beatRows = grid.beatRows, module.barRows = grid.barRows;
        for (auto& c : cells) c.resize(grid.rows.size() - 1);
        findSpans();
        findDrums();
        // FamiTracker eksportuje do NSF tylko moduly, w ktorych instrumenty mieszcza sie obok jego odtwarzacza.
        for (longest = ftm::MAX_ITEMS;; longest = longest * 2 / 3) {
            makeInstruments();
            if (macroBytes() <= MACRO_BYTES || longest < 24) break;
        }
        for (const int jump : {2, 4, 8, 16, 32, 1000}) // zwykle wystarcza pierwszy; za duzo wersji probek: licznik moze przeskoczyc na poczatku dalej
            if (writeSamples(jump)) break;
        for (size_t c = 0; c < ftm::CHANNELS; c++) {
            if (c == ftm::Dpcm) continue;
            writeChannel(c);
            if (o.loop) closeLoop(c);
        }
        writeFlow();
        cutPatterns();
    }

    // Dokladnosc jest wazniejsza od czytelnosci: gdy rzedy sa dobierane, dopoki choc jedna nuta nie ma swojego, sa dwa razy gestsze.
    // Gdy caly utwor juz sie tak nie miesci, gestsze sa tylko takty, ktore tego potrzebuja, az zabraknie miejsca takze na to.
    static std::unique_ptr<FamiTrackerExport> make(const MidiFile& original, FamiTrackerOptions options) {
        options.loop &= !original.once;
        const MidiFile file = options.loop ? original.looped() : original;
        options.grid.loop = options.loop;
        int attempt = 0;
        const auto play = [&](RowGrid grid) {
            FamiTrackerOptions now = options;
            if (options.progress) now.progress = [&options, done = 1.0 - std::exp2(-attempt)](double x) { return options.progress(done + (1.0 - done) * 0.5 * x); };
            attempt++;
            return std::make_unique<FamiTrackerExport>(std::move(grid), now);
        };
        auto best = play(RowGrid(file, options.grid));
        if (options.grid.rowsPerBeat) return best;
        std::vector<size_t> crowded = best->crowded;
        RowGrid grid = best->grid;
        for (bool everywhere = true, room = true; room && !crowded.empty();) {
            GridOptions next = options.grid;
            next.rowsPerBeat = grid.rowsPerBeat * (everywhere ? 2 : 1);
            RowGrid denser = everywhere ? RowGrid(file, next) : grid;
            if (everywhere && !denser.fits) {
                everywhere = false;
                continue;
            }
            if (!everywhere) {
                denser.fits = false;
                for (size_t most = grid.parts.size(); most && !denser.fits; most /= 2) {
                    next.parts = grid.denser(crowded, most);
                    if (next.parts.empty()) break;
                    denser = RowGrid(file, next);
                    room = most == grid.parts.size(); // zmiescily sie tylko niektore: wiecej juz sie nie da
                }
                if (!denser.fits) break;
            }
            grid = std::move(denser);
            auto now = play(grid);
            crowded = now->crowded;
            const auto worse = [](const FamiTrackerExport& e) { return std::pair(e.info.lost, e.info.moved); };
            if (worse(*now) < worse(*best)) best = std::move(now);
        }
        return best;
    }

private:
    using Cell = ftm::Cell;
    static constexpr double LEAST_GAIN = 0.35; // o ile log2 glosnosci musi sie poprawic, by dopisac glosnosc w srodku nuty
    static constexpr size_t MACRO_BYTES = 4600; // odtwarzacz z VRC6 zajmuje 7158 z 12288 bajtow
    size_t longest = ftm::MAX_ITEMS;            // makra
    static constexpr float FEW_CENTS = 6.0f;   // mniejsze roznice stroju pomijamy

    // Wspolne brzmienie: z takich samych grup powstaje jeden instrument.
    struct Sound {
        int chip = 0; // 0 pulse 2A03, 1 pulse VRC6, 2 pila, 3 trojkat, 4 szum
        int program = 0; // GM; szum: numer dzwieku perkusji
        int duty = 0;
        auto operator<=>(const Sound&) const = default;
    };
    struct Span {
        size_t voice = 0;    // MELODIC_VOICES = szum
        long from = 0, to = 0, released = -1;
        int note = 0;        // indeks nuty FamiTrackera
        int instrument = -1;
        Sound sound;
        bool last = false;   // po nim kanal milknie
    };
    // Makro glosnosci: do `release` gra i czeka, po puszczeniu idzie dalej.
    struct Shape {
        std::vector<int> items;
        int release = -1; // -1: brak
        int full = 15;    // wartosc, od ktorej zaczyna sie wybrzmienie
        bool wide = false;
        int at(long age, long sinceRelease) const {
            const auto last = static_cast<long>(items.size()) - 1;
            if (release < 0) return items[static_cast<size_t>(std::min(age, last))];
            return items[static_cast<size_t>(sinceRelease < 0 ? std::min<long>(age, release) : std::min(last, release + sinceRelease))];
        }
        int out(int value, int column) const {
            if (!value || !column) return 0;
            return std::max(1, wide ? ((value + 1) * (column + 1) - 1) / 16 : value * column / 15);
        }
    };

    std::array<std::vector<Cell>, ftm::CHANNELS> cells;
    std::array<std::vector<Span>, MELODIC_VOICES + 1> spans;
    std::vector<Shape> shapes; // instrumentow
    std::map<Sound, int> instrumentOf;

    static TakeOptions takeOptions(const FamiTrackerOptions& o) {
        TakeOptions t;
        t.tickRate = o.grid.hz, t.vrc6 = o.vrc6, t.detune = o.detune, t.progress = o.progress;
        t.mostSamples = MOST_SAMPLES, t.joins = true;
        return t;
    }
    static size_t channelOf(size_t voice) {
        switch (voice) {
        case PULSE1: return ftm::Pulse1;
        case PULSE2: return ftm::Pulse2;
        case VRC_PULSE1: return ftm::Vrc1;
        case VRC_PULSE2: return ftm::Vrc2;
        case SAW: return ftm::Saw;
        case TRIANGLE: return ftm::Triangle;
        default: return ftm::Noise;
        }
    }
    static size_t voiceOf(size_t channel) {
        for (size_t v = 0; v <= MELODIC_VOICES; v++)
            if (channelOf(v) == channel) return v;
        return MELODIC_VOICES;
    }

    // --- wysokosc ---
    static int limitOf(size_t voice) { return voice == PULSE1 || voice == PULSE2 || voice == TRIANGLE ? 0x7FF : 0xFFF; }
    static double exactPeriod(size_t voice, double note) { // note: indeks FamiTrackera, 0 = C-0 = MIDI 24
        return NesChip::CPU_CLOCK / (voice == SAW ? 14.0 : 16.0) / (440.0 * std::exp2((note + 24.0 - 69.0) / 12.0)) - 1.0;
    }
    static int periodOf(size_t voice, int note) { return std::min(limitOf(voice), static_cast<int>(std::lround(exactPeriod(voice, note)))); }
    static float shownPitch(size_t voice, float midi) { return midi - 24.0f + (voice == TRIANGLE ? 12.0f : 0.0f); } // trojkat brzmi oktawe nizej, niz pokazuje edytor
    static int playable(size_t voice, int note) {
        while (note < ftm::NOTES - 12 && (note < 0 || exactPeriod(voice, note) > limitOf(voice) + 0.5)) note += 12;
        while (note >= ftm::NOTES) note -= 12;
        return note;
    }

    // --- glosnosc nagrania ---
    int heard(size_t voice, long tick) const { // w rejestrze
        if (tick < 0 || tick >= static_cast<long>(take.chip.size())) return 0;
        const ChipState& s = take.chip[static_cast<size_t>(tick)];
        switch (voice) {
        case PULSE1: return s.pulse[0].volume;
        case PULSE2: return s.pulse[1].volume;
        case VRC_PULSE1: return s.vrcPulse[0].volume;
        case VRC_PULSE2: return s.vrcPulse[1].volume;
        case SAW: return s.saw.rate;
        case TRIANGLE: return s.triangle.on ? 15 : 0;
        default: return s.noise.volume;
        }
    }
    double wanted(size_t voice, long tick) const { // przed zaokragleniem
        if (tick < 0 || tick >= static_cast<long>(take.ticks.size())) return 0.0;
        const auto t = static_cast<size_t>(tick);
        if (voice == MELODIC_VOICES) return take.chip[t].noise.volume;
        const double a = take.ticks[t].voices[voice].amplitude;
        switch (voice) {
        case TRIANGLE: return a > 0.0 ? 15.0 : 0.0;
        case SAW: return std::min(42.0, a * 30.0);
        case VRC_PULSE1:
        case VRC_PULSE2: return std::min(15.0, a * 13.05);
        default: return std::min(15.0, a * 15.0);
        }
    }

    // --- odcinki ---
    void findSpans() {
        for (size_t v = 0; v < MELODIC_VOICES; v++) {
            auto& list = spans[v];
            Voice before;
            for (size_t t = 0; t < take.ticks.size(); t++) {
                const Voice& now = take.ticks[t].voices[v];
                const auto tick = static_cast<long>(t);
                if (now.noteId == 0) {
                    if (before.noteId) list.back().to = tick, list.back().last = true;
                } else {
                    const bool again = tick == take.loopTick && now.sounding; // po powrocie kanal gra co innego, wiec nuta musi zaczac sie od nowa
                    const bool same = !again && now.noteId == before.noteId;
                    if (!same) {
                        if (before.noteId) list.back().to = tick;
                        start(v, tick, now);
                    }
                    if (!now.sounding && list.back().released < 0) list.back().released = tick;
                }
                before = now;
            }
            if (before.noteId) list.back().to = static_cast<long>(take.ticks.size()), list.back().last = true;
        }
        { // szum
            int before = -1;
            auto& list = spans[MELODIC_VOICES];
            for (size_t t = 0; t < take.ticks.size(); t++) {
                const int now = take.ticks[t].noise;
                if (now == before) continue;
                if (before >= 0) list.back().to = static_cast<long>(t), list.back().last = now < 0;
                before = now;
                if (now < 0) continue;
                const DrumSound& s = take.hits[static_cast<size_t>(now)].sound;
                Span span{.voice = MELODIC_VOICES, .from = static_cast<long>(t), .note = 16 + 15 - s.noisePeriod, .sound = {}};
                span.sound = {.chip = 4, .program = now};
                list.push_back(span);
            }
            if (before >= 0) list.back().to = static_cast<long>(take.ticks.size()), list.back().last = true;
        }
    }

    void start(size_t v, long tick, const Voice& now) {
        Span s{.voice = v, .from = tick, .sound = {}};
        s.sound.chip = v == SAW ? 2 : v == TRIANGLE ? 3 : v == VRC_PULSE1 || v == VRC_PULSE2 ? 1 : 0;
        s.sound.duty = s.sound.chip == 1 ? now.duty : s.sound.chip == 0 ? (now.duty >= 6 ? 2 : now.duty >= 3 ? 1 : 0) : 0;
        s.sound.program = now.program ? static_cast<int>(now.program - PROGRAM_TABLE.data()) : 123;
        const float pitch = now.program ? now.steady : now.pitch;
        s.note = playable(v, static_cast<int>(std::lround(shownPitch(v, pitch))));
        spans[v].push_back(std::move(s));
    }

    // Uderzenia szumu o tym samym brzmieniu dostaja ten sam numer.
    std::vector<DrumSound> drums;
    static auto identity(const DrumSound& s) { return std::tuple(s.program, s.program >= 0 ? 0 : s.key, s.decayFrames, s.riseFrames, s.shortMode, s.pitchDrop); }
    void findDrums() {
        for (Span& s : spans[MELODIC_VOICES]) {
            const DrumSound& sound = take.hits[static_cast<size_t>(s.sound.program)].sound;
            const auto at = std::ranges::find(drums, identity(sound), identity);
            s.sound.program = static_cast<int>(at - drums.begin());
            if (at == drums.end()) drums.push_back(sound);
        }
    }
    static std::string nameOf(const DrumSound& s) {
        if (s.program >= 0) return PROGRAM_NAMES[static_cast<size_t>(s.program)];
        return s.key >= 27 && s.key <= 87 ? DRUM_NAMES[static_cast<size_t>(s.key - 27)] : "Drum";
    }

    // --- instrumenty ---
    // Typowa glosnosc nut tej grupy w kolejnych taktach, 0..1 wzgledem ich szczytu.
    std::vector<double> typical(const std::vector<const Span*>& group, float attackMs) const {
        const auto window = static_cast<long>(0.06 * grid.hz + attackMs * 0.003 * grid.hz) + 1;
        std::vector<std::vector<double>> curves;
        for (const Span* s : group) {
            const long end = std::min(s->released >= 0 ? s->released : s->to, s->from + static_cast<long>(ftm::MAX_ITEMS));
            std::vector<double> c;
            double peak = 0.0;
            for (long t = s->from; t < end; t++) {
                c.push_back(wanted(s->voice, t));
                if (t - s->from < window) peak = std::max(peak, c.back());
            }
            if (peak < 1.0) continue;
            for (size_t i = 0; i < c.size() && c[i] == 0.0; i++) // przerwa przed powtorzona nuta to nie jest narastanie
                if (const auto first = std::ranges::find_if(c, [](double x) { return x > 0.0; }); first != c.end()) c[i] = *first;
            for (double& x : c) x /= peak;
            curves.push_back(std::move(c));
            if (curves.size() >= 400) break;
        }
        std::vector<double> out, values;
        const size_t enough = std::max<size_t>(1, curves.size() / 12);
        for (size_t t = 0; t < ftm::MAX_ITEMS; t++) {
            values.clear();
            for (const auto& c : curves)
                if (t < c.size()) values.push_back(c[t]);
            if (values.size() < enough) break;
            std::ranges::nth_element(values, values.begin() + static_cast<long long>(values.size() / 2));
            out.push_back(values[values.size() / 2]);
        }
        if (out.empty()) out.push_back(1.0);
        return out;
    }

    // Ile taktow nuty tej grupy zwykle wybrzmiewaja po puszczeniu klawisza; `usual`, gdy zadna nie zdazyla.
    double fadeOf(const std::vector<const Span*>& group, double usual) const {
        std::vector<long> fades;
        for (const Span* s : group) {
            if (s->released < 0 || !heard(s->voice, s->released)) continue;
            long t = s->released;
            while (t < s->to && heard(s->voice, t)) t++;
            if (t < s->to || s->last) fades.push_back(t - s->released);
        }
        if (fades.empty()) return usual;
        std::ranges::nth_element(fades, fades.begin() + static_cast<long long>(fades.size() / 2));
        return static_cast<double>(fades[fades.size() / 2]);
    }

    static int level(double x, int full) { return x <= 0.001 ? 0 : std::clamp(static_cast<int>(std::lround(x * full)), 1, full); }

    Shape shapeOf(const Sound& sound, const std::vector<const Span*>& group) const {
        Shape s;
        if (sound.chip == 3) return {.items = {15, 0}, .release = 0};
        if (sound.chip == 4) {
            const DrumSound& d = drums[static_cast<size_t>(sound.program)];
            const long length = static_cast<long>(static_cast<double>(std::min(d.riseFrames + d.decayFrames, 100000)) * grid.hz / 60.0) + 1;
            for (long t = 0; t < std::min(length, static_cast<long>(ftm::MAX_ITEMS)); t++) // uderzen nie skracamy: nic ich potem nie poprawi
                s.items.push_back(level(d.envelope(static_cast<int>(t * 60.0 / grid.hz + 0.01)), 15));
            if (length > static_cast<long>(ftm::MAX_ITEMS)) s.items = {15}; // trwa dluzej niz makro: glosnosc w kolumnie
            trim(s.items);
            return s;
        }
        const Program& p = PROGRAM_TABLE[static_cast<size_t>(sound.program)];
        int full = 15;
        if (sound.chip == 2) { // 64 stopnie: makro siega tyle, ile najglosniejsza nuta, zeby kolumna miala drobniejsze stopnie
            double loudest = 0.0;
            for (const Span* x : group)
                for (long t = x->from; t < x->to; t += 3) loudest = std::max(loudest, wanted(x->voice, t));
            full = std::clamp(static_cast<int>(std::ceil(loudest)), 15, 42);
        }
        s.wide = sound.chip == 2;
        const double rate = std::max(1.0f, p.releaseRate);
        const auto tail = static_cast<size_t>(std::clamp(fadeOf(group, 28.0 / rate * grid.hz), 1.0, std::min(0.7 * grid.hz, 168.0))); // najwyzej 0,7 s i dwie trzecie makra
        std::vector<double> body = typical(group, p.attackMs);
        if (const size_t room = std::max<size_t>(8, longest > tail + 1 ? longest - tail - 1 : 0); body.size() > room) body.resize(room);
        for (const double x : body) s.items.push_back(std::max(1, level(x, full))); // zera w makrze nic juz nie podniesie, a ucisza kolumna
        trim(s.items);
        const int hold = s.items.back();
        s.full = hold * 2 >= full * 0.85 ? hold : full; // podtrzymywany wybrzmiewa od swojego poziomu, gasnacy od kolumny
        s.release = static_cast<int>(s.items.size()) - 1;
        for (size_t i = 1; i <= tail; i++) {
            const int v = level(std::pow(10.0, -rate * static_cast<double>(i) / grid.hz / 20.0), s.full);
            s.items.push_back(i == tail ? 0 : v);
        }
        return s;
    }
    static void trim(std::vector<int>& items) {
        while (items.size() > 1 && items.back() == items[items.size() - 2]) items.pop_back();
    }

    size_t macroBytes() const {
        size_t n = module.instruments.size() * 10;
        for (const auto& chip : module.sequences)
            for (const auto& kind : chip)
                for (const auto& q : kind) n += q.items.size() + 4;
        return n;
    }

    void makeInstruments() {
        module.instruments.clear(), module.sequences = {}, shapes.clear(), instrumentOf.clear();
        std::map<Sound, std::vector<const Span*>> bySound, byShape; // obwiednia zalezy tylko od ukladu i programu
        const auto family = [](Sound s) { s.duty = 0; return s; };
        for (const auto& list : spans)
            for (const Span& s : list) bySound[s.sound].push_back(&s), byShape[family(s.sound)].push_back(&s);
        std::map<Sound, Shape> shapeBy;
        for (const auto& [sound, group] : byShape) shapeBy[sound] = shapeOf(sound, group);

        struct Draft { Sound sound; size_t uses; };
        std::vector<Draft> drafts;
        for (const auto& [sound, group] : bySound) drafts.push_back({sound, group.size()});
        std::map<Sound, Sound> replaced;
        const size_t most = ftm::MAX_INSTRUMENTS - 1; // jeden dla probek
        while (drafts.size() > most) { // najrzadszy dolacza do najbardziej podobnego
            size_t worst = 0, target = 0;
            double cheapest = 1e18;
            for (size_t a = 0; a < drafts.size(); a++)
                for (size_t b = 0; b < drafts.size(); b++) {
                    const Sound &x = drafts[a].sound, &y = drafts[b].sound;
                    if (a == b || x.chip != y.chip) continue;
                    const Shape &p = shapeBy[family(x)], &q = shapeBy[family(y)];
                    double cost = std::abs(x.duty - y.duty) * 1.5 + (x.chip == 4 && drums[static_cast<size_t>(x.program)].shortMode != drums[static_cast<size_t>(y.program)].shortMode ? 30.0 : 0.0);
                    for (long t = 0; t < 60; t++) cost += std::abs(p.at(t * grid.hz / 60, -1) - q.at(t * grid.hz / 60, -1)) / 15.0;
                    cost = (cost + 0.1) * static_cast<double>(drafts[a].uses);
                    if (cost < cheapest) cheapest = cost, worst = a, target = b;
                }
            if (cheapest >= 1e18) break;
            for (auto& [from, to] : replaced)
                if (to == drafts[worst].sound) to = drafts[target].sound;
            replaced[drafts[worst].sound] = drafts[target].sound;
            drafts[target].uses += drafts[worst].uses;
            drafts.erase(drafts.begin() + static_cast<long long>(worst));
        }

        // Kolejnosc: melodyczne wedlug pierwszego uzycia, na koncu perkusja.
        std::map<Sound, long> first;
        for (const auto& list : spans)
            for (const Span& s : list) {
                const Sound& sound = replaced.contains(s.sound) ? replaced[s.sound] : s.sound;
                const auto [i, fresh] = first.try_emplace(sound, s.from);
                if (!fresh) i->second = std::min(i->second, s.from);
            }
        std::ranges::sort(drafts, {}, [&](const Draft& d) { return std::tuple(d.sound.chip == 4, first[d.sound], d.sound); });
        for (const Draft& d : drafts) {
            instrumentOf[d.sound] = static_cast<int>(module.instruments.size());
            shapes.push_back(shapeBy[family(d.sound)]);
            module.instruments.push_back(describe(d.sound, shapes.back()));
        }
        for (const auto& [from, to] : replaced) instrumentOf[from] = instrumentOf.at(to);
        for (auto& list : spans)
            for (Span& s : list) s.instrument = instrumentOf.at(s.sound);
    }

    ftm::Instrument describe(const Sound& s, const Shape& shape) {
        ftm::Instrument in;
        in.vrc6 = s.chip == 1 || s.chip == 2;
        ftm::Sequence volume;
        volume.items.assign(shape.items.begin(), shape.items.end());
        volume.release = shape.release;
        volume.setting = shape.wide;
        in.macros[ftm::Volume] = module.addSequence(in.vrc6, ftm::Volume, volume);
        if (s.chip == 4) {
            const DrumSound& d = drums[static_cast<size_t>(s.program)];
            in.name = nameOf(d);
            if (d.shortMode) in.macros[ftm::Duty] = module.addSequence(false, ftm::Duty, {.items = {1}});
            if (d.pitchDrop) {
                ftm::Sequence drop;
                for (int i = 0; i * 60 < 4 * grid.hz; i++) drop.items.push_back(static_cast<int8_t>(i * 60 < 2 * grid.hz ? -2 : -1));
                drop.items.push_back(0);
                in.macros[ftm::Arpeggio] = module.addSequence(false, ftm::Arpeggio, drop);
            }
            return in;
        }
        in.name = PROGRAM_NAMES[static_cast<size_t>(s.program)];
        if (s.chip < 2) {
            in.macros[ftm::Duty] = module.addSequence(in.vrc6, ftm::Duty, {.items = {static_cast<int8_t>(s.duty)}});
            static constexpr std::array<const char*, 8> WIDTHS = {"6%", "12%", "19%", "25%", "31%", "37%", "44%", "50%"};
            in.name += std::string(" ") + WIDTHS[static_cast<size_t>(s.chip ? s.duty : s.duty == 0 ? 1 : s.duty == 1 ? 3 : 7)];
        }
        return in;
    }

    // --- DPCM ---
    // We wtyczce poziom DPCM wraca po probce na srodek. FamiTracker tego nie robi: poziom zostaje, gdzie skonczyl sie beben, zmienia
    // glosnosc trojkata i szumu, a nastepne uderzenie skacze na srodek z trzaskiem. Dlatego kazda probka sama wraca lagodnie na srodek.
    // Uderzenie, ktore przerywa inne, gra wersje probki zaczynajaca sie od poziomu, na ktorym licznik wlasnie stoi, wiec bez skoku.
    static constexpr size_t MOST_BYTES = 4081; // w probce
    static constexpr size_t MOST_SAMPLES = 64; // w module
    static int stepped(int level, bool up) { return up ? level + (level < 126 ? 2 : 0) : level - (level > 1 ? 2 : 0); }

    static std::vector<uint8_t> returning(std::span<const uint8_t> sample, int rate, int start) {
        static constexpr double PER_SECOND = 1000.0; // jednostek $4011; szybciej byloby slychac
        const double change = PER_SECOND * NesChip::DMC_PERIODS[static_cast<size_t>(rate)] / NesChip::CPU_CLOCK;
        for (size_t kept = std::min(sample.size(), MOST_BYTES);; kept -= 32) { // za dluga: skracamy koniec
            std::vector<uint8_t> data(sample.begin(), sample.begin() + static_cast<long long>(kept));
            int level = start;
            for (const uint8_t b : data)
                for (int i = 0; i < 8; i++) level = stepped(level, b >> i & 1);
            double wanted = level;
            while (data.size() < MOST_BYTES) {
                uint8_t b = 0;
                for (int i = 0; i < 8; i++) { // bity 1 i 0 na przemian to stala, przewaga jednych to powolny zjazd
                    wanted = wanted > ftm::DPCM_REST ? std::max<double>(ftm::DPCM_REST, wanted - change) : std::min<double>(ftm::DPCM_REST, wanted + change);
                    const bool up = level < wanted || (level == wanted && i % 2 == 0);
                    level = stepped(level, up);
                    b = static_cast<uint8_t>(b | up << i);
                }
                data.push_back(b);
                if (std::abs(level - ftm::DPCM_REST) <= 2 && std::abs(wanted - ftm::DPCM_REST) <= 2.0) break; // 8 bitow nie zmienia parzystosci krokow
            }
            if (data.size() >= MOST_BYTES && kept > 64) continue;
            data.resize((data.size() + 14) / 16 * 16 + 1, 0xAA);
            return data;
        }
    }

    struct Level { // poziom DPCM w module
        const std::vector<uint8_t>* data = nullptr;
        double from = 0.0, perTick = 0.0; // takt poczatku, bitow na takt
        size_t bit = 0;
        int value = ftm::DPCM_REST;
        void play(const std::vector<uint8_t>& sample, long tick, double bits, int start) {
            data = &sample, from = static_cast<double>(tick), perTick = bits, bit = 0, value = start;
        }
        int at(long tick) {
            if (!data) return value;
            const auto end = std::min(data->size() * 8, static_cast<size_t>(std::max(0.0, (static_cast<double>(tick) - from) * perTick)));
            for (; bit < end; bit++) value = stepped(value, (*data)[bit >> 3] >> (bit & 7) & 1);
            return value;
        }
        void stop(long tick) { at(tick), data = nullptr; }
    };

    // Kazde uderzenie gra swoja probke w wersji, ktorej poczatek lezy najwyzej `most` krokow od obecnego poziomu licznika.
    // false: nie zmiescily sie w module.
    bool writeSamples(int most) {
        cells[ftm::Dpcm].assign(cells[ftm::Dpcm].size(), {});
        module.samples.clear(), crowded.clear();
        info.notes = info.lost = info.moved = info.delayed = 0;
        bool room = true;
        struct Version { const uint8_t* sample; int rate, start, key; }; // start: poziom licznika
        std::vector<Version> versions;
        std::map<int, std::vector<uint8_t>> played;                 // klawisz -> bajty; adresy sie nie zmieniaja
        std::map<const uint8_t*, std::string> soundOf;              // nazwa glownego dzwieku; kolejne odmiany (glosnosc, ogony) maja numery
        std::map<std::string, int> variants;
        std::map<const uint8_t*, std::string> names;
        ftm::Instrument kit;
        kit.name = "DPCM drums";
        Level level;
        long before = -1;
        const auto hit = [&](size_t row, long tick, const ChipState& c, const DrumSound& s) {
            const int now = level.at(tick), start = std::abs(now - ftm::DPCM_REST) <= most ? ftm::DPCM_REST : now;
            const auto jump = [&](const Version& v) { return v.sample == c.sample.data() && v.rate == c.sampleRate ? std::abs(v.start - now) : 1001; };
            auto v = std::ranges::min_element(versions, {}, jump);
            if (v == versions.end() || jump(*v) > most) {
                if (module.samples.size() >= MOST_SAMPLES) return void(room = false);
                int k = std::clamp((s.program >= 0 ? s.key : s.setupKey ? s.setupKey : s.key) - 24 + (start != ftm::DPCM_REST ? 36 : 0), 0, ftm::NOTES - 1);
                for (int tries = 0; kit.keys.contains(k) && tries < ftm::NOTES; tries++) k = (k + 1) % ftm::NOTES; // klawisz perkusji GM, a gdy zajety, nastepny wolny
                const std::string sound = nameOf(s);
                if (soundOf.try_emplace(c.sample.data(), sound).second) {
                    const int number = ++variants[sound];
                    names[c.sample.data()] = sound + (number > 1 ? " " + std::to_string(number) : "");
                }
                ftm::Sample out{names[c.sample.data()] + (start != ftm::DPCM_REST ? " (from " + std::to_string(start) + ")" : ""), returning(c.sample, c.sampleRate, start)};
                played[k] = out.data;
                const auto same = std::ranges::find_if(module.samples, [&](const ftm::Sample& x) { return x.data == out.data; });
                kit.keys[k] = {static_cast<int>(same - module.samples.begin()), c.sampleRate, start};
                if (same == module.samples.end()) module.samples.push_back(std::move(out));
                v = versions.insert(versions.end(), {c.sample.data(), static_cast<int>(c.sampleRate), start, k});
            }
            place(ftm::Dpcm, row, tick, v->key, 0);
            level.play(played[v->key], tick, NesChip::CPU_CLOCK / NesChip::DMC_PERIODS[static_cast<size_t>(c.sampleRate)] / grid.hz, v->start);
        };
        for (size_t t = 0; t < take.chip.size(); t++) {
            const ChipState& c = take.chip[t];
            if (c.dpcm != ChipState::Dpcm::Play && c.dpcm != ChipState::Dpcm::Stop) continue;
            const auto tick = static_cast<long>(t);
            const size_t row = grid.rowAt(tick);
            Cell& cell = cells[ftm::Dpcm][row];
            if (c.dpcm == ChipState::Dpcm::Stop) {
                if (cell.empty()) cell.note = ftm::RELEASE, level.stop(grid.rows[row].tick);
                continue;
            }
            const DrumSound& s = take.hits[static_cast<size_t>(take.ticks[t].sample)].sound;
            info.notes++;
            if (cell.note && cell.note < ftm::RELEASE) { // dwa uderzenia w rzedzie: drugie na nastepnym, gdy blizej
                const bool later = row + 2 < grid.rows.size() && grid.rows[row + 1].tick - tick < tick - before;
                if (later) hit(row + 1, grid.rows[row + 1].tick, c, s), info.moved++;
                else info.lost++;
                crowded.push_back(row);
                continue;
            }
            hit(row, tick, c, s);
            before = tick;
        }
        // Do pierwszego uderzenia FamiTracker trzyma poziom 0. === dlatego, ze jego odtwarzacz NSF bez zadnej nuty na poczatku zeruje poziom.
        if (Cell& first = cells[ftm::Dpcm][0]; !first.note) first.note = ftm::RELEASE, add(first, ftm::Dac, ftm::DPCM_REST);
        if (!room) return false;
        if (kit.keys.empty()) return true;
        const int at = static_cast<int>(module.instruments.size());
        for (Cell& c : cells[ftm::Dpcm])
            if (c.note && c.note < ftm::RELEASE) c.instrument = at;
        module.instruments.push_back(std::move(kit));
        return true;
    }

    void place(size_t channel, size_t row, long tick, int note, int instrument) {
        Cell cell;
        cell.setNote(note);
        cell.instrument = instrument;
        if (const long late = tick - grid.rows[row].tick; late > 0) cell.effects.emplace_back(ftm::Delay, static_cast<uint8_t>(std::min(255l, late))), info.delayed++;
        cells[channel][row] = std::move(cell);
    }

    // --- zapis kanalu ---
    struct Player { // co teraz robi FamiTracker
        const Shape* shape = nullptr;
        long from = 0, released = -1;
        int column = 15, note = 0, fine = 0x80, apart = 0, vibrato = 0; // apart: odstrojenie w krokach timera
        bool gliding = false;
        int volume(long t, int c) const { return shape->out(shape->at(t - from, released < 0 ? -1 : t - released), c); }
    };

    static double distance(double a, double b) { return std::abs(std::log2((a + 0.5) / (b + 0.5))); }
    double error(const Player& p, size_t voice, long a, long b, int column) const {
        double sum = 0.0;
        for (long t = a; t < b; t++) sum += distance(heard(voice, t), p.volume(t, column));
        return sum / static_cast<double>(std::max(1l, b - a));
    }
    int bestColumn(const Player& p, size_t voice, long a, long b) const {
        int best = p.column;
        double least = error(p, voice, a, b, best) - 1e-6;
        for (int c = 0; c <= 15; c++)
            if (const double e = error(p, voice, a, b, c); e < least) least = e, best = c;
        return best;
    }

    void writeChannel(size_t channel) {
        const size_t voice = voiceOf(channel);
        auto& list = spans[voice];
        auto& column = cells[channel];
        const auto& rows = grid.rows;
        Player p;

        // Kazdy odcinek dostaje rzad. Gdy w jednym zaczynaja sie dwa, zostaje dluzszy albo drugi przechodzi na nastepny.
        std::vector<std::pair<size_t, const Span*>> notes;
        for (Span& s : list) {
            info.notes++;
            size_t row = grid.rowAt(s.from);
            if (!notes.empty() && notes.back().first >= row) {
                crowded.push_back(row);
                const Span& other = *notes.back().second;
                const bool next = row + 2 < rows.size() && s.to > rows[row + 1].tick + 1 && rows[row + 1].tick - s.from < s.from - other.from;
                if (notes.back().first == row && next) s.from = rows[++row].tick, info.moved++;
                else {
                    info.lost++;
                    if (s.to - s.from > s.from - other.from) notes.back() = {notes.back().first, &s};
                    continue;
                }
            }
            notes.emplace_back(row, &s);
        }

        for (size_t i = 0; i < notes.size(); i++) {
            const auto& [row, span] = notes[i];
            const Span& s = *span;
            const long start = std::max(s.from, rows[row].tick);
            const bool follows = i + 1 < notes.size();
            const long next = follows ? std::max(notes[i + 1].second->from, rows[notes[i + 1].first].tick) : std::numeric_limits<long>::max();
            const size_t nextRow = follows ? notes[i + 1].first : rows.size() - 1;
            const long end = std::min(s.to, next);
            place(channel, row, start, s.note, s.instrument);
            Cell& cell = column[row];
            p.shape = &shapes[static_cast<size_t>(s.instrument)];
            p.from = start, p.released = -1;
            const int before = p.note;
            p.note = s.note;
            if (voice != TRIANGLE) {
                const long until = std::max(start + 1, std::min(end, rows[std::min(rows.size() - 1, row + 2)].tick));
                p.column = 15;
                p.column = bestColumn(p, voice, start, s.released > start ? std::min(until, s.released) : until);
                cell.volume = p.column;
            }
            const bool tonal = voice != MELODIC_VOICES;
            if (tonal) tune(cell, p, s, row, start, end, before, true);

            // Koniec nuty: puszczenie klawisza, a bez niego zwykle uciecie.
            long release = s.released >= 0 && s.released < end ? s.released : -1;
            bool cut = false;
            if (release < 0 && s.last && end < next && p.volume(end, p.column) > 0) release = end, cut = true;
            size_t releaseRow = rows.size();
            if (release >= 0 && next - release > grid.hz / 60) {
                releaseRow = grid.rowAt(release);
                if (releaseRow == row) { // Puszczona w tym samym rzedzie: uciecie Sxx, puszczenie na nastepnym albo wcale, co blizsze nagraniu.
                    const long until = std::min(next, rows[std::min(rows.size() - 1, row + 4)].tick), later = rows[row + 1].tick;
                    const auto apart = [&](long released, long silent) {
                        Player q = p;
                        double sum = 0.0;
                        for (long t = release; t < until; t++) q.released = t >= released ? released : -1, sum += distance(heard(voice, t), t >= silent ? 0 : q.volume(t, q.column));
                        return sum;
                    };
                    const double cutting = release - start < 128 ? apart(until, release) : 1e18, releasing = row + 1 < nextRow ? apart(later, until) : 1e18;
                    if (cutting <= std::min(releasing, apart(until, until))) {
                        add(cell, ftm::Cut, static_cast<int>(std::max(1l, release - start)));
                        continue;
                    }
                    if (row + 1 >= nextRow) continue; // wybrzmiewa do nastepnej nuty
                    release = later, releaseRow = row + 1, cut = false;
                } else if (releaseRow >= nextRow) {
                    releaseRow = rows.size();
                }
            }

            for (size_t r = row + 1; r < std::min(nextRow, rows.size() - 1); r++) {
                const long a = rows[r].tick, b = std::min(rows[r + 1].tick, next);
                Cell& c = column[r];
                if (r == releaseRow) {
                    c.note = cut ? ftm::HALT : ftm::RELEASE;
                    if (const long late = release - a; late > 0) c.effects.emplace_back(ftm::Delay, static_cast<uint8_t>(std::min(255l, late)));
                    if (cut) break;
                    p.released = release;
                    if (voice != TRIANGLE) correct(c, p, voice, release, std::max(release + 1, std::min(b, s.to)));
                    continue;
                }
                if (a >= end) {
                    if (s.last && p.volume(a, p.column) > 0 && !(p.shape->release >= 0 && p.released >= 0 && p.shape->items.back() == 0)) c.note = ftm::HALT;
                    break;
                }
                if (voice != TRIANGLE) correct(c, p, voice, a, std::min(b, std::max(a + 1, end)));
                if (tonal && p.released < 0) tune(c, p, s, r, a, end, p.note, false);
            }
        }
    }

    // Po powrocie na poczatek petli efekty maja byc takie, jak za pierwszym razem, a ostatnia nuta ma ucichnac.
    void closeLoop(size_t channel) {
        static constexpr std::array<std::pair<ftm::Effect, int>, 3> LASTING = {{{ftm::FinePitch, 0x80}, {ftm::Vibrato, 0}, {ftm::Glide, 0}}};
        const size_t start = grid.frames[grid.loopFrame].first;
        std::array<int, 3> now{}, there{};
        for (size_t i = 0; i < 3; i++) now[i] = LASTING[i].second;
        bool plays = false, played = false;
        auto& column = cells[channel];
        for (size_t r = 0; r < column.size(); r++) {
            for (const auto& [effect, value] : column[r].effects)
                for (size_t i = 0; i < 3; i++)
                    if (effect == LASTING[i].first) now[i] = value;
            if (column[r].note) plays = column[r].note < ftm::RELEASE;
            if (r == start) there = now, played = plays;
        }
        Cell& cell = column[start];
        for (size_t i = 0; i < 3; i++)
            if (now[i] != there[i] && std::ranges::none_of(cell.effects, [&](const auto& e) { return e.first == LASTING[i].first; })) add(cell, LASTING[i].first, there[i]);
        if (plays && !played && !cell.note && channel != ftm::Noise) cell.note = ftm::RELEASE;
    }

    void correct(Cell& cell, Player& p, size_t voice, long a, long b) const {
        const int c = bestColumn(p, voice, a, b);
        if (c == p.column || error(p, voice, a, b, p.column) - error(p, voice, a, b, c) < LEAST_GAIN) return;
        cell.volume = p.column = c;
    }

    const Voice& voiceAt(size_t voice, long t) const { return take.ticks[static_cast<size_t>(std::clamp(t, 0l, static_cast<long>(take.ticks.size()) - 1))].voices[voice]; }
    static void add(Cell& c, ftm::Effect e, int value) {
        if (c.effects.size() < ftm::MAX_EFFECTS) c.effects.emplace_back(e, static_cast<uint8_t>(value));
    }

    // Stroj, pitch bend, portamento i vibrato od taktu `a` do nastepnego rzedu.
    void tune(Cell& cell, Player& p, const Span& s, size_t row, long a, long end, int before, bool onset) const {
        const long b = std::max(a + 1, std::min(end, grid.rows[row + 1].tick)) - 1;
        const Voice &first = voiceAt(s.voice, a), &last = voiceAt(s.voice, b);
        if (!first.program) return; // ptaki i telefon
        const float octave = static_cast<float>(s.note) - std::round(shownPitch(s.voice, voiceAt(s.voice, s.from).steady)); // poza zasiegiem
        const auto pitch = [&](const Voice& v) { return shownPitch(s.voice, v.steady) + octave; };

        if (onset) { // portamento od poprzedniej nuty
            long arrives = a;
            while (arrives < end && voiceAt(s.voice, arrives).glide != 0.0f) arrives++;
            const int from = std::clamp(p.note + static_cast<int>(std::lround(first.glide)), 0, ftm::NOTES - 1), steps = p.note - from;
            const bool moves = steps && arrives - a > grid.hz / 50, slides = moves && before && std::abs(before - from) <= 1;
            const double perTick = std::abs(periodOf(s.voice, from) - periodOf(s.voice, p.note)) / static_cast<double>(std::max(1l, arrives - a));
            if (slides) add(cell, ftm::Glide, std::clamp(static_cast<int>(std::lround(perTick)), 1, 255));
            else if (p.gliding) add(cell, ftm::Glide, 0);
            p.gliding = slides;
            if (moves && !slides && std::abs(steps) <= 15) { // zjazd z wysokosci, ktorej kanal wlasnie nie gral
                cell.setNote(from);
                add(cell, steps > 0 ? ftm::SlideUp : ftm::SlideDown, std::clamp(static_cast<int>(std::lround((perTick - 1.0) / 2.0)), 0, 15) << 4 | std::abs(steps));
            }
        }
        const float target = pitch(last), bend = target - static_cast<float>(p.note);
        if (std::abs(bend) > 0.6f) { // o cale poltony: zjazd w czasie tego rzedu
            const int steps = std::clamp(static_cast<int>(std::lround(bend)), -15, 15), goal = std::clamp(p.note + steps, 0, ftm::NOTES - 1);
            const double perTick = std::abs(periodOf(s.voice, goal) - periodOf(s.voice, p.note)) / static_cast<double>(b - a + 1);
            const int speed = std::clamp(static_cast<int>(std::lround((perTick - 1.0) / 2.0)), 0, 15);
            add(cell, steps > 0 ? ftm::SlideUp : ftm::SlideDown, speed << 4 | std::abs(goal - p.note));
            p.note = goal;
        }
        const Voice& middle = voiceAt(s.voice, (a + b) / 2);
        const float cents = 100.0f * ((std::abs(bend) > 0.6f ? target : pitch(middle)) - static_cast<float>(p.note));
        const int base = periodOf(s.voice, p.note);
        const auto units = [&](float c) { return std::clamp(static_cast<int>(std::lround(exactPeriod(s.voice, static_cast<double>(p.note) + c / 100.0))) - base, -127, 127); };
        const int apartSteps = timer::detuneSteps(exactPeriod(s.voice, static_cast<double>(p.note) + (std::abs(cents) < FEW_CENTS ? 0.0 : cents / 100.0)), middle.detune);
        const int fine = std::clamp(0x80 - (std::abs(cents) < FEW_CENTS ? 0 : units(cents)) - apartSteps, 0, 0xFF);
        const double apart = std::abs(1200.0 * std::log2((base + 0x80 - fine + 1.0) / std::max(1.0, base + 0x80 - p.fine + 1.0)));
        if (fine != p.fine && (apart >= FEW_CENTS || fine == 0x80 || apartSteps != p.apart)) add(cell, ftm::FinePitch, p.fine = fine), p.apart = apartSteps;

        int vibrato = 0;
        if (middle.vibrato > 0.02f && !(p.gliding && onset)) {
            static constexpr std::array<double, 16> DEPTHS = {1.0, 1.5, 2.5, 4.0, 5.0, 7.0, 10.0, 12.0, 14.0, 17.0, 22.0, 30.0, 44.0, 64.0, 96.0, 128.0};
            const double depth = exactPeriod(s.voice, p.note - static_cast<double>(middle.vibrato)) - exactPeriod(s.voice, p.note);
            const int y = static_cast<int>(std::ranges::min_element(DEPTHS, {}, [&](double d) { return std::abs(std::log(d / depth)); }) - DEPTHS.begin());
            const double x = Arranger::VIBRATO_HZ * 64.0 / grid.hz;
            const int speed = x < 1.0 ? 1 : std::min(15, static_cast<int>(std::floor(x)) + (x / std::floor(x) > std::ceil(x + 1e-9) / x));
            if (y > 0) vibrato = speed << 4 | y;
            if (p.vibrato && vibrato && std::abs((p.vibrato & 15) - y) <= 1 && !onset) vibrato = p.vibrato;
        }
        if (vibrato != p.vibrato) add(cell, ftm::Vibrato, p.vibrato = vibrato);
    }

    // --- tempo, konce patternow i koniec utworu: w kanale DPCM ---
    void writeFlow() {
        auto& column = cells[ftm::Dpcm];
        for (size_t r = 0; r < column.size(); r++) {
            if (grid.rows[r].speed) add(column[r], ftm::Speed, grid.rows[r].speed);
            if (grid.rows[r].tempo) add(column[r], ftm::Speed, grid.rows[r].tempo);
        }
        for (size_t f = 0; f < grid.frames.size(); f++) {
            const auto& frame = grid.frames[f];
            Cell& last = column[frame.first + frame.rows - 1];
            if (f + 1 == grid.frames.size()) add(last, o.loop ? ftm::Jump : ftm::Halt, o.loop ? static_cast<int>(grid.loopFrame) : 0);
            else if (static_cast<int>(frame.rows) < grid.patternRows) add(last, ftm::Skip, 0);
        }
    }

    void cutPatterns() {
        for (const auto& frame : grid.frames) {
            std::array<int, ftm::CHANNELS> list{};
            for (size_t c = 0; c < static_cast<size_t>(module.channels()); c++) {
                ftm::Pattern p(cells[c].begin() + static_cast<long long>(frame.first), cells[c].begin() + static_cast<long long>(frame.first + frame.rows));
                p.resize(static_cast<size_t>(grid.patternRows));
                list[c] = module.addPattern(static_cast<int>(c), std::move(p));
            }
            module.frames.push_back(list);
        }
    }
};
