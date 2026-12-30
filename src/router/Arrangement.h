#pragma once
#include "../midi/MidiFile.h"
#include "../midi/MidiState.h"
#include "../music/DrumMap.h"
#include "../music/Loudness.h"
#include "../chip/NesChip.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <set>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

enum VoiceId { PULSE1, PULSE2, VRC_PULSE1, VRC_PULSE2, SAW, TRIANGLE, MELODIC_VOICES };

// Wspolne dla wszystkich utworow. Wybrane tak, by usterek bylo jak najmniej, a ocena AI nie spadla (README).
struct ArrangeParams {
    float vrc6 = 1.0f;       // 0 = tylko kanaly samego NES: dwa pulse i trojkat
    // Kolejnosc fraz, wszystko w dB
    float loud = 1.0f;       // ile z glosnosci frazy liczy sie do kolejnosci
    float top = 45.0f;       // fraza jest najwyzszym z glosnych glosow
    float lead = 20.0f;       // jej partia jest najwyzsza przez caly utwor; nizsze glosy tej partii dostaja polowe
    float low = 30.0f;       // fraza jest basem...
    float native = 20.0f;    // ...a jej instrument sam jest trojkatem
    float second = 30.0f;     // strata drugiego glosu akordu
    float further = 10.0f;   // i kazdego nastepnego
    float echoKey = 48.0f;   // ponizej tej wysokosci w oktawach (lewa reka) glowna jest dolna nuta, a gorna tylko ja barwi
    // Podzial na frazy
    float hand = 5.0f;       // poltony; dolny glos partii oddalony o tyle od reszty to osobna linia (lewa reka)
    float ring = 0.5f;       // partia, ktorej tyle nut wchodzi pojedynczo i brzmi jeszcze przy nastepnych (szarpane struny), gra jedna linie, a nie akordy; 1 = nigdy
    float gap = 1.5f;        // s ciszy miedzy fragmentami, ktore moga byc powtorzeniem
    // Kto ustepuje, gdy brakuje kanalow
    float age = 120.0f;      // dB na sekunde: tyle traci na waznosci nuta, ktora juz brzmi, wiec nowa zwykle ja zastepuje
    float whole = 0.85f;     // odcinek linii albo powtarzajacy sie srodek akordu, z ktorego zmiesciloby sie mniej, nie gra wcale
    float melody = 0.3f;     // odcinek, ktory przez tyle czasu jest najwyzszym glosem utworu, gra zawsze
    float rest = 1.0f;       // s miedzy poczatkami nut, ktore dziela linie na odcinki
    float fade = 14.0f;      // dB; nuta, ktora tak przycichla, oddaje kanal
    // Fala
    float bassKey = 65.0f;   // do tej sredniej wysokosci bas gra trojkat
    float bassAll = 0.8f;    // linia obcego instrumentu, na ktora sklada sie tyle najnizszych dzwiekow jego partii; inaczej trojkat gralby co ktorys
    float over = 5.0f;       // fony, o ktore trojkat moze zagrac fraze za glosno
    // Te same dzwieki na kilku kanalach
    float detune = 5.0f;     // centy; wedlug ucha, bo ocena AI nagradza dudnienie

    struct Entry { std::string_view name; float ArrangeParams::*field; float min, max; };
    static const auto& entries() {
        using P = ArrangeParams;
        static const std::array table = {
            Entry{"vrc6", &P::vrc6, 0, 1}, Entry{"aLoud", &P::loud, 0.2f, 1.5f}, Entry{"aTop", &P::top, 0, 60}, Entry{"aLead", &P::lead, 0, 40},
            Entry{"aLow", &P::low, 0, 60}, Entry{"aNative", &P::native, 0, 20}, Entry{"aSecond", &P::second, 0, 50}, Entry{"aFurther", &P::further, 0, 30},
            Entry{"aHand", &P::hand, 0, 24}, Entry{"aRing", &P::ring, 0, 1}, Entry{"aGap", &P::gap, 0.2f, 4},
            Entry{"aAge", &P::age, 0, 500}, Entry{"aWhole", &P::whole, 0, 1}, Entry{"aMelody", &P::melody, 0, 1}, Entry{"aRest", &P::rest, 0.1f, 8},
            Entry{"aEchoKey", &P::echoKey, 0, 127}, Entry{"aFade", &P::fade, 4, 40},
            Entry{"aBassKey", &P::bassKey, 45, 65}, Entry{"aBassAll", &P::bassAll, 0, 1}, Entry{"aOver", &P::over, 0, 15}, Entry{"aDetune", &P::detune, 0, 30}};
        return table;
    }
};
inline ArrangeParams defaultArrange;

