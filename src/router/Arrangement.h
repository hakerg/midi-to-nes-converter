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
#include <ranges>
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
    float section = 16.0f;   // cwiercnuty; glos, ktory tyle milczy, przestal grac, a zmiany skladu blizsze niz tyle to jedno przejscie
    // Kto ustepuje, gdy brakuje kanalow
    float age = 120.0f;      // dB na sekunde: tyle traci na waznosci nuta, ktora juz brzmi, wiec nowa zwykle ja zastepuje
    float whole = 0.85f;     // linia, z ktorej w danym rodzaju sekcji zmiesciloby sie mniej, nie gra w nim wcale
    float half = 0.5f;       // to samo dla nizszych glosow akordu, w ktorych luki mniej slychac
    float melody = 0.3f;     // linia, ktorej tyle nut jest najwyzszym glosem utworu, gra zawsze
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
            Entry{"aHand", &P::hand, 0, 24}, Entry{"aRing", &P::ring, 0, 1}, Entry{"aSection", &P::section, 1, 256},
            Entry{"aAge", &P::age, 0, 500}, Entry{"aWhole", &P::whole, 0, 1}, Entry{"aMelody", &P::melody, 0, 1}, Entry{"aHalf", &P::half, 0, 1},
            Entry{"aEchoKey", &P::echoKey, 0, 127}, Entry{"aFade", &P::fade, 4, 40},
            Entry{"aBassKey", &P::bassKey, 45, 65}, Entry{"aBassAll", &P::bassAll, 0, 1}, Entry{"aOver", &P::over, 0, 15}, Entry{"aDetune", &P::detune, 0, 30}};
        return table;
    }
};
inline ArrangeParams defaultArrange;

// ============================================================================
// Aranzacja calego utworu na szesc kanalow melodycznych NES, ulozona przed graniem.
// ----------------------------------------------------------------------------
// Partia to kanal MIDI i instrument, a jej glosy licza sie od gory akordu. Utwor dzieli sie na sekcje: te, w ktorych
// graja te same glosy, sa jednego rodzaju. Cztery kanaly pulse brzmia jednakowo, wiec sa wspolne.
//   1. waznosc: jedna dla glosu w danym rodzaju sekcji. glosne, prowadzace melodie i bas przed tlem i srodkami akordow
//   2. fala:    jedna dla glosu na caly utwor. Od najwazniejszego, kazdy bierze te z dozwolonych, na ktorej wazniejsze zostawiaja mu najwiecej miejsca
//   3. nuty:    po kolei. Gdy wszystkie kanaly fali graja, nowa nuta zastepuje najmniej wazna, a kazda brzmiaca z czasem
//               traci na waznosci. Melodie przerywa tylko jej nastepna nuta
//   4. calosc:  glos gra w calym rodzaju sekcji albo wcale, wiec powtorzone sekcje graja tak samo.
//               Na zwolnione miejsca wchodza te, ktore zmieszcza sie prawie w calosci
// ============================================================================
class Arrangement {
public:
    struct SongNote {
        double start = 0.0, end = 1e9; // end: puszczenie klawisza
        double need = 0.0;             // do kiedy musi miec kanal: puszczona albo juz wybrzmiala
        double rings = 0.0;            // do kiedy moze brzmiec, jesli jest wolny kanal
        int channel = 0, key = 0, velocity = 0, part = 0, chord = 0, layer = 0;
        const Program* program = nullptr;
        float level = 0.0f, pitch = 0.0f, excess = 0.0f;
        bool top = false, low = false, echo = false, deep = false; // deep: najnizszy i niski dzwiek swojego akordu
        int section = 0;               // rodzaj sekcji, w ktorej sie zaczyna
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
        findChords();
        findLines();
        findRoles();
        findSections(file);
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
    std::vector<std::vector<int>> chords; // nuty jednej partii uderzone razem, od gornej: ona jest melodia
    std::map<int, Part> parts;
    std::vector<Phrase> voices;  // glos partii w calym utworze: jedna fala i jedna oktawa
    std::vector<Phrase> phrases; // glos partii w jednym rodzaju sekcji: jedna waznosc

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

