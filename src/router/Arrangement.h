#pragma once
#include "../midi/MidiFile.h"
#include "../midi/MidiState.h"
#include "../music/DrumMap.h"
#include "../music/Loudness.h"
#include "Note.h"
#include "NoteRouter.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <string_view>
#include <vector>

// Wspolne dla wszystkich utworow. Wybrane tak, by usterek bylo jak najmniej, a ocena AI nie spadla (README).
struct ArrangeParams {
    float plan = 1.0f;       // 0 = bez aranzacji, o kazdej nucie rozstrzyga ScoreRouter
    // Kolejnosc fraz, wszystko w dB
    float loud = 0.5f;       // ile z glosnosci frazy liczy sie do kolejnosci
    float top = 45.0f;       // fraza jest najwyzszym z glosnych glosow
    float lead = 20.0f;       // jej partia jest najwyzsza przez caly utwor
    float low = 30.0f;       // fraza jest basem...
    float native = 20.0f;    // ...a jej instrument sam jest trojkatem
    float second = 30.0f;     // strata drugiego glosu akordu
    float further = 10.0f;   // i kazdego nastepnego
    float unison = 10.0f;    // strata kopii innej partii: jedna wzbogaca brzmienie...
    float crowd = 40.0f;     // ...a kazda nastepna tylko zajmuje kanal
    float quiet = 40.0f;     // fraza cichsza o tyle od najglosniejszej w tym czasie nie gra
    // Podzial na frazy
    float hand = 5.0f;       // poltony; dolny glos partii oddalony o tyle od reszty to osobna linia (lewa reka)
    float gap = 1.5f;       // s pauzy miedzy frazami
    float miss = 0.1f;       // tyle nut frazy moze sie nie zmiescic, zanim zostanie podzielona albo pominieta
    float run = 2.0f;        // s; krotszego kawalka frazy nie warto grac
    float chordMiss = 0.04f; // to samo dla dalszych glosow akordu: lepiej, by ich nie bylo,
    float chordRun = 3.0f;   // niz by raz byly, a raz nie
    float fade = 14.0f;      // dB; nuta, ktora tak przycichla, oddaje kanal
    // Fala
    float bassKey = 65.0f;   // do tej sredniej wysokosci bas gra trojkat
    float bassOver = 5.0f;   // fony, o ktore trojkat moze zagrac bas za glosno
    float over = 5.0f;       // to samo dla pozostalych partii
    float saw = 0.5f;        // wolna pila przyjmuje: 1 = kazda partie pulse, 0.5 = tylko samodzielna linie, dla ktorej zabraklo pulse
    // Te same dzwieki na kilku kanalach
    float detune = 10.0f;     // centy
    float detuneOctave = 1.0f; // 1 = takze w roznych oktawach
    // Arpeggio
    float arp = 3.0f;        // od tylu glosow akordu, 0 = nigdy
    float arpSize = 3.0f;    // najwiecej nut na kanale
    float arpTime = 0.4f;    // s; krotszy akord nie zdazy zabrzmiec
    float arpTop = 1.01f;     // partia, ktora tak czesto jest najwyzsza, to melodia, a nie tlo

    struct Entry { std::string_view name; float ArrangeParams::*field; float min, max; };
    static const auto& entries() {
        using P = ArrangeParams;
        static const std::array table = {
            Entry{"plan", &P::plan, 0, 1}, Entry{"aLoud", &P::loud, 0.2f, 1.5f}, Entry{"aTop", &P::top, 0, 60}, Entry{"aLead", &P::lead, 0, 40},
            Entry{"aLow", &P::low, 0, 60}, Entry{"aNative", &P::native, 0, 20}, Entry{"aSecond", &P::second, 0, 50}, Entry{"aFurther", &P::further, 0, 30},
            Entry{"aUnison", &P::unison, 0, 60}, Entry{"aCrowd", &P::crowd, 0, 60}, Entry{"aQuiet", &P::quiet, 5, 60}, Entry{"aHand", &P::hand, 0, 24}, Entry{"aGap", &P::gap, 0.2f, 4},
            Entry{"aMiss", &P::miss, 0, 0.3f}, Entry{"aRun", &P::run, 0.5f, 12}, Entry{"aChordMiss", &P::chordMiss, 0, 0.3f}, Entry{"aChordRun", &P::chordRun, 0.5f, 60},
            Entry{"aFade", &P::fade, 4, 40}, Entry{"aBassKey", &P::bassKey, 45, 65}, Entry{"aBassOver", &P::bassOver, 0, 25}, Entry{"aOver", &P::over, 0, 15},
            Entry{"aSaw", &P::saw, 0, 1}, Entry{"aDetune", &P::detune, 0, 30}, Entry{"aDetuneOctave", &P::detuneOctave, 0, 1}, Entry{"aArp", &P::arp, 0, 6}, Entry{"aArpSize", &P::arpSize, 2, 6}, Entry{"aArpTime", &P::arpTime, 0.03f, 1}, Entry{"aArpTop", &P::arpTop, 0, 1.01f}};
        return table;
    }
};
inline ArrangeParams defaultArrange;

