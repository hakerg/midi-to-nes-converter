#pragma once
#include "../chip/NesChip.h"
#include "../music/Loudness.h"
#include "Note.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <span>
#include <vector>

enum VoiceId { PULSE1, PULSE2, VRC_PULSE1, VRC_PULSE2, SAW, TRIANGLE, MELODIC_VOICES };

// ============================================================================
// Rozdziela nuty na szesc kanalow melodycznych NES w chwili, gdy wchodza.
// ----------------------------------------------------------------------------
// Zna tylko nuty MIDI, ktore graja teraz i graly przed chwila, wiec ten sam fragment gra za kazdym razem tak samo.
//   1. waznosc: glosnosc, do tego premia dla najwyzszej z glosnych nut (melodia) i dla basu, a strata dla nizszych nut akordu.
//               Brzmiaca nuta z czasem traci na waznosci
//   2. fala:    instrumenty basowe na trojkat, a gdy ich nie ma, najnizsza nuta; instrumenty pily na pile; reszta, takze ta,
//               ktorej tam nie starczylo miejsca, na pulse. Kanaly pulse brzmia jednakowo, wiec sa wspolne
//   3. miejsce: wolny kanal, a gdy go nie ma, ten z najmniej wazna nuta. Melodie przerywa tylko jej nastepna nuta
// ============================================================================
class Router {
public:
    bool vrc6 = true; // false = tylko kanaly samego NES: dwa pulse i trojkat
    int heard = 0, placed = 0; // ile nut bylo i ile dostalo kanal

    void reset() {
        struck.fill(LONG_AGO), deep.fill(LONG_AGO);
        lastBass = LONG_AGO;
        heard = placed = 0;
    }

    void route(std::vector<Note>& notes, double now) {
        std::vector<Note*> fresh;
        for (Note& n : notes)
            if (!n.decided) fresh.push_back(&n);
        if (fresh.empty()) return;
        listen(notes, now);
        std::ranges::stable_sort(fresh, std::greater{}, [now](const Note* n) { return worth(*n, now); });
        for (Note* n : fresh) {
            n->decided = true;
            heard++;
            const bool found = (playsTriangle(*n) && place(*n, notes, std::array{TRIANGLE}, now)) ||
                               (n->program->wave == Wave::Saw && vrc6 && place(*n, notes, std::array{SAW}, now)) ||
                               place(*n, notes, pulses(*n), now);
            placed += found;
        }
    }

private:
    static constexpr float TOP = 40.0f, BASS = 15.0f;       // dB
    static constexpr float SECOND = 30.0f, FURTHER = 10.0f; // dB; druga nuta akordu i kazda nastepna
    static constexpr float FADE = 120.0f;                   // dB na sekunde
    static constexpr float LOUD = 13.0f;                    // dB; cichsze od najglosniejszej o wiecej nie sa ani melodia, ani basem
    static constexpr double CHORD = 0.021, ONSET = 0.03;    // s
    static constexpr float TRIANGLE_TOP = 60.0f;            // dotad siega bas bez instrumentu basowego
    static constexpr float TRIANGLE_EXCESS = 19.0f;         // fony, o ktore trojkat moze zagrac za glosno
    static constexpr double MEMORY = 4.0;                   // s; tyle bas moze milczec, zanim zastapi go cos innego
    static constexpr int HAND = 12;                         // poltony; dzwieki wyzsze od najnizszego o wiecej to juz nie bas
    static constexpr double LONG_AGO = -1e9;

    std::array<double, 128> struck{}; // kiedy ostatnio brzmial dzwiek o tej wysokosci
    double lastBass = LONG_AGO;       // a kiedy instrument basowy
    std::array<double, 16> deep{};    // a kiedy kanal MIDI zszedl ponizej zasiegu pulse 2A03

    static bool isBass(const Note& n) { return n.program->wave == Wave::Triangle; }
    static float sounds(const Note& n) { return n.pitch + loudness::bassShift(*n.program); }
    static float lowest(int voice) {
        const bool wide = voice == VRC_PULSE1 || voice == VRC_PULSE2 || voice == SAW; // 12 bitow okresu
        return NesChip::lowestPitch(voice == TRIANGLE ? 32 : voice == SAW ? 14 : 16, wide ? 0xFFF : 0x7FF);
    }