    // Akord to jedno uderzenie partii: gorny ton i jego dalsze glosy. Drobne przesuniecia miedzy nutami sie nie licza.
    void findChords() {
        std::map<int, int> last; // partia -> jej ostatni akord
        for (size_t i = 0; i < notes.size(); i++) {
            const auto [c, first] = last.try_emplace(notes[i].part, -1);
            if (first || notes[i].start > notes[static_cast<size_t>(chords[static_cast<size_t>(c->second)].front())].start + CHORD) {
                c->second = static_cast<int>(chords.size());
                chords.emplace_back();
            }
            notes[i].chord = c->second;
            chords[static_cast<size_t>(c->second)].push_back(static_cast<int>(i));
        }
        const auto at = [this](int k) -> SongNote& { return notes[static_cast<size_t>(k)]; };
        for (auto& chord : chords) {
            for (const int k : chord) // w niskich oktawach gorna nuta to tylko echo dolnej
                at(k).echo = at(k).pitch < p.echoKey && std::ranges::any_of(chord, [&](int o) {
                    const float apart = at(k).pitch - at(o).pitch;
                    return apart > 0.5f && apart < 24.5f && std::abs(std::remainder(apart, 12.0f)) < 0.5f;
                });
            std::ranges::stable_sort(chord, {}, [&](int k) { return std::pair(at(k).echo, -at(k).pitch); });
            size_t lowest = chord.size() - 1;
            while (at(chord[lowest]).echo) lowest--; // echo jest za wszystkimi wlasciwymi glosami
            for (size_t i = 0; i < chord.size(); i++) at(chord[i]).layer = std::min(static_cast<int>(i), BOTTOM - 1);
            SongNote& n = at(chord[lowest]);
            n.deep = n.pitch < 60.0f;
            if (lowest > 0 && n.deep && at(chord[lowest - 1]).pitch - n.pitch >= p.hand) n.layer = BOTTOM;
        }
    }

    // Szarpane struny wybrzmiewaja jedna na druga, ale to jedna linia: kanal jest potrzebny tylko do nastepnego dzwieku.
    void findLines() {
        struct Line { int count = 0, ringing = 0; double following = 1e9; std::vector<std::pair<int, double>> next; };
        std::map<int, Line> lines;
        for (const auto& chord : chords | std::views::reverse) {
            double start = 1e9;
            Line& line = lines[notes[static_cast<size_t>(chord.front())].part];
            for (const int k : chord) {
                const SongNote& n = notes[static_cast<size_t>(k)];
                const bool over = n.need > line.following + 0.03;
                line.count++;
                line.ringing += over && chord.size() == 1;
                if (over) line.next.emplace_back(k, line.following);
                start = std::min(start, n.start);
            }
            line.following = start;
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
            for (const int k : sounding)
                if (const SongNote& n = notes[static_cast<size_t>(k)]; n.level > loudest - LOUD) high = std::max(high, n.echo ? -1.0f : n.pitch), deep = std::min(deep, n.pitch);
            for (size_t k = i; k < next; k++) {
                SongNote& n = notes[k];
                n.top = !n.echo && n.level > loudest - LOUD && n.pitch >= high - 0.5f;
                n.low = n.level > loudest - LOUD && n.pitch <= deep + 0.5f;
                parts[n.part].add(n, length(n));
            }
        }
        for (const auto& chord : chords) // lewa reka, ktora gra na przemian bas i akordy, nie ma osobnej dolnej linii
            for (size_t i = 0; i < chord.size(); i++)
                if (SongNote& n = notes[static_cast<size_t>(chord[i])]; n.layer == BOTTOM && n.program->wave != Wave::Triangle && !parts[n.part].bassLine(BOTTOM, p.bassAll))
                    n.layer = std::min(static_cast<int>(i), BOTTOM - 1);
    }

    // Sekcja trwa, dopoki graja te same glosy. Zaczyna sie na kresce taktowej, przy ktorej jakis instrument wchodzi albo milknie, albo
    // z pojedynczych nut przechodzi na akordy: to wejscie jego nastepnego glosu. Ten sam zestaw glosow to ten sam rodzaj sekcji,
    // wiec zmiana skladu w jednej nie psuje innych, a powtorzona sekcja gra tak samo.
    void findSections(const MidiFile& file) {
        using Voice = std::pair<int, int>; // partia i glos; dalsze glosy duzych akordow licza sie razem
        struct Span { double from, to; };
        std::map<Voice, std::vector<Span>> spans;
        for (const SongNote& n : notes) {
            auto& list = spans[{n.part, n.layer == BOTTOM ? BOTTOM : std::min(n.layer, 3)}];
            const double from = file.beatAt(n.start), to = std::max(from + 0.01, file.beatAt(std::min(n.end, n.natural)));
            if (list.empty() || from - list.back().to >= p.section) list.push_back({from, to});
            list.back().to = std::max(list.back().to, to);
        }
        struct Change { std::vector<Voice> leave, enter; };
        std::map<double, Change> changes;
        for (const auto& [voice, list] : spans)
            for (const Span& s : list) {
                const double from = file.nearestBar(s.from), to = file.nearestBar(s.to);
                if (to > from) changes[from].enter.push_back(voice), changes[to].leave.push_back(voice);
            }
        std::map<std::set<Voice>, int> kinds;
        std::set<Voice> playing;
        int kind = 0; // przed pierwsza zmiana
        kinds[playing] = kind;
        auto next = changes.begin();
        for (SongNote& n : notes) {
            const double now = file.beatAt(n.start) + 0.05; // nuta tuz przed kreska taktowa
            if (next != changes.end() && next->first <= now) {
                for (const double first = next->first; next != changes.end() && (next->first <= now || next->first < first + p.section); ++next) {
                    for (const Voice& v : next->second.leave) playing.erase(v);
                    playing.insert(next->second.enter.begin(), next->second.enter.end());
                }
                kind = kinds.try_emplace(playing, static_cast<int>(kinds.size())).first->second;
            }
            n.section = kind;
        }
    }