// ============================================================================
// Aranzacja calego utworu na szesc kanalow melodycznych NES, ulozona przed graniem.
// ----------------------------------------------------------------------------
// Decyzje dotycza fraz, a nie nut. Partia to kanal MIDI i instrument; fraza to jej nuty miedzy dluzszymi pauzami,
// osobno dla kazdego glosu akordu (gorny, dolny, srodkowe).
//   1. kolejnosc: frazy ida od najwazniejszej: glosne, prowadzace melodie i bas przed tlem i srodkami akordow
//   2. miejsce:   fraza wchodzi w calosci tam, gdzie jest wolny kanal na kazda jej nute. Partie grajace na przemian same
//                 trafiaja na jeden kanal, a tlo wypelnia to, co zostalo
//   3. gdy sie nie miesci: gra tylko te dluzsze kawalki, ktore mieszcza sie bez ciecia, albo wcale
//   4. kopie:     fraza, ktorej nuty graja juz w innej partii, spada w kolejce, a przy dwoch takich partiach na jej koniec
//   5. arpeggio:  nuty akordu w tle, dla ktorych zabraklo kanalu, graja na przemian z jego gornym glosem
// ============================================================================
class Arrangement {
public:
    struct SongNote {
        double start = 0.0, end = 1e9; // end: puszczenie klawisza
        double need = 0.0;             // do kiedy musi miec kanal: puszczona albo juz wybrzmiala
        int channel = 0, key = 0, part = 0, layer = 0;
        const Program* program = nullptr;
        float level = 0.0f, pitch = 0.0f, excess = 0.0f;
        bool top = false, low = false;
        int8_t pool = -1, voice = -1;
        int arpOf = -1; // gra na przemian z ta nuta na jej kanale
    };
    std::vector<SongNote> notes; // rosnaco wedlug start

    explicit Arrangement(const MidiFile& file, const ArrangeParams& params = defaultArrange) : p(params) {
        read(file);
        if (notes.empty()) return;
        findRoles();
        makePhrases();
        placePhrases();
        assignVoices();
        for (size_t i = 0; i < notes.size(); i++) index[static_cast<size_t>(notes[i].channel * 128 + notes[i].key)].push_back(static_cast<int>(i));
    }

    // Nuta, ktora zaczyna sie w tej chwili utworu, albo -1.
    int find(int channel, int key, double time) const {
        const auto& list = starts(channel, key);
        auto i = std::lower_bound(list.begin(), list.end(), time, [&](int n, double t) { return notes[static_cast<size_t>(n)].start < t; });
        int best = -1;
        double distance = 0.013;
        for (auto k = i == list.begin() ? i : i - 1; k != list.end() && k <= i; ++k)
            if (const double d = std::abs(notes[static_cast<size_t>(*k)].start - time); d < distance) best = *k, distance = d;
        return best;
    }
    const std::vector<int>& starts(int channel, int key) const { return index[static_cast<size_t>((channel & 15) * 128 + (key & 127))]; }

private:
    enum Pool : int8_t { Pulse, Tri, Saw, POOLS };
    static constexpr std::array<int, POOLS> SLOTS = {4, 1, 1};
    static constexpr double STEP = 0.005, CHORD = 0.021, OVERLAP = 0.06;
    static constexpr size_t TOO_MANY = 100000;
    static constexpr int BOTTOM = 7; // glos lewej reki; pozostale licza sie od gory: 0, 1, 2...
    static constexpr float LOUD = 13.0f;