    // Role ustala poczatek nuty: do 21 ms moze jeszcze dojsc reszta akordu.
    void listen(std::vector<Note>& notes, double now) {
        float loudest = -1e9f, high = -1e9f, low = 1e9f;
        for (const Note& n : notes)
            if (n.sounding) loudest = std::max(loudest, n.level + n.envelope);
        for (const Note& n : notes) {
            if (!n.sounding) continue;
            struck[static_cast<size_t>(std::clamp(std::lround(n.pitch), 0l, 127l))] = now;
            if (isBass(n)) lastBass = now;
            if (sounds(n) < lowest(PULSE1)) deep[static_cast<size_t>(n.channel)] = now;
            if (n.level + n.envelope > loudest - LOUD) high = std::max(high, n.pitch), low = std::min(low, n.pitch);
        }
        for (Note& n : notes) {
            if (!n.sounding || (n.decided && now - n.start > CHORD)) continue;
            const bool loud = n.level > loudest - LOUD;
            n.top = loud && n.pitch >= high - 0.5f;
            n.low = loud && n.pitch <= low + 0.5f && !n.top;
            n.layer = static_cast<int>(std::ranges::count_if(notes, [&n](const Note& o) {
                return &o != &n && o.sounding && o.channel == n.channel && std::abs(o.start - n.start) <= CHORD && (o.pitch > n.pitch || (o.pitch == n.pitch && o.id < n.id));
            }));
        }
        const auto deepest = std::ranges::find_if(struck, [now](double t) { return now - t <= MEMORY; }) - struck.begin();
        bassTop = now - lastBass <= MEMORY ? -1.0f : std::min(TRIANGLE_TOP, static_cast<float>(deepest + HAND));
    }
    float bassTop = -1.0f; // dotad najnizsza nuta gra na trojkacie

    static float worth(const Note& n, double now) {
        if (!n.sounding) return -1000.0f + n.envelope;
        const double age = now - n.start;
        return n.level + (n.top ? TOP : 0.0f) + (isBass(n) || n.low ? BASS : 0.0f) - (n.layer ? SECOND + FURTHER * static_cast<float>(n.layer - 1) : 0.0f) -
               (age > 0.05 ? FADE * static_cast<float>(age) : 0.0f);
    }

    bool playsTriangle(const Note& n) const { return (isBass(n) || (n.low && n.pitch <= bassTop)) && n.excess < TRIANGLE_EXCESS; }

    // Niskie dzwieki najpierw na VRC6, ktore siega oktawe nizej i ma dokladniejszy strojnik.
    std::span<const VoiceId> pulses(const Note& n) const {
        static constexpr std::array HIGH{PULSE1, PULSE2, VRC_PULSE1, VRC_PULSE2}, LOW{VRC_PULSE1, VRC_PULSE2, PULSE1, PULSE2};
        if (!vrc6) return std::span(HIGH).first(2);
        return sounds(n) < 57.0f ? LOW : HIGH;
    }

    bool place(Note& n, std::vector<Note>& notes, std::span<const VoiceId> channels, double now) const {
        Note* least = nullptr;
        for (const VoiceId v : channels) {
            const auto holder = std::ranges::find(notes, static_cast<int>(v), &Note::voice);
            if (holder == notes.end()) return put(n, v, now);
            const bool melody = holder->sounding && holder->top && now - holder->start > ONSET && !(n.top && holder->channel == n.channel);
            if (!melody && (!least || worth(*holder, now) < worth(*least, now))) least = &*holder;
        }
        if (!least || worth(*least, now) >= worth(n, now)) return false;
        const int voice = least->voice;
        least->voice = -1;
        return put(n, voice, now);
    }

    // Pulse 2A03 siega tylko 55 Hz. Glos, ktory schodzi nizej, gra o oktawe wyzej razem z sasiednimi nutami, zeby nie skakal.
    bool put(Note& n, int voice, double now) const {
        const bool follows = voice <= PULSE2 && now - deep[static_cast<size_t>(n.channel)] <= MEMORY;
        n.voice = voice;
        n.shift = static_cast<int>(loudness::bassShift(*n.program)) + (sounds(n) < lowest(voice) + (follows ? 12.0f : 0.0f) ? 12 : 0);
        return true;
    }
};