    void makePhrases() {
        std::map<std::array<int, 3>, Phrase> whole, parted;
        for (size_t i = 0; i < notes.size(); i++) {
            const SongNote& n = notes[i];
            whole[{n.part, n.layer, 0}].notes.push_back(static_cast<int>(i));
            parted[{n.part, n.layer, n.section}].notes.push_back(static_cast<int>(i));
        }
        const auto rank = [this](std::map<std::array<int, 3>, Phrase>& from, std::vector<Phrase>& to) {
            for (auto& [key, f] : from) {
                f.part = key[0], f.layer = key[1];
                rate(f);
                to.push_back(std::move(f));
            }
            std::ranges::stable_sort(to, std::greater{}, &Phrase::priority);
        };
        rank(whole, voices), rank(parted, phrases);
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
        for (const SongNote& n : notes) end = std::max(end, n.rings);
        std::array<std::vector<uint8_t>, POOLS> grid;
        for (auto& g : grid) g.assign(cell(end) + 2, 0);
        return grid;
    }

    std::vector<int> voiceOf;     // nuta -> glos w calym utworze
    std::vector<double> needs;    // do kiedy nuta chcialaby grac
    std::vector<float> priority;  // nuty
    std::vector<bool> muted;      // milczy z wyboru, a nie dlatego, ze zabraklo kanalu