    struct Part { double time = 0.0, top = 0.0; };
    struct Phrase {
        int part = 0, layer = 0;
        std::vector<int> notes;
        float level = 0.0f, topShare = 0.0f, lowShare = 0.0f, pitch = 0.0f, priority = 0.0f;
        float bassBonus = 0.0f;
        bool bass = false;
    };

    ArrangeParams p;
    std::array<std::vector<int>, 2048> index;
    std::map<int, Part> parts;
    std::vector<Phrase> phrases;
    std::array<std::vector<uint8_t>, POOLS> busy;

    static bool melodic(const Program& g) { return g.wave == Wave::Pulse || g.wave == Wave::Triangle || g.wave == Wave::Saw; }

    void read(const MidiFile& file) {
        MidiState midi;
        std::array<std::vector<int>, 16> down;
        std::array<float, 2048> fades{}; // instrument i wysokosc co 8 klawiszy
        const auto fadeTime = [&](const Program& g, int key) {
            float& t = fades[loudness::indexOf(g) * 16 + static_cast<size_t>(key / 8)];
            if (t == 0.0f)
                for (t = 0.1f; t < 20.0f && g.envelopeDb(t, key) > -p.fade;) t += 0.05f;
            return static_cast<double>(t);
        };
        const auto midiDb = [&](int velocity, const MidiChannel& c) { return loudness::gm(velocity) + loudness::gm(c.volume) + loudness::gm(c.expression); };
        std::vector<int> velocity;
        for (const MidiFileEvent& e : file.events) {
            const int ch = e.status & 15, key = e.d1 & 127, kind = e.status & 0xF0;
            const auto c16 = static_cast<size_t>(ch);
            MidiChannel& c = midi.channels[c16];
            if (kind == 0x80 || kind == 0x90) {
                std::erase_if(down[c16], [&](int i) {
                    SongNote& n = notes[static_cast<size_t>(i)];
                    if (n.key != key) return false;
                    n.end = std::max(e.seconds, n.start + 0.001);
                    if (kind == 0x90 && e.d2 && e.seconds - n.start < 0.005) n.program = nullptr; // podwojona w jednej chwili: liczy sie ostatnia
                    return true;
                });
                const Program& g = PROGRAM_TABLE[c.program];
                if (kind == 0x80 || e.d2 == 0 || c.drums || !melodic(g) || drums::fromProgram(c.program, key)) continue;
                if (notes.size() >= TOO_MANY) { // "black MIDI": nie ma tu czego aranzowac
                    notes.clear();
                    return;
                }
                SongNote n;
                n.start = e.seconds;
                n.channel = ch;
                n.key = key;
                n.program = &g;
                n.part = ch * 128 + static_cast<int>(loudness::indexOf(g));
                n.pitch = static_cast<float>(key) + c.pitchOffset();
                const float db = midiDb(e.d2 & 127, c);
                n.level = db + loudness::importance(g);
                n.excess = loudness::triangleExcess(g, static_cast<float>(key), db);
                down[c16].push_back(static_cast<int>(notes.size()));
                velocity.push_back(e.d2 & 127);
                notes.push_back(n);
            } else if (kind == 0xB0) {
                midi.controlChange(ch, e.d1 & 127, e.d2 & 127);
                if (e.d1 == 7 || e.d1 == 11) // dzwiek, ktory narasta sterownikiem, jest tak wazny jak jego szczyt
                    for (const int i : down[c16]) {
                        SongNote& n = notes[static_cast<size_t>(i)];
                        const float db = midiDb(velocity[static_cast<size_t>(i)], c);
                        n.level = std::max(n.level, db + loudness::importance(*n.program));
                        n.excess = std::min(n.excess, loudness::triangleExcess(*n.program, static_cast<float>(n.key), db));
                    }
                if (e.d1 == 120 || e.d1 >= 123) {
                    for (const int i : down[c16]) notes[static_cast<size_t>(i)].end = std::max(e.seconds, notes[static_cast<size_t>(i)].start + 0.001);
                    down[c16].clear();
                }
            } else if (kind == 0xC0) {
                midi.setProgram(ch, e.d1 & 127);
            } else if (kind == 0xE0) {
                c.bend = (e.d2 << 7 | e.d1) - 8192;
            } else if (kind == 0xF0) {
                midi.sysEx(e.sysex);
            }
        }
        std::erase_if(notes, [](const SongNote& n) { return !n.program; });
        for (SongNote& n : notes) {
            n.end = std::min(n.end, file.duration + 0.1);
            const double end = std::min(n.end, n.start + fadeTime(*n.program, n.key));
            n.need = std::max(n.start + 0.03, end - std::min<double>(OVERLAP, 0.2 * (end - n.start))); // legato to nie dwuglos
        }
    }