// ============================================================================
// Aranzacja calego utworu na szesc kanalow melodycznych NES, ulozona przed graniem.
// ----------------------------------------------------------------------------
// Partia to kanal MIDI i instrument, a jej glosy licza sie od gory akordu. Kazdy glos ma jedna waznosc i jedna fale na caly
// utwor; cztery kanaly pulse brzmia jednakowo, wiec sa wspolne.
//   1. waznosc: glosne, prowadzace melodie i bas przed tlem i srodkami akordow
//   2. fala:    od najwazniejszego, kazdy glos bierze te z dozwolonych, na ktorej wazniejsze zostawiaja mu najwiecej miejsca
//   3. nuty:    po kolei. Gdy wszystkie kanaly fali graja, nowa nuta zastepuje najmniej wazna, a kazda brzmiaca z czasem
//               traci na waznosci. Melodie przerywa tylko jej wlasny glos
//   4. calosc:  odcinek linii miedzy pauzami gra caly albo wcale, a powtorzenia graja tak samo
// ============================================================================
class Arrangement {
public:
    struct SongNote {
        double start = 0.0, end = 1e9; // end: puszczenie klawisza
        double need = 0.0;             // do kiedy musi miec kanal: puszczona albo juz wybrzmiala
        double rings = 0.0;            // do kiedy moze brzmiec, jesli jest wolny kanal
        int channel = 0, key = 0, velocity = 0, part = 0, layer = 0, above = 0; // above: ile glosow partii jest wyzej
        const Program* program = nullptr;
        float level = 0.0f, pitch = 0.0f, excess = 0.0f;
        bool top = false, low = false, echo = false, deep = false; // deep: najnizszy i niski dzwiek swojej partii
        int8_t pool = -1, voice = -1, shift = 0; // shift: o ile poltonow wyzej gra
        double natural = 1e9;          // kiedy wybrzmi sama
    };
    std::vector<SongNote> notes; // rosnaco wedlug start
    float drumGain = 0.0f; // dB; o ile cichsza niz w Sound Canvas VA jest cala melodia, wiec i perkusja
    float gain = 0.0f; // dB; o ile glosniej graja wszystkie kanaly poza trojkatem i DPCM, ktore regulacji nie maja

    explicit Arrangement(const MidiFile& file, const ArrangeParams& params = defaultArrange, int port = -1) : p(params), slots(slotsFor(params)) {
        for (const MidiFileEvent& e : file.events) {
            if (port >= 0 && e.port >= 0 && e.port != port) continue;
            if (notes.size() >= TOO_MANY) { // "black MIDI": nie ma tu czego aranzowac
                notes.clear();
                return;
            }
            hear(e.status, e.d1, e.d2, e.seconds, e.sysex);
        }
        if (notes.empty()) return;
        for (SongNote& n : notes) n.end = std::min(n.end, file.duration + 0.1), findNeed(n);
        findLines();
        findRoles();
        makePhrases();
        balance();
        placePhrases();
        letRing();
        assignVoices();
        liftLow();
        balance();
        compareLoudness();
        for (size_t i = 0; i < notes.size(); i++) index[static_cast<size_t>(notes[i].channel * 128 + notes[i].key)].push_back(static_cast<int>(i));
    }

    // Przesuniecie nuty spoza planu.
    static int lifted(const Program* g, float pitch, int voice) {
        const float shift = loudness::bassShift(*g);
        return static_cast<int>(shift) + (tooLow(pitch + shift, voice) ? 12 : 0);
    }

