#pragma once
#include "../chip/NesChip.h"
#include "../music/Loudness.h"
#include "Note.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <span>
#include <vector>

enum VoiceId { PULSE1, PULSE2, VRC_PULSE1, VRC_PULSE2, SAW, TRIANGLE, MELODIC_VOICES };

// ============================================================================
// Przepisuje stan MIDI na stan NES za kazdym razem, gdy wchodzi nuta.
// ----------------------------------------------------------------------------
// Stan MIDI to nuty, ktore brzmia teraz: instrument, wysokosc, glosnosc i czas od uderzenia. Numer kanalu MIDI ani to,
// co gralo wczesniej, nic nie znaczy, wiec ten sam stan daje zawsze to samo.
//   1. opis:      ktora nuta jest melodia, ktora najnizsza, ktora to z kolei nuta akordu, czy gra instrument basowy
//   2. fala:      trojkat dla basu, pila dla instrumentow pily i partii, ktore ja dostaly (SongFacts), pulse dla reszty; trojkat i pila naleza do najglosniejszego
//                 z chetnych. Nuta trzyma swoja fale do konca
//   3. waznosc:   od najwazniejszej kazda dostaje miejsce na swojej fali, a gdy go nie ma, na pulse, a gdy i tam nie ma, milczy
//   4. przejscie: kto juz gra, zostaje na swoim kanale, a nowi zajmuja wolne. Nuta, ktora zamilkla, nie wraca w polowie
// ============================================================================
class Router {
public:
    bool vrc6 = true; // false = tylko kanaly samego NES: dwa pulse i trojkat

    // Instrument basowy, ktory w tym utworze gra wysoko, nie jest basem.
    static bool isBass(const Note& n) { return (n.program->wave == Wave::Triangle || loudness::bassShift(*n.program) > 0.0f) && (!n.part || n.part->bass); }

    void route(std::vector<Note>& notes, double now) {
        if (std::ranges::all_of(notes, &Note::decided)) return;
        describe(notes);
        struct Wish { Note* note; Wave wave; float worth; };
        std::vector<Wish> wishes;
        for (Note& n : notes)
            if (!n.decided || n.voice >= 0) wishes.push_back({&n, n.voice >= 0 ? waveOf(n.voice) : wave(n, notes), worth(n, now)});
        std::ranges::stable_sort(wishes, std::greater{}, &Wish::worth);

        std::array<int, 3> room{vrc6 ? 4 : 2, vrc6 ? 1 : 0, 1}; // pulse, pila, trojkat
        const auto take = [&room](Wave w) { int& left = room[w == Wave::Saw ? 1 : w == Wave::Triangle ? 2 : 0]; return left > 0 && left--; };
        std::array<Note*, MELODIC_VOICES> on{};
        std::vector<Wish> entering;
        for (Wish& w : wishes) {
            if (w.note->voice >= 0) {
                if (take(w.wave)) on[static_cast<size_t>(w.note->voice)] = w.note;
                else w.note->voice = -1;
            } else {
                if (!staysSilent(*w.note) && ((w.wave != Wave::Pulse && take(w.wave)) || (mayPulse(*w.note, notes) && take(w.wave = Wave::Pulse)))) entering.push_back(w);
            }
            w.note->decided = true;
        }
        for (const Wish& w : entering) enter(*w.note, w.wave, on);
    }

private:
    static constexpr float TOP = 40.0f, BASS = 15.0f;       // dB
    static constexpr float SECOND = 45.0f, FURTHER = 10.0f; // dB; druga nuta akordu i kazda nastepna
    static constexpr float FADE = 120.0f;                   // dB na sekunde
    static constexpr float LEADS = 20.0f;                   // dB; partia, ktora prowadzi przez caly utwor
    static constexpr float FITS = 80.0f, INNER_FITS = 40.0f; // dB miedzy partia, ktora miesci sie cala, a ta, ktora wcale
    static constexpr float LOUD = 13.0f;                    // dB; nuta cichsza od najglosniejszej o wiecej nie jest basem
    static constexpr float BASS_TOP = 50.0f;                // dotad siega bas bez instrumentu basowego
    static constexpr float DEEP = 57.0f;                    // ponizej lepszy jest pulse VRC6: siega oktawe nizej i ma dokladniejszy strojnik
    static constexpr double CHORD = 0.021;                  // s