    double length(const SongNote& n) const { return std::clamp(n.need - n.start, 0.03, 2.0); }

    // Miejsce kazdej nuty: skrajna w calym utworze, ktory glos swojej partii.
    void findRoles() {
        std::vector<int> live;
        for (size_t i = 0, next = 0; i < notes.size(); i = next) {
            const double start = notes[i].start;
            while (next < notes.size() && notes[next].start <= start + CHORD) live.push_back(static_cast<int>(next++));
            std::erase_if(live, [&](int k) { const SongNote& n = notes[static_cast<size_t>(k)]; return n.start < start && n.need <= start + 0.03; });
            float loudest = -200.0f, high = -1.0f, deep = 200.0f;
            for (const int k : live) loudest = std::max(loudest, notes[static_cast<size_t>(k)].level);
            for (const int k : live)
                if (const SongNote& n = notes[static_cast<size_t>(k)]; n.level > loudest - LOUD) high = std::max(high, n.pitch), deep = std::min(deep, n.pitch);
            for (size_t k = i; k < next; k++) {
                SongNote& n = notes[k];
                int above = 0, below = 0;
                float apart = 100.0f; // odstep od nastepnego wyzszego glosu
                for (const int o : live) {
                    const SongNote& m = notes[static_cast<size_t>(o)];
                    if (m.part != n.part || &m == &n) continue;
                    above += m.pitch > n.pitch || (m.pitch == n.pitch && &m < &n);
                    below += m.pitch < n.pitch;
                    if (m.pitch >= n.pitch) apart = std::min(apart, m.pitch - n.pitch);
                }
                n.layer = above == 0 ? 0 : below == 0 && apart >= p.hand && n.pitch < 60.0f ? BOTTOM : std::min(above, BOTTOM - 1);
                n.top = n.level > loudest - LOUD && n.pitch >= high - 0.5f;
                n.low = n.level > loudest - LOUD && n.pitch <= deep + 0.5f;
                Part& part = parts[n.part];
                part.time += length(n);
                part.top += n.top ? length(n) : 0.0;
            }
        }
    }

    void makePhrases() {
        std::map<int, std::vector<int>> byPart;
        for (size_t i = 0; i < notes.size(); i++) byPart[notes[i].part].push_back(static_cast<int>(i));
        std::vector<float> loudest(static_cast<size_t>(notes.back().start) + 2, -200.0f); // na sekunde
        for (const SongNote& n : notes) {
            float& x = loudest[static_cast<size_t>(n.start)];
            x = std::max(x, n.level);
        }
        for (const auto& [part, list] : byPart) {
            for (size_t i = 0, next; i < list.size(); i = next) {
                double end = 0.0;
                std::map<int, Phrase> layers;
                for (next = i; next < list.size(); next++) {
                    const SongNote& n = notes[static_cast<size_t>(list[next])];
                    if (next > i && n.start > end + p.gap) break;
                    end = std::max(end, n.need);
                    layers[n.layer].notes.push_back(list[next]);
                }
                for (auto& [layer, f] : layers) {
                    f.part = part;
                    f.layer = layer;
                    float around = -200.0f;
                    for (size_t s = static_cast<size_t>(notes[static_cast<size_t>(f.notes.front())].start); s <= static_cast<size_t>(notes[static_cast<size_t>(f.notes.back())].start); s++)
                        around = std::max(around, loudest[s]);
                    rate(f, around);
                    phrases.push_back(std::move(f));
                }
            }
        }
        std::ranges::stable_sort(phrases, std::greater{}, &Phrase::priority);
    }

    float inner(int layer) const { return p.second + p.further * static_cast<float>(layer == BOTTOM ? 0 : layer - 1); }