    void placePhrases() {
        voiceOf.resize(notes.size()), priority.resize(notes.size()), muted.assign(notes.size(), false);
        for (const SongNote& n : notes) needs.push_back(n.need);
        for (size_t i = 0; i < voices.size(); i++)
            for (const int k : voices[i].notes) voiceOf[static_cast<size_t>(k)] = static_cast<int>(i);
        for (const Phrase& f : phrases)
            for (const int k : f.notes) priority[static_cast<size_t>(k)] = f.priority;
        chooseWaves();
        play();
        keepWhole();
        fillGaps();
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
        for (Phrase& f : voices) { // od najwazniejszego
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
                const int voice = voiceOf[static_cast<size_t>(k)];
                const Pool pool = voices[static_cast<size_t>(voice)].pool;
                auto& on = playing[static_cast<size_t>(pool)];
                std::erase_if(on, [&](int o) { return notes[static_cast<size_t>(o)].need <= n.start + 0.001; });
                if (static_cast<int>(on.size()) >= slots[static_cast<size_t>(pool)]) {
                    auto victim = on.end();
                    for (auto o = on.begin(); o != on.end(); ++o) {
                        const SongNote& old = notes[static_cast<size_t>(*o)];
                        if (old.top && n.start - old.start > ONSET && !(n.top && voiceOf[static_cast<size_t>(*o)] == voice)) continue; // melodia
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

    // Dziurawa linia brzmi gorzej niz zadna, a dwa takie same miejsca zagrane roznie slychac jako blad. Glos gra wiec w calym
    // rodzaju sekcji albo wcale, a melodia zawsze.
    void keepWhole() {
        static constexpr float LINE = 40.0f, MELODY = 60.0f; // dB; nuty glosu, ktory zostaje, przed cala reszta
        for (const Phrase& f : phrases) {
            int fits = 0, top = 0;
            for (const int k : f.notes) fits += notes[static_cast<size_t>(k)].pool >= 0, top += notes[static_cast<size_t>(k)].top;
            const auto all = static_cast<float>(f.notes.size());
            const bool line = f.layer == 0, melody = line && static_cast<float>(top) > p.melody * all;
            const bool keep = melody || static_cast<float>(fits) >= (line ? p.whole : p.half) * all;
            for (const int k : f.notes) {
                muted[static_cast<size_t>(k)] = !keep;
                if (keep && line) priority[static_cast<size_t>(k)] = f.priority + (melody ? MELODY : LINE);
            }
        }
        for (const auto& chord : chords) // akord bez swojej gornej nuty brzmi jak inna melodia
            if (muted[static_cast<size_t>(chord.front())])
                for (const int k : chord)
                    if (notes[static_cast<size_t>(k)].layer != BOTTOM) muted[static_cast<size_t>(k)] = true;
    }

    // Wyciszone glosy zostawiaja miejsce, na ktorym inne zmieszcza sie prawie w calosci. Od najwazniejszego.
    void fillGaps() {
        auto busy = emptyGrid();
        const auto cells = [&](int k) { // kiedy nuta chce grac
            const size_t from = cell(notes[static_cast<size_t>(k)].start);
            return std::pair(from, std::max(from + 1, cell(needs[static_cast<size_t>(k)])));
        };
        const auto occupy = [&](int k, Pool pool) {
            for (auto [t, to] = cells(k); t < to; t++) busy[static_cast<size_t>(pool)][t]++;
        };
        for (size_t i = 0; i < notes.size(); i++)
            if (!muted[i] && notes[i].pool >= 0) occupy(static_cast<int>(i), static_cast<Pool>(notes[i].pool));
        for (const Phrase& f : phrases) {
            const auto first = static_cast<size_t>(f.notes.front());
            if (!muted[first]) continue;
            const Pool pool = voices[static_cast<size_t>(voiceOf[first])].pool;
            const auto fits = std::ranges::count_if(f.notes, [&](int k) {
                const auto& chord = chords[static_cast<size_t>(notes[static_cast<size_t>(k)].chord)];
                if (f.layer != 0 && f.layer != BOTTOM && muted[static_cast<size_t>(chord.front())]) return false; // bez swojej gornej nuty
                const auto [from, to] = cells(k);
                const auto& b = busy[static_cast<size_t>(pool)];
                return std::all_of(b.begin() + static_cast<std::ptrdiff_t>(from), b.begin() + static_cast<std::ptrdiff_t>(to), [&](int n) { return n < slots[static_cast<size_t>(pool)]; });
            });
            if (static_cast<float>(fits) < p.whole * static_cast<float>(f.notes.size())) continue;
            for (const int k : f.notes) muted[static_cast<size_t>(k)] = false, occupy(k, pool);
        }
    }

    static bool tooLow(float pitch, int voice) {
        return pitch < NesChip::lowestPitch(voice == TRIANGLE ? 32 : voice == SAW ? 14 : 16, voice == VRC_PULSE1 || voice == VRC_PULSE2 || voice == SAW ? 0xFFF : 0x7FF);
    }
    static float sounds(const SongNote& n) { return n.pitch + static_cast<float>(n.shift); }

    // Pulse NES schodzi do 55 Hz. Pojedyncze nuty przeskakujace o oktawe psuja melodie, wiec glos, ktory sie nie miesci, gra caly o
    // oktawe wyzej, a gdy jest to glowny glos partii, to z cala partia.
    void liftLow() {
        std::set<int> whole;
        std::vector<bool> up(voices.size());
        for (size_t i = 0; i < voices.size(); i++) {
            up[i] = std::ranges::any_of(voices[i].notes, [&](int k) { const SongNote& n = notes[static_cast<size_t>(k)]; return n.voice >= 0 && tooLow(sounds(n), n.voice); });
            if (up[i] && voices[i].layer == 0) whole.insert(voices[i].part);
        }
        for (size_t i = 0; i < voices.size(); i++)
            if (up[i] || whole.contains(voices[i].part))
                for (const int k : voices[i].notes) notes[static_cast<size_t>(k)].shift += 12;
    }

    // Kanaly tej samej fali brzmia jednakowo, wiec wybor sluzy tylko temu, by dzwieki mogly wybrzmiec.
    void assignVoices() {
        struct Slot { double until = -1.0; int part = -1; };
        std::array<Slot, 4> pulse;
        std::set<int> deep; // glosy, ktore schodza ponizej zasiegu pulse 2A03, trzymaja sie VRC6, a reszta im ustepuje
        const auto voice = [this](const SongNote& n) { return voiceOf[static_cast<size_t>(&n - notes.data())]; };
        for (const SongNote& n : notes)
            if (n.pool == Pulse && tooLow(sounds(n), PULSE1)) deep.insert(voice(n));
        const auto fits = [&](const SongNote& n, int v) { return deep.empty() || (v >= 2) == deep.contains(voice(n)); };
        std::vector<int> order(notes.size());
        std::ranges::iota(order, 0);
        std::ranges::stable_sort(order, {}, [&](int k) { const SongNote& n = notes[static_cast<size_t>(k)]; return std::pair(cell(n.start), !deep.contains(voice(n))); });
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