    bool bassPlays = false;

    static float shiftOf(const Note& n) { return isBass(n) ? loudness::bassShift(*n.program) : 0.0f; }

    // Melodia lezy zwykle w srodku skali, a nie najwyzej. Granica jest rozmyta: im dalej od C5-C6, tym mniej nuta sie na nia nadaje. dB
    static float range(const Note& n) { return isBass(n) ? 0.0f : -0.7f * std::max(0.0f, 72.0f - n.pitch) - 1.5f * std::max(0.0f, n.pitch - 84.0f); }
    static float suits(const Note& n) { return range(n) + (n.part ? LEADS * n.part->leads : 0.0f); }
    static float fits(const Note& n) { return !n.part ? 0.0f : n.layer ? INNER_FITS * (n.part->innerFits - 0.5f) : FITS * (n.part->fits - 0.5f); }
    // Partia tla, ktora prawie wcale sie nie miesci, gralaby pojedyncze nuty w przypadkowych miejscach.
    static bool staysSilent(const Note& n) { return n.part && n.part->fits < 1.0f / 3.0f && n.part->leads < 0.03f && !n.top; }
    static bool isGuitar(const Note& n) { return loudness::indexOf(*n.program) / 8 == 3; } // riff w pauzach basu zmienialby fale
    static float sounds(const Note& n) { return n.pitch + shiftOf(n); }
    static Wave waveOf(int voice) { return voice == TRIANGLE ? Wave::Triangle : voice == SAW ? Wave::Saw : Wave::Pulse; }
    static float lowest(int voice) {
        const bool wide = voice == VRC_PULSE1 || voice == VRC_PULSE2 || voice == SAW; // 12 bitow okresu
        return NesChip::lowestPitch(voice == TRIANGLE ? 32 : voice == SAW ? 14 : 16, wide ? 0xFFF : 0x7FF);
    }

    void describe(std::vector<Note>& notes) {
        auto sounding = notes | std::views::filter(&Note::sounding);
        float loudest = -1e9f, low = 1e9f;
        bassPlays = false;
        for (const Note& n : sounding) loudest = std::max(loudest, n.level + n.envelope), bassPlays |= isBass(n);
        for (const Note& n : sounding)
            if (n.level + n.envelope > loudest - LOUD) low = std::min(low, n.pitch);
        for (Note& n : sounding) {
            n.top = false;
            n.low = n.level > loudest - LOUD && n.pitch <= low + 0.5f;
            n.layer = static_cast<int>(std::ranges::count_if(sounding, [&n](const Note& o) {
                return &o != &n && o.program == n.program && std::abs(o.start - n.start) <= CHORD && (o.pitch > n.pitch || (o.pitch == n.pitch && o.id < n.id));
            }));
        }
        Note* melody = nullptr; // najglosniejsza z tych, ktore leza tam, gdzie melodia; z akordu tylko najwyzsza nuta
        const auto sings = [](const Note& n) { return n.level + 0.5f * n.envelope + suits(n); };
        for (Note& n : sounding)
            if (!isBass(n) && !n.layer && (!melody || sings(n) > sings(*melody))) melody = &n;
        if (melody) melody->top = true;
    }