    void rate(Phrase& f, float around) {
        double time = 0.0, level = 0.0, top = 0.0, low = 0.0, pitch = 0.0;
        for (const int i : f.notes) {
            const SongNote& n = notes[static_cast<size_t>(i)];
            const double t = length(n);
            time += t;
            level += t * n.level;
            pitch += t * n.pitch;
            top += n.top ? t : 0.0;
            low += n.low && !n.top ? t : 0.0;
        }
        f.level = static_cast<float>(level / time);
        f.pitch = static_cast<float>(pitch / time);
        f.topShare = static_cast<float>(top / time);
        f.lowShare = static_cast<float>(low / time);
        f.bass = f.lowShare > 0.5f && f.pitch < p.bassKey;
        f.bassBonus = f.pitch < p.bassKey + 3.0f ? p.low * f.lowShare : 0.0f;
        const Program& g = *notes[static_cast<size_t>(f.notes.front())].program;
        const Part& part = parts[f.part];
        if (f.bass && g.wave == Wave::Triangle) f.bassBonus += p.native;
        f.priority = p.loud * f.level + p.top * f.topShare + f.bassBonus;
        if (f.layer == 0) f.priority += p.lead * static_cast<float>(part.top / part.time);
        else if (!f.bass) f.priority -= inner(f.layer);
        if (f.level < around - p.quiet) f.priority = -1000.0f;
    }

    static size_t cell(double t) { return static_cast<size_t>(std::max(0.0, t) / STEP + 0.5); }

    bool free(const SongNote& n, Pool pool, double end) const {
        const auto& b = busy[static_cast<size_t>(pool)];
        for (size_t t = cell(n.start), last = std::max(t + 1, cell(end)); t < last && t < b.size(); t++)
            if (b[t] >= SLOTS[static_cast<size_t>(pool)]) return false;
        return true;
    }
    void take(SongNote& n, Pool pool, double end) {
        auto& b = busy[static_cast<size_t>(pool)];
        for (size_t t = cell(n.start), last = std::max(t + 1, cell(end)); t < last && t < b.size(); t++) b[t]++;
        n.pool = pool;
        n.need = end;
    }
    void giveBack(SongNote& n) {
        auto& b = busy[static_cast<size_t>(n.pool)];
        for (size_t t = cell(n.start), last = std::max(t + 1, cell(n.need)); t < last && t < b.size(); t++) b[t]--;
        n.pool = -1;
    }

    // Ile innych partii gra juz te same dzwieki.
    int copies(const Phrase& f) const {
        std::array<size_t, 8> same{}; // [k]: nuty, ktore graja juz co najmniej k + 1 partii
        for (const int i : f.notes) {
            const SongNote& n = notes[static_cast<size_t>(i)];
            size_t found = 0;
            const auto look = [&](const SongNote& m) { found += m.pool >= 0 && m.part != n.part && std::abs(m.pitch - n.pitch) < 0.5f; };
            for (size_t k = static_cast<size_t>(i); k-- > 0 && notes[k].start > n.start - 0.04;) look(notes[k]);
            for (size_t k = static_cast<size_t>(i) + 1; k < notes.size() && notes[k].start < n.start + 0.04; k++) look(notes[k]);
            for (size_t k = 0; k < std::min(found, same.size()); k++) same[k]++;
        }
        int count = 0;
        for (const size_t x : same) count += static_cast<double>(x) > 0.8 * static_cast<double>(f.notes.size());
        return count;
    }

    bool hasBass(const Phrase& f) const {
        const auto& b = busy[Tri];
        double all = 0.0, taken = 0.0;
        for (const int i : f.notes) {
            const SongNote& n = notes[static_cast<size_t>(i)];
            for (size_t t = cell(n.start), last = std::max(t + 1, cell(n.need)); t < last && t < b.size(); t++) all++, taken += b[t] > 0;
        }
        return taken > 0.5 * all;
    }

    void placePhrases() {
        double end = 0.0;
        for (const SongNote& n : notes) end = std::max(end, n.need);
        for (auto& b : busy) b.assign(cell(end) + 2, 0);
        std::vector<bool> late(phrases.size()), lateBass(phrases.size());
        // Kopia i drugi bas wracaja do kolejki z nizsza waga.
        std::vector<std::pair<float, size_t>> queue;
        for (size_t i = 0; i < phrases.size(); i++) queue.emplace_back(phrases[i].priority, i);
        const auto later = [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second > b.second; };
        std::ranges::make_heap(queue, later);
        while (!queue.empty()) {
            std::ranges::pop_heap(queue, later);
            const auto [priority, i] = queue.back();
            queue.pop_back();
            if (priority <= -900.0f) continue;
            const Phrase& f = phrases[i];
            if (const int count = late[i] ? 0 : copies(f)) {
                late[i] = true;
                queue.emplace_back(priority - (count == 1 ? p.unison : p.crowd), i);
                std::ranges::push_heap(queue, later);
                continue;
            }
            // Bas jest jeden: gdy juz gra, nastepna niska fraza jest zwyklym tlem.
            if (f.bassBonus > 0.0f && !lateBass[i] && hasBass(f)) {
                lateBass[i] = true;
                phrases[i].bass = false;
                if (f.layer > 0) phrases[i].bassBonus += inner(f.layer);
                queue.emplace_back(priority - f.bassBonus, i);
                std::ranges::push_heap(queue, later);
                continue;
            }
            place(f, late[i]);
        }
        if (p.arp >= 2.0f) arpeggiate();
    }