    // Partia prowadzi: przez wiekszosc swojego czasu jest najwyzszym z glosnych glosow i gra niemalo.
    bool leads(int part) const {
        const auto i = parts.find(part);
        double longest = 0.0;
        for (const auto& [id, x] : parts) longest = std::max(longest, x.time);
        return i != parts.end() && i->second.top > 0.5 * i->second.time && i->second.time > std::max(1.0, 0.15 * longest);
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
    using Slots = std::array<int, POOLS>; // ile kanalow ma kazda fala
    static Slots slotsFor(const ArrangeParams& params) { return params.vrc6 >= 0.5f ? Slots{4, 1, 1} : Slots{2, 1, 0}; }
    static constexpr double STEP = 0.005, CHORD = 0.021, OVERLAP = 0.06;
    static constexpr size_t TOO_MANY = 100000;
    static constexpr int BOTTOM = 7; // glos lewej reki; pozostale licza sie od gory: 0, 1, 2...
    static constexpr float LOUD = 13.0f;

    struct Part {
        double time = 0.0, top = 0.0;
        std::array<int, BOTTOM + 1> deep{}; // ile najnizszych dzwiekow gra kazdy z glosow
        void add(const SongNote& n, double length) {
            time += length;
            top += n.top ? length : 0.0;
            deep[static_cast<size_t>(n.layer)] += n.deep;
        }
        // Ten glos jest dolna linia partii, a nie tylko bywa jej najnizszym dzwiekiem.
        bool bassLine(int layer, float share) const {
            return static_cast<float>(deep[static_cast<size_t>(layer)]) >= share * static_cast<float>(std::accumulate(deep.begin(), deep.end(), 0));
        }
    };
    struct Phrase {
        int part = 0, layer = 0;
        std::vector<int> notes;
        float level = 0.0f, topShare = 0.0f, lowShare = 0.0f, pitch = 0.0f, priority = 0.0f;
        bool bass = false;
        Pool pool = Pulse;
    };

    ArrangeParams p;
    Slots slots;
    MidiState midi;
    std::array<std::vector<int>, 16> down;
    std::array<float, 2048> fades{}; // instrument i wysokosc co 8 klawiszy
    std::array<std::vector<int>, 2048> index;
    std::map<int, Part> parts;
    std::vector<Phrase> phrases;

    static void finish(SongNote& n, double time) { n.end = std::max(time, n.start + 0.001); }

    static bool melodic(const Program& g) { return g.wave == Wave::Pulse || g.wave == Wave::Triangle || g.wave == Wave::Saw; }

    double fadeTime(const Program& g, int key) {
        float& t = fades[loudness::indexOf(g) * 16 + static_cast<size_t>(key / 8)];
        if (t == 0.0f)
            for (t = 0.1f; t < 20.0f && g.envelopeDb(t, key) > -p.fade;) t += 0.05f;
        return static_cast<double>(t);
    }

    void findNeed(SongNote& n) const {
        const double end = std::min(n.end, n.natural);
        n.need = n.rings = std::max(n.start + 0.03, end - std::min<double>(OVERLAP, 0.2 * (end - n.start))); // legato to nie dwuglos
    }

    // Kolejne zdarzenie MIDI, w kolejnosci czasu.
    void hear(uint8_t status, uint8_t d1, uint8_t d2, double time, std::span<const uint8_t> sysex = {}) {
        const int ch = status & 15, key = d1 & 127, kind = status & 0xF0;
        auto& pressed = down[static_cast<size_t>(ch)];
        MidiChannel& c = midi.channels[static_cast<size_t>(ch)];
        if (kind == 0x80 || kind == 0x90) {
            int again = -1; // podwojona w jednej chwili: liczy sie ostatnia
            std::erase_if(pressed, [&](int i) {
                SongNote& n = notes[static_cast<size_t>(i)];
                if (n.key != key) return false;
                finish(n, time);
                if (kind == 0x90 && d2 && time - n.start < 0.005) again = i;
                return true;
            });
            if (kind == 0x80 || d2 == 0) return;
            const auto sound = drums::soundOf(c, key);
            const bool effect = sound && sound->tone; // ptaki i telefon to tez nuty
            const Program& g = PROGRAM_TABLE[effect ? static_cast<size_t>(sound->program) : c.program];
            if (!effect && (sound || c.drums || drums::isXgEffect(c) || !melodic(g))) return;
            SongNote n;
            n.start = again >= 0 ? notes[static_cast<size_t>(again)].start : time;
            n.channel = ch;
            n.key = key;
            n.velocity = d2 & 127;
            n.program = &g;
            n.part = ch * 128 + static_cast<int>(loudness::indexOf(g));
            n.pitch = static_cast<float>(key) + c.pitchOffset();
            n.shift = effect ? int8_t{} : static_cast<int8_t>(loudness::bassShift(g));
            n.natural = n.start + (effect ? static_cast<double>(sound->seconds()) : fadeTime(g, key));
            const float db = loudness::midiDb(n.velocity, c, midi.masterVolume);
            n.level = db + loudness::importance(g);
            n.excess = loudness::triangleExcess(g, static_cast<float>(key), db);
            if (again >= 0) {
                notes[static_cast<size_t>(again)] = n;
            } else {
                again = static_cast<int>(notes.size());
                notes.push_back(n);
            }
            if (!effect || !c.drums || sound->decayFrames == drums::FOREVER) pressed.push_back(again);
            else finish(notes.back(), n.natural);
        } else if (kind == 0xB0) {
            midi.controlChange(ch, d1 & 127, d2 & 127);
            if (d1 == 7 || d1 == 11) // dzwiek, ktory narasta sterownikiem, jest tak wazny jak jego szczyt
                for (const int i : pressed) {
                    SongNote& n = notes[static_cast<size_t>(i)];
                    const float db = loudness::midiDb(n.velocity, c, midi.masterVolume);
                    n.level = std::max(n.level, db + loudness::importance(*n.program));
                    n.excess = std::min(n.excess, loudness::triangleExcess(*n.program, static_cast<float>(n.key), db));
                }
            if (d1 == 120 || d1 >= 123) {
                for (const int i : pressed) finish(notes[static_cast<size_t>(i)], time);
                pressed.clear();
            }
        } else if (kind == 0xC0) {
            midi.setProgram(ch, d1 & 127);
        } else if (kind == 0xE0) {
            c.bend = (d2 << 7 | d1) - 8192;
        } else if (kind == 0xF0) {
            midi.sysEx(sysex);
        }
    }

    double length(const SongNote& n) const { return std::clamp(n.need - n.start, 0.03, 2.0); }

    // Szarpane struny wybrzmiewaja jedna na druga, ale to jedna linia: kanal jest potrzebny tylko do nastepnego dzwieku.
    void findLines() {
        struct Line { int count = 0, ringing = 0; std::vector<std::pair<int, double>> next; };
        std::map<int, Line> lines;
        std::map<int, double> following, chord; // partia -> poczatek nastepnego akordu i tego, do ktorego nalezy nuta
        for (size_t i = notes.size(); i-- > 0;) {
            const SongNote& n = notes[i];
            auto [c, first] = chord.try_emplace(n.part, n.start);
            if (!first && c->second > n.start + CHORD) following[n.part] = c->second, c->second = n.start;
            Line& line = lines[n.part];
            line.count++;
            const auto f = following.find(n.part);
            const bool over = f != following.end() && n.need > f->second + 0.03;
            bool alone = true;
            eachTogether(i, [&](size_t) { alone = false; });
            line.ringing += over && alone;
            if (over) line.next.emplace_back(static_cast<int>(i), f->second);
        }
        for (const auto& [part, line] : lines) {
            if (line.count >= 8 && static_cast<float>(line.ringing) > p.ring * static_cast<float>(line.count))
                for (const auto& [i, next] : line.next) notes[static_cast<size_t>(i)].need = next;
        }
    }

    // Gdy wszystko juz ma swoje miejsce, struny wybrzmiewaja dalej na kanalach, ktore zostaly wolne.
    void letRing() {
        std::array<std::vector<uint8_t>, POOLS> busy = emptyGrid();
        const auto last = [&](double end, size_t from) { return std::min(busy[0].size(), std::max(from + 1, cell(end))); };
        for (const SongNote& n : notes)
            if (n.pool >= 0)
                for (size_t t = cell(n.start), to = last(n.need, t); t < to; t++) busy[static_cast<size_t>(n.pool)][t]++;
        for (SongNote& n : notes) {
            if (n.pool < 0 || n.rings <= n.need) continue;
            auto& b = busy[static_cast<size_t>(n.pool)];
            for (size_t t = std::max(cell(n.start) + 1, cell(n.need)), to = last(n.rings, t); t < to && b[t] < slots[static_cast<size_t>(n.pool)]; t++) b[t]++, n.need = static_cast<double>(t + 1) * STEP;
        }
    }

    // Jedno wzmocnienie na utwor. Trojkat gra zawsze tak samo glosno, wiec to reszta dopasowuje sie do niego: cicho zapisany
    // utwor inaczej mialby huczacy bas. Trojkat zostaje srednio 5 fonow pod Sound Canvas VA: reszta ma
    // wtedy wiecej stopni glosnosci, a GroovaScore chcialoby jeszcze ciszej (-3: -0.006, -9: +0.007). Najglosniejsze nuty zostaja miedzy polowa a pelnia skali. Przed rozdaniem kanalow
    // liczy sie to, co moze zagrac trojkat, a potem to, co naprawde gra.
    void balance() {
        double time = 0.0, excess = 0.0;
        std::vector<std::pair<float, double>> rest; // glosnosc wobec pelnej skali, czas
        double all = 0.0;
        for (const SongNote& n : notes) {
            const double t = length(n);
            const bool placed = n.voice >= 0;
            const bool tri = placed ? n.voice == TRIANGLE : n.low && !n.top && n.pitch < p.bassKey;
            if (tri) time += t, excess += t * n.excess;
            else {
                const Wave wave = placed ? (n.voice == SAW ? Wave::Saw : Wave::Pulse) : n.program->wave == Wave::Saw ? Wave::Saw : Wave::Pulse;
                const float db = n.level - loudness::importance(*n.program) - loudness::MEASURED + loudness::decibels(loudness::REFERENCE) + loudness::gainDb(*n.program, wave, n.pitch, n.program->duty, n.shift);
                rest.emplace_back(wave == Wave::Saw ? db - 3.0f : db, t), all += t;
            }
        }
        if (rest.empty()) return;
        std::ranges::sort(rest, std::greater{});
        double louder = 0.0;
        size_t i = 0;
        while (i + 1 < rest.size() && (louder += rest[i].second) < 0.02 * all) i++;
        const float peak = rest[i].first;
        const float wanted = time > 0.02 * all ? static_cast<float>(excess / time) + 5.0f : -3.0f - peak;
        gain = std::clamp(wanted, -6.0f - peak, 0.0f - peak);
    }

    // Na szesciu kanalach miesci sie tylko czesc nut, wiec melodia jest cichsza niz w Sound Canvas VA. O tyle samo cichsza musi byc
    // perkusja, bo inaczej zagluszy utwor.
    void compareLoudness() {
        double wanted = 0.0, played = 0.0;
        for (const SongNote& n : notes) {
            const float midi = n.level - loudness::importance(*n.program) - loudness::MEASURED, target = loudness::at(PROGRAM_LOUDNESS[loudness::indexOf(*n.program)], n.pitch) + midi;
            const double t = length(n);
            wanted += t * std::pow(10.0, target / 10.0);
            if (n.voice < 0) continue;
            const Wave wave = n.voice == TRIANGLE ? Wave::Triangle : n.voice == SAW ? Wave::Saw : Wave::Pulse;
            float level = loudness::at(loudness::curveOf(wave, n.program->duty), n.pitch + static_cast<float>(n.shift));
            if (wave != Wave::Triangle) {
                const float full = -loudness::decibels(loudness::REFERENCE);
                level += std::min(midi + loudness::gainDb(*n.program, wave, n.pitch, n.program->duty, n.shift) + gain, full);
            }
            played += t * std::pow(10.0, level / 10.0);
        }
        if (wanted > 0.0 && played > 0.0) drumGain = std::clamp(static_cast<float>(10.0 * std::log10(played / wanted)), -12.0f, 3.0f);
    }

    // Miejsce kazdej nuty: skrajna w calym utworze, ktory glos swojej partii.
    void findRoles() {
        std::vector<int> sounding;
        for (size_t i = 0, next = 0; i < notes.size(); i = next) {
            const double start = notes[i].start;
            while (next < notes.size() && notes[next].start <= start + CHORD) sounding.push_back(static_cast<int>(next++));
            std::erase_if(sounding, [&](int k) { const SongNote& n = notes[static_cast<size_t>(k)]; return n.start < start && n.need <= start + 0.03; });
            float loudest = -200.0f, high = -1.0f, deep = 200.0f;
            for (const int k : sounding) loudest = std::max(loudest, notes[static_cast<size_t>(k)].level);
            for (size_t k = i; k < next; k++)
                notes[k].echo = std::ranges::any_of(sounding, [&](int o) {
                    const SongNote &n = notes[k], &m = notes[static_cast<size_t>(o)];
                    const float apart = n.pitch - m.pitch;
                    return m.part == n.part && m.start >= start && apart > 0.5f && n.pitch < p.echoKey && apart < 24.5f && std::abs(std::remainder(apart, 12.0f)) < 0.5f;
                });
            for (const int k : sounding)
                if (const SongNote& n = notes[static_cast<size_t>(k)]; n.level > loudest - LOUD) high = std::max(high, n.echo ? -1.0f : n.pitch), deep = std::min(deep, n.pitch);
            for (size_t k = i; k < next; k++) {
                SongNote& n = notes[k];
                int above = 0, below = 0;
                float apart = 100.0f; // odstep od nastepnego wyzszego glosu
                for (const int o : sounding) {
                    const SongNote& m = notes[static_cast<size_t>(o)];
                    if (m.part != n.part || &m == &n) continue;
                    if (n.echo != m.echo) { // echo jest za wszystkimi wlasciwymi glosami
                        above += n.echo;
                        continue;
                    }
                    above += m.pitch > n.pitch || (m.pitch == n.pitch && &m < &n);
                    below += m.pitch < n.pitch;
                    if (m.pitch >= n.pitch) apart = std::min(apart, m.pitch - n.pitch);
                }
                n.above = std::min(above, BOTTOM - 1);
                n.deep = below == 0 && !n.echo && n.pitch < 60.0f;
                n.layer = above > 0 && n.deep && apart >= p.hand ? BOTTOM : n.above;
                n.top = !n.echo && n.level > loudest - LOUD && n.pitch >= high - 0.5f;
                n.low = n.level > loudest - LOUD && n.pitch <= deep + 0.5f;
                parts[n.part].add(n, length(n));
            }
        }
        for (SongNote& n : notes) // lewa reka, ktora gra na przemian bas i akordy, nie ma osobnej dolnej linii
            if (n.layer == BOTTOM && n.program->wave != Wave::Triangle && !parts[n.part].bassLine(BOTTOM, p.bassAll)) n.layer = n.above;
    }

    // Glos partii to jedna fraza na caly utwor: ma jedna waznosc i jedna fale.
    void makePhrases() {
        std::map<int, std::vector<int>> byPart;
        for (size_t i = 0; i < notes.size(); i++) byPart[notes[i].part].push_back(static_cast<int>(i));
        twins.resize(notes.size());
        std::ranges::iota(twins, 0);
        for (const auto& [part, list] : byPart) {
            std::map<int, Phrase> layers;
            for (const int i : list) layers[notes[static_cast<size_t>(i)].layer].notes.push_back(i);
            for (auto& [layer, f] : layers) {
                f.part = part, f.layer = layer;
                rate(f);
                phrases.push_back(std::move(f));
            }
            findTwins(list);
        }
        for (int& t : twins) t = twin(t);
        std::ranges::stable_sort(phrases, std::greater{}, &Phrase::priority);
    }

    // Blizniaczki: nuty tej samej partii, ktore w roznych miejscach utworu sa tym samym dzwiekiem tego samego fragmentu.
    // Fragment powtarza sie, gdy zgadzaja sie wysokosci i rytm co najmniej osmiu kolejnych akordow albo calej frazy.
    std::vector<int> twins; // nuta -> przedstawicielka jej blizniaczek
    int twin(int i) {
        while (twins[static_cast<size_t>(i)] != i) i = twins[static_cast<size_t>(i)] = twins[static_cast<size_t>(twins[static_cast<size_t>(i)])];
        return i;
    }
    void findTwins(const std::vector<int>& list) {
        constexpr size_t GRAM = 4, LONG = 8, TRIES = 48;
        struct Chord { double start; std::vector<int> notes; bool first; };
        std::vector<Chord> chords;
        double end = -1e9;
        for (const int i : list) {
            const SongNote& n = notes[static_cast<size_t>(i)];
            if (chords.empty() || n.start > chords.back().start + CHORD) chords.push_back({n.start, {}, n.start > end + p.gap});
            chords.back().notes.push_back(i);
            end = std::max(end, n.need);
        }
        const auto key = [&](int i) { return notes[static_cast<size_t>(i)].key; };
        for (Chord& c : chords) std::ranges::stable_sort(c.notes, {}, key);
        const size_t count = chords.size();
        const auto starts = [&](size_t i) { return i >= count || chords[i].first; };
        const auto equal = [&](size_t a, size_t b) { return std::ranges::equal(chords[a].notes, chords[b].notes, {}, key, key); };
        const auto rhythm = [&](size_t a, size_t b) { // odstep od poprzedniego akordu
            const double x = chords[a].start - chords[a - 1].start, y = chords[b].start - chords[b - 1].start;
            return std::abs(x - y) < 0.03 + 0.15 * std::min(x, y);
        };
        std::map<std::array<int, GRAM>, std::vector<size_t>> seen;
        const auto gram = [&](size_t i) {
            std::array<int, GRAM> g{};
            for (size_t k = 0; k < GRAM && (k == 0 || !starts(i + k)); k++) // krotsza fraza konczy sie zerami
                for (const int n : chords[i + k].notes) g[k] = g[k] * 131 + key(n) + 1;
            return g;
        };
        size_t known = 0; // dotad akordy maja juz blizniaczki
        for (size_t i = 0; i < count; i++) {
            auto& places = seen[gram(i)];
            if (i >= known || starts(i)) {
                size_t best = 0, from = 0;
                for (size_t t = places.size(), tries = 0; t-- > 0 && tries < TRIES; tries++) {
                    const size_t j = places[t];
                    size_t n = 0;
                    while (i + n < count && j + n < i && equal(i + n, j + n) && (n == 0 || (starts(i + n) && starts(j + n)) || rhythm(i + n, j + n))) n++;
                    const bool whole = starts(i) && starts(j) && [&] { // cala fraza
                        for (size_t k = 1; k <= n; k++) if (starts(i + k) && starts(j + k)) return true;
                        return false;
                    }();
                    if ((n >= LONG || whole) && n > best) best = n, from = j;
                }
                for (size_t n = 0; n < best; n++)
                    for (size_t k = 0; k < chords[i + n].notes.size(); k++) twins[static_cast<size_t>(twin(chords[i + n].notes[k]))] = twin(chords[from + n].notes[k]);
                known = std::max(known, i + best);
            }
            places.push_back(i);
        }
    }

    float inner(int layer) const { return p.second + p.further * static_cast<float>(layer == BOTTOM ? 0 : layer - 1); }

    void rate(Phrase& f) {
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
        const Program& g = *notes[static_cast<size_t>(f.notes.front())].program;
        const Part& part = parts[f.part];
        f.priority = p.loud * f.level + p.top * f.topShare;
        if (f.pitch < p.bassKey + 3.0f) f.priority += p.low * f.lowShare;
        if (f.bass && g.wave == Wave::Triangle) f.priority += p.native;
        const float leads = p.lead * static_cast<float>(part.top / part.time);
        if (f.layer == 0) f.priority += leads;
        else if (!f.bass) f.priority += 0.5f * leads - inner(f.layer); // drugi glos solowki przed akordami w tle
    }

    size_t cell(double t) const { return static_cast<size_t>(std::max(0.0, t) / STEP + 0.5); }

    std::array<std::vector<uint8_t>, POOLS> emptyGrid() const { // ile nut naraz gra na kazdej fali, co STEP
        double end = 0.0;
        for (const SongNote& n : notes) end = std::max(end, n.need);
        std::array<std::vector<uint8_t>, POOLS> grid;
        for (auto& g : grid) g.assign(cell(end) + 2, 0);
        return grid;
    }

    std::vector<int> phraseOf;    // nuta -> fraza
    std::vector<double> needs;    // do kiedy nuta chcialaby grac
    std::vector<float> priority;  // nuty
    std::vector<bool> muted;      // milczy z wyboru, a nie dlatego, ze zabraklo kanalu

    void placePhrases() {
        phraseOf.resize(notes.size()), priority.resize(notes.size()), muted.assign(notes.size(), false);
        for (const SongNote& n : notes) needs.push_back(n.need);
        for (size_t i = 0; i < phrases.size(); i++)
            for (const int k : phrases[i].notes) phraseOf[static_cast<size_t>(k)] = static_cast<int>(i), priority[static_cast<size_t>(k)] = phrases[i].priority;
        chooseWaves();
        play();
        keepWhole(); // wyciszone zwalniaja kanaly innym
        play();
        keepWhole();
        for (size_t i = 0; i < notes.size(); i++)
            if (muted[i]) notes[i].pool = -1, notes[i].need = needs[i];
    }

    // Liczy sie poczatek nuty: pozniej i tak zastapia ja nowe.
    void chooseWaves() {
        auto used = emptyGrid();
        const auto each = [&](const Phrase& f, double seconds, auto&& act) {
            for (const int k : f.notes) {
                const SongNote& n = notes[static_cast<size_t>(k)];
                for (size_t t = cell(n.start), last = std::max(t + 1, cell(std::min(n.need, n.start + seconds))); t < last; t++) act(t);
            }
        };
        for (Phrase& f : phrases) { // od najwazniejszej
            double least = 1e18;
            const auto allowed = wavesFor(f);
            for (const Pool pool : allowed) {
                double all = 0.0, taken = 0.0;
                each(f, 0.15, [&](size_t t) { all++, taken += used[static_cast<size_t>(pool)][t] >= slots[static_cast<size_t>(pool)]; });
                if (const double cost = taken / all + (pool == allowed.front() ? 0.0 : 0.05); cost < least) least = cost, f.pool = pool;
            }
            auto& mine = used[static_cast<size_t>(f.pool)];
            each(f, 0.3, [&](size_t t) { mine[t] = static_cast<uint8_t>(std::min(250, mine[t] + 1)); });
        }
    }

    // Od najbardziej pasujacej.
    std::vector<Pool> wavesFor(const Phrase& f) const {
        const Program& g = *notes[static_cast<size_t>(f.notes.front())].program;
        float excess = 0.0f, tolerance = 0.0f;
        for (const int i : f.notes) excess += notes[static_cast<size_t>(i)].excess - gain, tolerance += loudness::triangleTolerance(g, notes[static_cast<size_t>(i)].pitch);
        excess = (excess - tolerance) / static_cast<float>(f.notes.size());
        std::vector<Pool> list;
        // Linia basu to osobna linia albo lewa reka, a nie srodkowy glos akordu, pod ktorym bas akurat milczy.
        if (excess < p.over && (g.wave == Wave::Triangle || (f.bass && (f.layer == 0 || f.layer == BOTTOM) && parts.at(f.part).bassLine(f.layer, p.bassAll)))) list.push_back(Tri);
        if (g.wave == Wave::Saw && slots[Saw]) list.push_back(Saw);
        list.push_back(Pulse);
        if (g.wave != Wave::Saw && g.wave != Wave::None && slots[Saw] && f.layer == 0) list.push_back(Saw);
        return list;
    }

    // Jedno przejscie po nutach.
    void play() {
        static constexpr double ONSET = 0.03; // s; nuta przerwana tak wczesnie nie zabrzmi wcale
        for (size_t i = 0; i < notes.size(); i++) notes[i].pool = -1, notes[i].need = needs[i];
        std::array<std::vector<int>, POOLS> playing;
        std::vector<int> fresh;
        for (size_t next = 0; next < notes.size();) {
            const double now = notes[next].start;
            const auto worth = [&](int k) {
                const double age = now - notes[static_cast<size_t>(k)].start;
                return priority[static_cast<size_t>(k)] - (age > 0.05 ? p.age * static_cast<float>(age) : 0.0f);
            };
            for (fresh.clear(); next < notes.size() && notes[next].start <= now + CHORD; next++)
                if (!muted[next]) fresh.push_back(static_cast<int>(next));
            std::ranges::stable_sort(fresh, std::greater{}, worth);
            for (const int k : fresh) {
                SongNote& n = notes[static_cast<size_t>(k)];
                const int phrase = phraseOf[static_cast<size_t>(k)];
                const Pool pool = phrases[static_cast<size_t>(phrase)].pool;
                auto& on = playing[static_cast<size_t>(pool)];
                std::erase_if(on, [&](int o) { return notes[static_cast<size_t>(o)].need <= n.start + 0.001; });
                if (static_cast<int>(on.size()) >= slots[static_cast<size_t>(pool)]) {
                    auto victim = on.end();
                    for (auto o = on.begin(); o != on.end(); ++o) {
                        const SongNote& old = notes[static_cast<size_t>(*o)];
                        if (old.top && n.start - old.start > ONSET && phraseOf[static_cast<size_t>(*o)] != phrase) continue; // melodia
                        if (victim == on.end() || worth(*o) < worth(*victim)) victim = o;
                    }
                    if (victim == on.end() || worth(*victim) >= worth(k)) continue;
                    SongNote& old = notes[static_cast<size_t>(*victim)];
                    old.need = n.start;
                    if (n.start - old.start < ONSET) old.pool = -1;
                    on.erase(victim);
                }
                n.pool = pool;
                on.push_back(k);
            }
        }
    }

    // Dziurawa linia brzmi gorzej niz zadna, a dwa takie same miejsca zagrane roznie slychac jako blad. O nucie decyduja
    // wszystkie jej powtorzenia razem. Srodki akordow moga miec luki; w liniach odcinek miedzy pauzami gra caly albo wcale.
    void keepWhole() {
        static constexpr float LINE = 40.0f, MELODY = 60.0f; // dB; nuty odcinka, ktory zostaje, przed cala reszta
        struct Repeats { int played = 0, all = 0; };
        std::vector<Repeats> repeats(notes.size());
        for (size_t i = 0; i < notes.size(); i++) repeats[static_cast<size_t>(twins[i])].played += notes[i].pool >= 0, repeats[static_cast<size_t>(twins[i])].all++;
        for (const Phrase& f : phrases) {
            if (f.layer > 0) {
                for (const int k : f.notes)
                    if (const Repeats& r = repeats[static_cast<size_t>(twins[static_cast<size_t>(k)])]; r.all > 1) muted[static_cast<size_t>(k)] = static_cast<float>(r.played) < p.whole * static_cast<float>(r.all);
                continue;
            }
            for (size_t from = 0, to = 0; from < f.notes.size(); from = to) {
                int fits = 0, top = 0;
                for (to = from; to < f.notes.size() && (to == from || notes[static_cast<size_t>(f.notes[to])].start - notes[static_cast<size_t>(f.notes[to - 1])].start < p.rest); to++) {
                    const auto k = static_cast<size_t>(f.notes[to]);
                    const Repeats& r = repeats[static_cast<size_t>(twins[k])];
                    top += notes[k].top, fits += 2 * r.played >= r.all;
                }
                const auto all = static_cast<float>(to - from);
                const bool melody = static_cast<float>(top) > p.melody * all, keep = melody || static_cast<float>(fits) >= p.whole * all;
                for (size_t i = from; i < to; i++) {
                    const auto k = static_cast<size_t>(f.notes[i]);
                    muted[k] = !keep;
                    if (keep) priority[k] = f.priority + (melody ? MELODY : LINE);
                }
            }
        }
        for (size_t i = 0; i < notes.size(); i++) // akord bez swojej gornej nuty brzmi jak inna melodia
            if (notes[i].layer > 0 && notes[i].layer != BOTTOM)
                eachTogether(i, [&](size_t k) { if (notes[k].layer == 0 && muted[k]) muted[i] = true; });
    }

    // Pozostale nuty tego samego akordu partii.
    template <class Do> void eachTogether(size_t i, Do&& act) const {
        const SongNote& n = notes[i];
        for (size_t k = i; k-- > 0 && notes[k].start >= n.start - CHORD;)
            if (notes[k].part == n.part) act(k);
        for (size_t k = i + 1; k < notes.size() && notes[k].start <= n.start + CHORD; k++)
            if (notes[k].part == n.part) act(k);
    }

    static bool tooLow(float pitch, int voice) {
        return pitch < NesChip::lowestPitch(voice == TRIANGLE ? 32 : voice == SAW ? 14 : 16, voice == VRC_PULSE1 || voice == VRC_PULSE2 || voice == SAW ? 0xFFF : 0x7FF);
    }
    static float sounds(const SongNote& n) { return n.pitch + static_cast<float>(n.shift); }

    // Pulse NES schodzi do 55 Hz. Pojedyncze nuty przeskakujace o oktawe psuja melodie, wiec glos, ktory sie nie miesci, gra caly o
    // oktawe wyzej, a gdy jest to glowny glos partii, to z cala partia.
    void liftLow() {
        std::set<int> whole;
        std::vector<bool> up(phrases.size());
        for (size_t i = 0; i < phrases.size(); i++) {
            up[i] = std::ranges::any_of(phrases[i].notes, [&](int k) { const SongNote& n = notes[static_cast<size_t>(k)]; return n.voice >= 0 && tooLow(sounds(n), n.voice); });
            if (up[i] && phrases[i].layer == 0) whole.insert(phrases[i].part);
        }
        for (size_t i = 0; i < phrases.size(); i++)
            if (up[i] || whole.contains(phrases[i].part))
                for (const int k : phrases[i].notes) notes[static_cast<size_t>(k)].shift += 12;
    }

    // Kanaly tej samej fali brzmia jednakowo, wiec wybor sluzy tylko temu, by dzwieki mogly wybrzmiec.
    void assignVoices() {
        struct Slot { double until = -1.0; int part = -1; };
        std::array<Slot, 4> pulse;
        std::set<int> deep; // glosy, ktore schodza ponizej zasiegu pulse 2A03, trzymaja sie VRC6, a reszta im ustepuje
        const auto phrase = [this](const SongNote& n) { return phraseOf[static_cast<size_t>(&n - notes.data())]; };
        for (const SongNote& n : notes)
            if (n.pool == Pulse && tooLow(sounds(n), PULSE1)) deep.insert(phrase(n));
        const auto fits = [&](const SongNote& n, int v) { return deep.empty() || (v >= 2) == deep.contains(phrase(n)); };
        std::vector<int> order(notes.size());
        std::ranges::iota(order, 0);
        std::ranges::stable_sort(order, {}, [&](int k) { const SongNote& n = notes[static_cast<size_t>(k)]; return std::pair(cell(n.start), !deep.contains(phrase(n))); });
        for (const int k : order) {
            SongNote& n = notes[static_cast<size_t>(k)];
            if (n.pool == Tri) n.voice = TRIANGLE;
            if (n.pool == Saw) n.voice = SAW;
            if (n.pool != Pulse) continue;
            int best = -1;
            for (int v = 0; v < slots[Pulse]; v++) {
                const Slot& s = pulse[static_cast<size_t>(v)];
                if (s.until > n.start + STEP) continue;
                if (best >= 0 && fits(n, v) != fits(n, best)) {
                    if (fits(n, v)) best = v;
                    continue;
                }
                if (best < 0 || (s.part == n.part) > (pulse[static_cast<size_t>(best)].part == n.part) ||
                    ((s.part == n.part) == (pulse[static_cast<size_t>(best)].part == n.part) && s.until < pulse[static_cast<size_t>(best)].until)) best = v;
            }
            if (best < 0) // zaokraglenia: oddaje ten, ktory konczy najwczesniej
                best = static_cast<int>(std::ranges::min_element(pulse.begin(), pulse.begin() + slots[Pulse], {}, &Slot::until) - pulse.begin());
            pulse[static_cast<size_t>(best)] = {n.need, n.part};
            n.voice = static_cast<int8_t>(PULSE1 + best);
        }
    }
};
