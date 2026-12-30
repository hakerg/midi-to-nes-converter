#pragma once
#include "../midi/MidiFile.h"
#include "../midi/MidiState.h"
#include "../music/DrumMap.h"
#include "../music/Loudness.h"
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
    float loud = 0.5f;       // ile z glosnosci frazy liczy sie do kolejnosci
    float top = 45.0f;       // fraza jest najwyzszym z glosnych glosow
    float lead = 20.0f;       // jej partia jest najwyzsza przez caly utwor; nizsze glosy tej partii dostaja polowe
    float low = 30.0f;       // fraza jest basem...
    float native = 20.0f;    // ...a jej instrument sam jest trojkatem
    float second = 30.0f;     // strata drugiego glosu akordu
    float further = 10.0f;   // i kazdego nastepnego
    float copy = 40.0f;      // strata frazy, ktorej dzwieki graja juz w innej partii: inaczej kopie wypychaja z kanalow inne nuty
    float echo = 3.0f;       // dB; nuta o tyle cichsza od rownoczesnej, nizszej nuty swojej partii o oktawe lub dwie tylko ja barwi, a melodia jest tamta
    float echoKey = 48.0f;   // ponizej tej wysokosci zawsze: w oktawach lewej reki basem jest dolna nuta
    // Podzial na frazy
    float hand = 5.0f;       // poltony; dolny glos partii oddalony o tyle od reszty to osobna linia (lewa reka)
    float ring = 0.5f;       // partia, ktorej tyle nut wchodzi pojedynczo i brzmi jeszcze przy nastepnych (szarpane struny), gra jedna linie, a nie akordy; 1 = nigdy
    float gap = 1.5f;       // s pauzy miedzy frazami
    float miss = 0.1f;       // tyle nut frazy moze sie nie zmiescic, zanim zostanie podzielona albo pominieta
    float run = 2.0f;        // s; krotszego kawalka frazy nie warto grac
    float move = 1.0f;       // samodzielna linia bez miejsca przestawia na inna fale frazy, ktore ja blokuja; 0 = nie
    // Stala obsada (gdy caly utwor jest znany)
    float stretch = 8.0f;    // s; samodzielna linia gra tez tak dlugie odcinki, ktore nie mieszcza sie w kazdym powtorzeniu
    float fill = 1.0f;       // s; na koniec tak dlugie kawalki wchodza na kanaly, ktore zostaly wolne; 0 = nie
    float fade = 14.0f;      // dB; nuta, ktora tak przycichla, oddaje kanal
    // Fala
    float bassKey = 65.0f;   // do tej sredniej wysokosci bas gra trojkat
    float bassAll = 0.8f;    // linia obcego instrumentu, na ktora sklada sie tyle najnizszych dzwiekow jego partii; inaczej trojkat gralby co ktorys
    float over = 5.0f;       // fony, o ktore trojkat moze zagrac fraze za glosno
    // Te same dzwieki na kilku kanalach
    float detune = 10.0f;     // centy...
    float detuneHz = 1.0f;    // ...ale najwyzej tyle Hz...
    float detuneMin = 7.0f;   // ...i nie mniej niz tyle centow
    // Arpeggio
    float arp = 3.0f;        // akord ma co najmniej tyle glosow, 0 = nigdy
    float arpSize = 3.0f;    // najwiecej nut na kanale
    float arpTime = 0.15f;   // s; krotszy akord nie zdazy zabrzmiec
    float arpAlways = 0.9f;  // partia nadaje sie, gdy tyle jej czasu to co najmniej dwuglos...
    float arpChords = 0.5f;  // ...tyle to akordy...
    float arpKey = 48.0f;    // C3, 131 Hz: nizszy dzwiek nie zdazy w jednej kolejce (1/60 s) zrobic dwoch drgan i tylko brzeczy
    float arpShare = 0.2f;   // ...a w tylu z nich zabraklo kanalu

    struct Entry { std::string_view name; float ArrangeParams::*field; float min, max; };
    static const auto& entries() {
        using P = ArrangeParams;
        static const std::array table = {
            Entry{"vrc6", &P::vrc6, 0, 1}, Entry{"aLoud", &P::loud, 0.2f, 1.5f}, Entry{"aTop", &P::top, 0, 60}, Entry{"aLead", &P::lead, 0, 40},
            Entry{"aLow", &P::low, 0, 60}, Entry{"aNative", &P::native, 0, 20}, Entry{"aSecond", &P::second, 0, 50}, Entry{"aFurther", &P::further, 0, 30}, Entry{"aCopy", &P::copy, 0, 90}, Entry{"aFill", &P::fill, 0, 8},
            Entry{"aHand", &P::hand, 0, 24}, Entry{"aRing", &P::ring, 0, 1}, Entry{"aGap", &P::gap, 0.2f, 4},
            Entry{"aMiss", &P::miss, 0, 0.3f}, Entry{"aRun", &P::run, 0.5f, 12}, Entry{"aMove", &P::move, 0, 1},
            Entry{"aStretch", &P::stretch, 0, 1000}, Entry{"aEcho", &P::echo, 0, 100}, Entry{"aFade", &P::fade, 4, 40}, Entry{"aBassKey", &P::bassKey, 45, 65}, Entry{"aBassAll", &P::bassAll, 0, 1}, Entry{"aOver", &P::over, 0, 15},
            Entry{"aDetune", &P::detune, 0, 30}, Entry{"aDetuneHz", &P::detuneHz, 0.1f, 100}, Entry{"aArpKey", &P::arpKey, 0, 127}, Entry{"aEchoKey", &P::echoKey, 0, 127}, Entry{"aArpAlways", &P::arpAlways, 0, 1}, Entry{"aArpChords", &P::arpChords, 0, 1}, Entry{"aArpShare", &P::arpShare, 0, 1}, Entry{"aDetuneMin", &P::detuneMin, 0, 30}, Entry{"aArp", &P::arp, 0, 6}, Entry{"aArpSize", &P::arpSize, 2, 6}, Entry{"aArpTime", &P::arpTime, 0.03f, 1}};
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
//   3. gdy sie nie miesci: samodzielna linia przestawia blokujace ja frazy na inna fale, jesli moga tam zagrac w calosci.
//                 Inaczej gra tylko te dluzsze kawalki, ktore mieszcza sie bez ciecia, albo wcale
//   4. obsada:    kazdy glos partii jest jedna fraza: gra zawsze na tej samej fali, a powtorzone
//                 fragmenty tak samo. Co nie miesci sie w kazdym powtorzeniu, nie gra, oprocz dlugich odcinkow samodzielnych linii
//   5. kopie:     fraza, ktorej nuty graja juz w innej partii, spada na koniec kolejki
//   6. reszta:    co zostalo, gra tam, gdzie kanaly sa wolne przynajmniej przez sekunde
//   7. arpeggio:  nuty akordu w tle, dla ktorych zabraklo kanalu, graja na przemian z jego gornym glosem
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
        int8_t pool = -1, voice = -1;
        double natural = 1e9;          // kiedy wybrzmi sama
        int arpOf = -1; // gra na przemian z ta nuta na jej kanale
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
        const auto before = phrases;
        balance();
        placePhrases();
        for (size_t i = 0; i < notes.size(); i++) weighArpeggio(i);
        if (!arpParts.empty()) { // od nowa: ich nizsze glosy nie potrzebuja kanalow
            for (const auto& [i, need] : saved) notes[static_cast<size_t>(i)].need = need;
            for (SongNote& n : notes) n.pool = -1;
            saved.clear();
            phrases = before;
            placePhrases();
            arpeggiate();
        }
        letRing();
        assignVoices();
        balance();
        compareLoudness();
        for (size_t i = 0; i < notes.size(); i++) index[static_cast<size_t>(notes[i].channel * 128 + notes[i].key)].push_back(static_cast<int>(i));
    }

    // Nuty graja na przemian na jednym kanale: druga wchodzi do trwajacego arpeggia pierwszej.
    bool shareChannel(int before, int now) const {
        if (before < 0 || now < 0) return false;
        const SongNote &a = notes[static_cast<size_t>(before)], &b = notes[static_cast<size_t>(now)];
        return (a.arpOf >= 0 || b.arpOf >= 0) && (a.arpOf >= 0 ? a.arpOf : before) == (b.arpOf >= 0 ? b.arpOf : now) &&
               (std::abs(a.start - b.start) < 0.022 || a.need > b.start + CHORD);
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
        float bassBonus = 0.0f;
        bool bass = false;
        std::vector<Pool> pools; // fale, na ktorych moze grac
        std::vector<size_t> members; // miejsca w `notes`, od ktorych zaczynaja sie odcinki
        int section = 0;
    };

    ArrangeParams p;
    Slots slots;
    MidiState midi;
    std::array<std::vector<int>, 16> down;
    std::array<float, 2048> fades{}; // instrument i wysokosc co 8 klawiszy
    std::array<std::vector<int>, 2048> index;
    std::map<int, Part> parts;
    std::vector<Phrase> phrases;
    std::array<std::vector<uint8_t>, POOLS> busy;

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
            const Program& g = PROGRAM_TABLE[c.program];
            if (kind == 0x80 || d2 == 0 || c.drums || drums::isXgEffect(c) || !melodic(g) || drums::soundOf(c, key)) return;
            SongNote n;
            n.start = again >= 0 ? notes[static_cast<size_t>(again)].start : time;
            n.channel = ch;
            n.key = key;
            n.velocity = d2 & 127;
            n.program = &g;
            n.part = ch * 128 + static_cast<int>(loudness::indexOf(g));
            n.pitch = static_cast<float>(key) + c.pitchOffset();
            n.natural = n.start + fadeTime(g, key);
            const float db = loudness::midiDb(n.velocity, c, midi.masterVolume);
            n.level = db + loudness::importance(g);
            n.excess = loudness::triangleExcess(g, static_cast<float>(key), db);
            if (again >= 0) {
                notes[static_cast<size_t>(again)] = n;
            } else {
                again = static_cast<int>(notes.size());
                notes.push_back(n);
            }
            pressed.push_back(again);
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
        for (SongNote& n : notes) {
            if (n.pool < 0 || n.rings <= n.need) continue;
            auto& b = busy[static_cast<size_t>(n.pool)];
            for (size_t t = std::max(cell(n.start) + 1, cell(n.need)), last = cell(n.rings); t < last && t < b.size() && b[t] < slots[static_cast<size_t>(n.pool)]; t++) b[t]++, n.need = static_cast<double>(t + 1) * STEP;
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
            const bool placed = n.voice >= 0 || n.arpOf >= 0;
            const bool tri = placed ? n.voice == TRIANGLE : n.low && !n.top && n.pitch < p.bassKey;
            if (tri) time += t, excess += t * n.excess;
            else {
                const Wave wave = placed ? (n.voice == SAW ? Wave::Saw : Wave::Pulse) : n.program->wave == Wave::Saw ? Wave::Saw : Wave::Pulse;
                const float db = n.level - loudness::importance(*n.program) - loudness::MEASURED + loudness::decibels(loudness::REFERENCE) + loudness::gainDb(*n.program, wave, n.pitch, n.program->duty);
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

    // Poprawka do ponizszego rachunku, zmierzona w utworach: fale NES maja przy tych samych fonach mniej decybeli niz instrumenty
    // Sound Canvas VA. Rachunek i pomiar maja korelacje 0,81, a blad to 2 dB.
    static constexpr float THINNER = -2.0f;
    // Na szesciu kanalach miesci sie tylko czesc nut, wiec melodia jest cichsza niz w Sound Canvas VA. O tyle samo cichsza musi byc
    // perkusja, bo inaczej zagluszy utwor.
    void compareLoudness() {
        double wanted = 0.0, played = 0.0;
        for (const SongNote& n : notes) {
            const float midi = n.level - loudness::importance(*n.program) - loudness::MEASURED, target = loudness::at(PROGRAM_LOUDNESS[loudness::indexOf(*n.program)], n.pitch) + midi;
            const double t = length(n);
            wanted += t * std::pow(10.0, target / 10.0);
            const int voice = n.arpOf >= 0 ? notes[static_cast<size_t>(n.arpOf)].voice : n.voice;
            if (voice < 0) continue;
            const Wave wave = voice == TRIANGLE ? Wave::Triangle : voice == SAW ? Wave::Saw : Wave::Pulse;
            float level = loudness::at(loudness::curveOf(wave, n.program->duty), n.pitch);
            if (wave != Wave::Triangle) {
                const float full = -loudness::decibels(loudness::REFERENCE);
                level += std::min(midi + loudness::gainDb(*n.program, wave, n.pitch, n.program->duty) + gain, full);
            }
            played += (n.arpOf >= 0 ? 0.0 : t) * std::pow(10.0, level / 10.0);
        }
        if (wanted > 0.0 && played > 0.0) drumGain = std::clamp(static_cast<float>(10.0 * std::log10(played / wanted)) + THINNER, -12.0f, 0.0f);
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
                    return m.part == n.part && m.start >= start && apart > 0.5f && (m.level >= n.level + p.echo || n.pitch < p.echoKey) && apart < 24.5f && std::abs(std::remainder(apart, 12.0f)) < 0.5f;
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

    // Glos partii to jedna fraza na caly utwor: ma jedna waznosc i jedna fale. Pauzy dziela ja na odcinki.
    void makePhrases() {
        std::map<int, std::vector<int>> byPart;
        for (size_t i = 0; i < notes.size(); i++) byPart[notes[i].part].push_back(static_cast<int>(i));
        twins.resize(notes.size());
        std::ranges::iota(twins, 0);
        for (const auto& [part, list] : byPart) {
            std::map<int, Phrase> layers;
            double end = -1e9;
            int section = 0;
            for (const int i : list) {
                const SongNote& n = notes[static_cast<size_t>(i)];
                section += n.start > end + p.gap;
                end = std::max(end, n.need);
                Phrase& f = layers[n.layer];
                if (std::exchange(f.section, section) != section) f.members.push_back(f.notes.size());
                f.notes.push_back(i);
            }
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
        f.bassBonus = f.pitch < p.bassKey + 3.0f ? p.low * f.lowShare : 0.0f;
        const Program& g = *notes[static_cast<size_t>(f.notes.front())].program;
        const Part& part = parts[f.part];
        if (f.bass && g.wave == Wave::Triangle) f.bassBonus += p.native;
        f.priority = p.loud * f.level + p.top * f.topShare + f.bassBonus;
        const float leads = p.lead * static_cast<float>(part.top / part.time);
        if (f.layer == 0) f.priority += leads;
        else if (!f.bass) f.priority += 0.5f * leads - inner(f.layer); // drugi glos solowki przed akordami w tle
    }

    size_t cell(double t) const { return static_cast<size_t>(std::max(0.0, t) / STEP + 0.5); }

    bool free(const SongNote& n, Pool pool, double end) const {
        const auto& b = busy[static_cast<size_t>(pool)];
        for (size_t t = cell(n.start), last = std::max(t + 1, cell(end)); t < last && t < b.size(); t++)
            if (b[t] >= slots[static_cast<size_t>(pool)]) return false;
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

    // Czy inna partia gra juz te same dzwieki.
    bool isCopy(const Phrase& f) const {
        const auto same = std::ranges::count_if(f.notes, [&](int i) {
            const SongNote& n = notes[static_cast<size_t>(i)];
            const auto plays = [&](const SongNote& m) { return m.pool >= 0 && m.part != n.part && std::abs(m.pitch - n.pitch) < 0.5f; };
            for (size_t k = static_cast<size_t>(i); k-- > 0 && notes[k].start > n.start - 0.04;)
                if (plays(notes[k])) return true;
            for (size_t k = static_cast<size_t>(i) + 1; k < notes.size() && notes[k].start < n.start + 0.04; k++)
                if (plays(notes[k])) return true;
            return false;
        });
        return static_cast<double>(same) > 0.8 * static_cast<double>(f.notes.size());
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
        std::vector<bool> lateBass(phrases.size()), late(phrases.size());
        std::vector<size_t> placed;
        phraseOf.assign(notes.size(), -1);
        for (size_t i = 0; i < phrases.size(); i++)
            for (const int k : phrases[i].notes) phraseOf[static_cast<size_t>(k)] = static_cast<int>(i);
        std::vector<std::pair<float, size_t>> queue;
        for (size_t i = 0; i < phrases.size(); i++) queue.emplace_back(phrases[i].priority, i);
        const auto later = [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second > b.second; };
        std::ranges::make_heap(queue, later);
        while (!queue.empty()) {
            std::ranges::pop_heap(queue, later);
            const auto [priority, i] = queue.back();
            queue.pop_back();
            if (phrases[i].layer > 0 && arpParts.contains(phrases[i].part)) continue;
            const Phrase& f = phrases[i];
            if (!late[i] && isCopy(f)) {
                late[i] = true;
                queue.emplace_back(priority - p.copy, i);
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
            phrases[i].pools = poolsFor(f);
            place(f);
            placed.push_back(i);
        }
        if (p.fill > 0.0f)
            for (const size_t i : placed) fillFree(phrases[i]);
    }

    std::vector<Pool> poolsFor(const Phrase& f) const {
        const Program& g = *notes[static_cast<size_t>(f.notes.front())].program;
        float excess = 0.0f, tolerance = 0.0f;
        for (const int i : f.notes) excess += notes[static_cast<size_t>(i)].excess - gain, tolerance += loudness::triangleTolerance(g, notes[static_cast<size_t>(i)].pitch);
        excess = (excess - tolerance) / static_cast<float>(f.notes.size());
        const bool tri = excess < p.over;
        std::vector<Pool> list;
        // Linia basu to osobna linia albo lewa reka, a nie srodkowy glos akordu, pod ktorym bas akurat milczy.
        if (tri && (g.wave == Wave::Triangle || (f.bass && (f.layer == 0 || f.layer == BOTTOM) && parts.at(f.part).bassLine(f.layer, p.bassAll)))) list.push_back(Tri);
        if (g.wave == Wave::Saw && slots[Saw]) list.push_back(Saw);
        list.push_back(Pulse);
        if (g.wave != Wave::Saw && slots[Saw] && f.layer == 0) list.push_back(Saw);
        return list;
    }

    std::vector<double> monoEnds(const Phrase& f) const { // ten sam glos partii moze przejsc na nastepna nute
        std::vector<double> ends;
        for (size_t k = 0; k < f.notes.size(); k++) {
            const SongNote& n = notes[static_cast<size_t>(f.notes[k])];
            ends.push_back(n.need);
            for (size_t j = k + 1; j < f.notes.size(); j++)
                if (const double s = notes[static_cast<size_t>(f.notes[j])].start; s > n.start + 0.03) { ends[k] = std::min(ends[k], s); break; }
        }
        return ends;
    }

    void place(const Phrase& f) {
        const auto& pools = f.pools;
        std::vector<double> ends;
        for (const int i : f.notes) ends.push_back(notes[static_cast<size_t>(i)].need);
        const auto mono = monoEnds(f);
        for (const Pool pool : pools) {
            auto taken = tryAll(f.notes, ends, pool);
            if (taken.size() == f.notes.size()) return;
            for (const int i : taken) undo(i);
            taken = tryAll(f.notes, mono, pool);
            if (enough(f)) {
                closeGaps(f, pool);
                return;
            }
            for (const int i : taken) undo(i);
        }
        if (f.layer == 0 && p.move >= 0.5f)
            for (const Pool pool : pools)
                if (makeRoom(f, mono, pool)) return;
        placePart(f, mono, pools);
    }

    // W kazdym powtorzeniu moze zabraknac miejsca tylko dla niewielu nut.
    bool enough(const Phrase& f) const {
        bool all = true;
        eachPhrase(f, [&](const std::vector<int>& list) {
            const auto lost = std::ranges::count_if(list, [&](int i) { return notes[static_cast<size_t>(i)].pool < 0; });
            all &= lost <= static_cast<long long>(p.miss * static_cast<double>(list.size()));
        });
        return all;
    }

    // Glos partii nie miesci sie w calosci. Dostaje te fale, na ktorej zagra najwiecej, i tylko te.
    void placePart(const Phrase& f, const std::vector<double>& mono, const std::vector<Pool>& pools) {
        double most = 0.0;
        Pool best = pools.front();
        for (const Pool pool : pools) {
            placeOn(f, mono, pool);
            double time = 0.0;
            for (const int i : f.notes)
                if (plays(i)) time += length(notes[static_cast<size_t>(i)]), undo(i);
            if (time > most) most = time, best = pool;
        }
        placeOn(f, mono, best);
    }

    // Graja te kawalki, dla ktorych jest miejsce w kazdym powtorzeniu, a z samodzielnej linii takze dlugie odcinki, ktore
    // mieszcza sie tylko w niektorych.
    void placeOn(const Phrase& f, const std::vector<double>& mono, Pool pool) {
        addRuns(f, mono, pool, p.run, true);
        if (!f.layer) addRuns(f, mono, pool, p.stretch, false);
    }

    // Dodaje kawalki co najmniej tej dlugosci, `everywhere`: tylko takie, ktore mieszcza sie w kazdym powtorzeniu. To, co juz gra, zostaje.
    void addRuns(const Phrase& f, const std::vector<double>& mono, Pool pool, double run, bool everywhere) {
        std::vector<size_t> before;
        for (size_t k = 0; k < f.notes.size(); k++)
            if (plays(f.notes[k])) before.push_back(k);
        const auto count = [&] { return std::ranges::count_if(f.notes, [&](int i) { return plays(i); }); };
        const auto keepLong = [&] { eachPhrase(f, [&](const std::vector<int>& list) { keepRuns(list, run, pool); }); };
        tryAll(f.notes, mono, pool);
        if (!everywhere) keepLong();
        else
            for (std::ptrdiff_t last = -1; last != count();) {
                last = count();
                std::vector<bool> silent(notes.size()); // [blizniaczki]: gdzies zabraklo miejsca
                for (const int i : f.notes)
                    if (!plays(i)) silent[static_cast<size_t>(twins[static_cast<size_t>(i)])] = true;
                for (const int i : f.notes)
                    if (plays(i) && silent[static_cast<size_t>(twins[static_cast<size_t>(i)])]) undo(i);
                keepLong();
            }
        for (const size_t k : before)
            if (!plays(f.notes[k])) take(notes[static_cast<size_t>(f.notes[k])], pool, mono[k]);
    }

    // Wszystko ma juz swoje miejsce, a kanaly bywaja jeszcze wolne: cisza na nich nic nie daje. Glos gra dalej na tej samej fali.
    void fillFree(const Phrase& f) {
        const auto count = [&] { return std::ranges::count_if(f.notes, [&](int i) { return plays(i); }); };
        if (count() == std::ssize(f.notes)) return;
        const auto mono = monoEnds(f);
        if (const auto first = std::ranges::find_if(f.notes, [&](int i) { return plays(i); }); first != f.notes.end())
            return addRuns(f, mono, static_cast<Pool>(notes[static_cast<size_t>(*first)].pool), p.fill, true);
        std::ptrdiff_t most = 0;
        Pool best = f.pools.front();
        for (const Pool pool : f.pools) {
            addRuns(f, mono, pool, p.fill, true);
            if (const auto n = count(); n > most) most = n, best = pool;
            for (const int i : f.notes)
                if (plays(i)) undo(i);
        }
        if (most) addRuns(f, mono, best, p.fill, true);
    }
    bool plays(int i) const { return notes[static_cast<size_t>(i)].pool >= 0; }
    template <class Do> static void eachPhrase(const Phrase& f, Do&& act) {
        for (size_t m = 0; m < f.members.size(); m++) {
            const auto at = [&](size_t k) { return k < f.members.size() ? f.notes.begin() + static_cast<std::ptrdiff_t>(f.members[k]) : f.notes.end(); };
            act(std::vector<int>(at(m), at(m + 1)));
        }
    }

    // Fraza nie miesci sie nigdzie: te, ktore zajmuja jej fale, przechodza w calosci i bez skracania na inna, jesli moga.
    bool makeRoom(const Phrase& f, const std::vector<double>& ends, Pool pool) {
        struct Moved { std::vector<int> notes; Pool from; };
        std::vector<Moved> moved;
        const auto shift = [&](const std::vector<int>& list, Pool to) {
            for (const int i : list) {
                SongNote& n = notes[static_cast<size_t>(i)];
                const double end = n.need;
                giveBack(n);
                take(n, to, end);
            }
        };
        std::vector<int> tried;
        for (int round = 0; round < 8; round++) {
            std::map<int, int> blocking; // fraza -> ile nut blokuje
            for (size_t k = 0; k < f.notes.size(); k++) {
                const SongNote& n = notes[static_cast<size_t>(f.notes[k])];
                if (free(n, pool, ends[k])) continue;
                const auto look = [&](size_t j) {
                    const SongNote& o = notes[j];
                    if (o.pool == pool && o.need > n.start && phraseOf[j] >= 0) blocking[phraseOf[j]]++;
                };
                for (size_t j = static_cast<size_t>(f.notes[k]); j-- > 0 && notes[j].start > n.start - 8.0;) look(j);
                for (size_t j = static_cast<size_t>(f.notes[k]) + 1; j < notes.size() && notes[j].start < ends[k]; j++) look(j);
            }
            int best = -1;
            Pool to = pool;
            std::vector<int> list;
            for (const auto& [g, count] : blocking) {
                const Phrase& o = phrases[static_cast<size_t>(g)];
                if ((best >= 0 && count <= blocking[best]) || std::ranges::find(tried, g) != tried.end()) continue;
                std::vector<int> all;
                std::ranges::copy_if(o.notes, std::back_inserter(all), [&](int i) { return notes[static_cast<size_t>(i)].pool >= 0; });
                if (std::ranges::any_of(all, [&](int i) { return notes[static_cast<size_t>(i)].pool != pool; })) continue; // juz podzielona
                for (const Pool other : o.pools) {
                    if (other == pool || !fitsAll(all, other)) continue;
                    best = g, to = other, list = std::move(all);
                    break;
                }
            }
            if (best < 0) break;
            tried.push_back(best);
            shift(list, to);
            moved.push_back({std::move(list), pool});
            const auto taken = tryAll(f.notes, ends, pool);
            if (enough(f)) {
                closeGaps(f, pool);
                return true;
            }
            for (const int i : taken) undo(i);
        }
        for (const Moved& m : moved) shift(m.notes, m.from);
        return false;
    }

    bool fitsAll(const std::vector<int>& list, Pool pool) {
        size_t k = 0;
        std::vector<double> ends;
        for (const int i : list) ends.push_back(notes[static_cast<size_t>(i)].need);
        std::vector<std::pair<size_t, size_t>> added;
        auto& b = busy[static_cast<size_t>(pool)];
        for (; k < list.size(); k++) { // nuty frazy zajmuja kanal takze sobie nawzajem
            const SongNote& n = notes[static_cast<size_t>(list[k])];
            if (!free(n, pool, ends[k])) break;
            const size_t from = cell(n.start), to = std::min(b.size(), std::max(from + 1, cell(ends[k])));
            for (size_t t = from; t < to; t++) b[t]++;
            added.emplace_back(from, to);
        }
        for (const auto& [from, to] : added)
            for (size_t t = from; t < to; t++) b[t]--;
        return k == list.size();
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

    std::vector<int> phraseOf; // nuta -> fraza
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

    // Arpeggio brzmi jak inny instrument, wiec partia gra tak zawsze albo nigdy. Nadaje sie ta, ktora gra prawie same dluzsze
    // akordy i nie zawsze dostaje na nie kanaly.
    struct Chords { double all = 0.0, together = 0.0, chords = 0.0, missing = 0.0; };
    std::map<int, Chords> chordsOf;
    std::set<int> arpParts;
    void weighArpeggio(size_t i) { // po kolei dla kazdej nuty, ktora ma juz kanal albo go nie dostala
        const SongNote& n = notes[i];
        if (n.layer != 0 || p.arp < 2.0f) return;
        int voices = 1, silent = 0;
        float lowest = n.pitch;
        eachTogether(i, [&](size_t k) { voices++, silent += notes[k].pool < 0, lowest = std::min(lowest, notes[k].pitch); });
        Chords& c = chordsOf[n.part];
        const double time = length(n);
        c.all += time;
        if (voices >= 2 && lowest >= p.arpKey && n.need - n.start >= p.arpTime) {
            c.together += time;
            c.chords += voices >= static_cast<int>(p.arp) ? time : 0.0;
            if (n.pool >= 0 && n.pool != Tri && silent > 0) c.missing += time;
        }
        if (c.together > p.arpAlways * c.all && c.chords > p.arpChords * c.all && c.missing > p.arpShare * c.together) arpParts.insert(n.part);
        else arpParts.erase(n.part);
    }
    // Pozostale nuty tego samego akordu partii.
    template <class Do> void eachTogether(size_t i, Do&& act) const {
        const SongNote& n = notes[i];
        for (size_t k = i; k-- > 0 && notes[k].start >= n.start - CHORD;)
            if (notes[k].part == n.part) act(k);
        for (size_t k = i + 1; k < notes.size() && notes[k].start <= n.start + CHORD; k++)
            if (notes[k].part == n.part) act(k);
    }

    // Nizsze nuty akordu graja na przemian z jego gornym glosem. Gdy gorna nuta trwa dluzej, a pod nia zmienia sie akord,
    // arpeggio gra dalej z nowymi nutami.
    void arpeggiate() {
        for (const Phrase& f : phrases) {
            if (f.layer != 0 || !arpParts.contains(f.part)) continue;
            for (const int i : f.notes) {
                const SongNote& n = notes[static_cast<size_t>(i)];
                if (n.pool < 0) continue;
                std::vector<int> others;
                eachTogether(static_cast<size_t>(i), [&](size_t k) {
                    const SongNote& m = notes[k];
                    if (m.pool < 0 && m.arpOf < 0 && m.pitch >= p.arpKey && std::abs(m.pitch - n.pitch) < 24.5f) others.push_back(static_cast<int>(k));
                });
                others.resize(std::min(others.size(), static_cast<size_t>(p.arpSize) - 1));
                for (const int k : others) notes[static_cast<size_t>(k)].arpOf = i;
                for (size_t k = static_cast<size_t>(i) + 1; k < notes.size() && notes[k].start < n.need; k++) {
                    SongNote& m = notes[k];
                    if (m.part != n.part || m.start <= n.start + CHORD || m.pool >= 0 || m.arpOf >= 0 || m.pitch < p.arpKey || std::abs(m.pitch - n.pitch) > 24.5f ||
                        m.need > n.need + CHORD) continue;
                    const auto playing = std::ranges::count_if(others, [&](int o) { return notes[static_cast<size_t>(o)].need > m.start + CHORD; });
                    if (playing + 1 >= static_cast<int>(p.arpSize)) continue;
                    m.arpOf = i;
                    others.push_back(static_cast<int>(k));
                }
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
            for (int v = 0; v < slots[Pulse]; v++) {
                const Slot& s = pulse[static_cast<size_t>(v)];
                if (s.until > n.start + STEP || (n.pitch < 34.0f && v < 2 && best >= 2)) continue; // ponizej zasiegu 2A03
                if (best < 0 || (s.part == n.part) > (pulse[static_cast<size_t>(best)].part == n.part) ||
                    ((s.part == n.part) == (pulse[static_cast<size_t>(best)].part == n.part) && s.until < pulse[static_cast<size_t>(best)].until)) best = v;
            }
            if (best < 0) // zaokraglenia: oddaje ten, ktory konczy najwczesniej
                best = static_cast<int>(std::ranges::min_element(pulse.begin(), pulse.begin() + slots[Pulse], {}, &Slot::until) - pulse.begin());
            pulse[static_cast<size_t>(best)] = {n.need, n.part};
            n.voice = static_cast<int8_t>(PULSE1 + best);
        }
        for (SongNote& n : notes)
            if (n.arpOf >= 0) n.voice = notes[static_cast<size_t>(n.arpOf)].voice;
    }
};