    std::vector<Pool> poolsFor(const Phrase& f, bool copy) const {
        const Program& g = *notes[static_cast<size_t>(f.notes.front())].program;
        float excess = 0.0f, tolerance = 0.0f;
        for (const int i : f.notes) excess += notes[static_cast<size_t>(i)].excess, tolerance += loudness::triangleTolerance(g, notes[static_cast<size_t>(i)].pitch);
        excess = (excess - tolerance) / static_cast<float>(f.notes.size());
        const bool tri = excess < (f.bass ? p.bassOver : p.over);
        std::vector<Pool> list;
        if (tri && (f.bass || g.wave == Wave::Triangle)) list.push_back(Tri);
        if (g.wave == Wave::Saw) list.push_back(Saw);
        list.push_back(Pulse);
        if (g.wave != Wave::Saw && p.saw >= (f.layer == 0 && !copy ? 0.5f : 1.0f)) list.push_back(Saw);
        if (tri && f.topShare < 0.5f && list.front() != Tri) list.push_back(Tri);
        return list;
    }

    void place(const Phrase& f, bool copy) {
        const auto pools = poolsFor(f, copy);
        std::vector<double> ends(f.notes.size()), mono(f.notes.size());
        for (size_t k = 0; k < f.notes.size(); k++) {
            const SongNote& n = notes[static_cast<size_t>(f.notes[k])];
            ends[k] = mono[k] = n.need;
            for (size_t j = k + 1; j < f.notes.size(); j++) // ten sam glos partii moze przejsc na nastepna nute
                if (const double s = notes[static_cast<size_t>(f.notes[j])].start; s > n.start + 0.03) { mono[k] = std::min(mono[k], s); break; }
        }
        const size_t allowed = static_cast<size_t>((f.layer ? p.chordMiss : p.miss) * static_cast<double>(f.notes.size()));
        for (const Pool pool : pools) {
            auto taken = tryAll(f.notes, ends, pool);
            if (taken.size() == f.notes.size()) return;
            for (const int i : taken) undo(i);
            taken = tryAll(f.notes, mono, pool);
            if (f.notes.size() - taken.size() <= allowed) {
                closeGaps(f, pool);
                return;
            }
            for (const int i : taken) undo(i);
        }
        for (const Pool pool : pools) { // tylko kawalki, ktore mieszcza sie bez ciecia; reszta linii szuka miejsca na nastepnej fali
            tryAll(f.notes, mono, pool);
            keepRuns(f.notes, f.layer ? p.chordRun : p.run, pool);
            if (f.layer && std::ranges::any_of(f.notes, [&](int i) { return notes[static_cast<size_t>(i)].pool >= 0; })) return;
        }
    }

    void undo(int i) {
        SongNote& n = notes[static_cast<size_t>(i)];
        if (n.pool >= 0) giveBack(n);
        n.need = saved[i];
    }

    // Nuta przyjetej frazy, ktora sie nie zmiescila: konczace sie juz nuty tej samej partii oddaja jej kanal.
    void closeGaps(const Phrase& f, Pool pool) {
        for (const int i : f.notes) {
            SongNote& n = notes[static_cast<size_t>(i)];
            if (n.pool >= 0) continue;
            for (size_t k = static_cast<size_t>(i); k-- > 0 && notes[k].start > n.start - 8.0;) {
                SongNote& o = notes[k];
                if (o.part != n.part || o.pool != pool || o.need <= n.start || n.start - o.start < 0.5 * (o.need - o.start)) continue;
                const double end = o.need;
                giveBack(o);
                take(o, pool, n.start);
                if (free(n, pool, n.need)) { take(n, pool, n.need); break; }
                giveBack(o);
                take(o, pool, end);
            }
        }
    }