    Wave wave(const Note& n, const std::vector<Note>& notes) const {
        const Wave own = wants(n);
        const bool taken = own != Wave::Pulse && std::ranges::any_of(notes, [&](const Note& o) { return o.sounding && o.level > n.level + 0.1f && wants(o) == own; });
        return taken ? Wave::Pulse : own;
    }
    Wave wants(const Note& n) const {
        if (onSaw(n) && vrc6) return Wave::Saw;
        const bool saw = n.program->wave == Wave::Saw && vrc6; // niska partia pily tez zostaje na pile, gdy bas milknie: inaczej ma dziury
        if (isBass(n) || (!saw && !isGuitar(n) && !hasBass(n) && isLow(n))) return Wave::Triangle;
        return saw ? Wave::Saw : Wave::Pulse;
    }
    // Riff ma jedna fale: gdy zwykle towarzyszy mu bas, nie bierze trojkata w przerwach miedzy nutami basu, a gdy sam jest basem,
    // nie oddaje pulse nut, ktore wychodza ponad granice.
    bool hasBass(const Note& n) const { return bassPlays || (n.part && n.part->underBass >= 0.5f); }
    static bool isLow(const Note& n) { return n.pitch <= BASS_TOP || (n.part && n.part->bass && n.low); }

    static bool onSaw(const Note& n) { return n.part && n.part->saw && !n.layer; }

    // Partia, ktora dostala pile, ma ja przez caly utwor. Bas tez gra jedna fala: poki brzmi inna nuta tego instrumentu, na przyklad
    // przed jego echem, nie przechodzi na pulse.
    static bool mayPulse(const Note& n, const std::vector<Note>& notes) {
        if (onSaw(n)) return false;
        return !isBass(n) || std::ranges::none_of(notes, [&n](const Note& o) { return &o != &n && o.sounding && o.program == n.program; });
    }

    // Brzmiaca nuta z czasem ustepuje nowym, ale nie wtedy, gdy jest melodia.
    static float worth(const Note& n, double now) {
        if (!n.sounding) return -1e6f + n.envelope;
        return n.level + suits(n) + fits(n) + (n.top ? TOP : 0.0f) + (isBass(n) || n.low ? BASS : 0.0f) - (n.layer ? SECOND + FURTHER * static_cast<float>(n.layer - 1) : 0.0f) -
               (n.top ? 0.0f : FADE * std::max(0.0f, static_cast<float>(now - n.start) - 0.05f));
    }

    // Bez pliku zostaje szerokosc, z ktora mierzono glosnosc instrumentu.
    static int widthOf(const Note& n) { return n.effect ? QUARTER : !n.part ? n.program->duty : n.part->width; }

    // Czego nie zagra pulse 2A03: za niska nuta albo szerokosc, ktorej nie ma.
    bool needs(const Note& n) const { return vrc6 && (sounds(n) < lowest(PULSE1) || n.width == FULL_QUARTER || n.width == FULL_HALF); }

    // Kanaly pulse roznia sie zasiegiem i szerokosciami.
    void enter(Note& n, Wave wave, std::array<Note*, MELODIC_VOICES>& on) const {
        static constexpr std::array HIGH{PULSE1, PULSE2, VRC_PULSE1, VRC_PULSE2}, LOW{VRC_PULSE1, VRC_PULSE2, PULSE1, PULSE2};
        const auto at = [&on](int v) -> Note*& { return on[static_cast<size_t>(v)]; };
        int voice = wave == Wave::Triangle ? TRIANGLE : SAW;
        if (wave == Wave::Pulse) {
            const bool deep = vrc6 && sounds(n) < DEEP;
            n.width = widthOf(n);
            voice = *std::ranges::find_if(deep || needs(n) ? LOW : HIGH, [&at](int v) { return !at(v); });
            if (voice <= PULSE2 && needs(n)) // nuta, ktorej uklad jest obojetny, ustepuje na VRC6 tej, ktorej 2A03 nie zagra
                for (const int v : {VRC_PULSE1, VRC_PULSE2})
                    if (!needs(*at(v))) {
                        at(voice) = at(v), at(v)->voice = voice, voice = v;
                        break;
                    }
        }
        at(voice) = &n;
        n.voice = voice;
        n.shift = static_cast<int>(shiftOf(n)) + (sounds(n) < lowest(voice) ? 12 : 0);
    }
};