    std::map<int, double> saved;
    std::vector<int> tryAll(const std::vector<int>& list, const std::vector<double>& ends, Pool pool) {
        std::vector<int> taken;
        for (size_t k = 0; k < list.size(); k++) {
            SongNote& n = notes[static_cast<size_t>(list[k])];
            if (n.pool >= 0 || !free(n, pool, ends[k])) continue;
            saved.try_emplace(list[k], n.need);
            take(n, pool, ends[k]);
            taken.push_back(list[k]);
        }
        return taken;
    }

    // Zostawia ciagi kolejnych nut dluzsze niz `run`; frazy krotsze od `run` musza zmiescic sie w calosci.
    void keepRuns(const std::vector<int>& list, double run, Pool pool) {
        size_t from = 0;
        const auto close = [&](size_t to) {
            if (from < to) {
                const SongNote &a = notes[static_cast<size_t>(list[from])], &b = notes[static_cast<size_t>(list[to - 1])];
                if (b.need - a.start < run || to - from < 4)
                    for (size_t k = from; k < to; k++) undo(list[k]);
            }
            from = to + 1;
        };
        for (size_t k = 0; k < list.size(); k++)
            if (notes[static_cast<size_t>(list[k])].pool != pool) close(k);
        close(list.size());
    }

    // Nuty akordu, dla ktorych zabraklo kanalu, graja na przemian z jego gornym glosem.
    void arpeggiate() {
        for (const Phrase& f : phrases) {
            if (f.layer != 0 || f.topShare > p.arpTop) continue;
            for (const int i : f.notes) {
                SongNote& n = notes[static_cast<size_t>(i)];
                if (n.pool < 0 || n.need - n.start < p.arpTime) continue;
                std::vector<int> others;
                int voices = 1; // glosow w akordzie
                const auto look = [&](size_t k) {
                    const SongNote& m = notes[k];
                    if (m.part != n.part || static_cast<int>(k) == i || std::abs(m.start - n.start) > CHORD) return;
                    voices++;
                    if (m.pool < 0 && m.arpOf < 0 && std::abs(m.pitch - n.pitch) < 24.5f) others.push_back(static_cast<int>(k));
                };
                for (size_t k = static_cast<size_t>(i); k-- > 0 && notes[k].start >= n.start - CHORD;) look(k);
                for (size_t k = static_cast<size_t>(i) + 1; k < notes.size() && notes[k].start <= n.start + CHORD; k++) look(k);
                if (others.empty() || voices < static_cast<int>(p.arp)) continue;
                others.resize(std::min(others.size(), static_cast<size_t>(p.arpSize) - 1));
                for (const int k : others) notes[static_cast<size_t>(k)].arpOf = i;
            }
        }
    }

    // Kanaly tej samej fali brzmia jednakowo, wiec wybor sluzy tylko temu, by dzwieki mogly wybrzmiec.
    void assignVoices() {
        struct Slot { double until = -1.0; int part = -1; };
        std::array<Slot, 4> pulse;
        for (SongNote& n : notes) {
            if (n.pool == Tri) n.voice = TRIANGLE;
            if (n.pool == Saw) n.voice = SAW;
            if (n.pool != Pulse) continue;
            int best = -1;
            for (int v = 0; v < 4; v++) {
                const Slot& s = pulse[static_cast<size_t>(v)];
                if (s.until > n.start + STEP || (n.pitch < 34.0f && v < 2 && best >= 2)) continue; // ponizej zasiegu 2A03
                if (best < 0 || (s.part == n.part) > (pulse[static_cast<size_t>(best)].part == n.part) ||
                    ((s.part == n.part) == (pulse[static_cast<size_t>(best)].part == n.part) && s.until < pulse[static_cast<size_t>(best)].until)) best = v;
            }
            if (best < 0) // zaokraglenia: oddaje ten, ktory konczy najwczesniej
                best = static_cast<int>(std::ranges::min_element(pulse, {}, &Slot::until) - pulse.begin());
            pulse[static_cast<size_t>(best)] = {n.need, n.part};
            n.voice = static_cast<int8_t>(PULSE1 + best);
        }
        for (SongNote& n : notes)
            if (n.arpOf >= 0) n.voice = notes[static_cast<size_t>(n.arpOf)].voice;
    }
};
