#pragma once
#include "../music/DrumMap.h"
#include "../music/Program.h"
#include <optional>
#include <vector>

// Szerokosci pulse w skali VRC6: (n + 1) / 16.
inline constexpr int NARROW = 1, QUARTER = 3, HALF = 7;
// 5/16 i 7/16 ma tylko VRC6. Maja wszystkie harmoniczne, ktorych brakuje w 1/4 i 1/2, i wedlug oceny AI brzmia lepiej.
inline constexpr int FULL_QUARTER = 4, FULL_HALF = 6;

// Co wiadomo o partii (kanal MIDI i instrument) z calego pliku: SongFacts.h.
struct PartFacts {
    float leads = 0.0f;                    // 0..1, przez jaka czesc czasu jest melodia
    float fits = 0.5f, innerFits = 0.5f;   // jaka czesc jej nut dostaje kanal; osobno dalsze nuty akordow
    bool bass = false;                     // gra nisko
    float underBass = 0.0f;                // przez jaka czesc czasu gra tez linia instrumentu basowego, razem z jej krotkimi przerwami
    int width = QUARTER;                   // szerokosc pulse
    bool saw = false;                      // gra na wolnej pile, choc to nie instrument pily; dalsze nuty akordow zostaja na pulse
};

// Grajaca nuta MIDI. Istnieje takze wtedy, gdy zaden kanal NES jej nie gra.
struct Note {
    int id = 0;
    int channel = 0;
    int key = 0;
    int velocity = 0;
    const Program* program = nullptr;
    double start = 0.0;
    double releaseTime = -1.0;
    bool keyDown = true;   // klawisz wcisniety
    bool sounding = true;  // klawisz albo pedal
    bool decided = false;  // router juz o niej rozstrzygnal
    int voice = -1;
    bool top = false, low = false; // melodia i najnizsza z glosnych
    int layer = 0;         // ile nut akordu jest nad nia
    std::optional<PartFacts> part = {}; // nic, gdy pliku nie znamy
    int width = QUARTER;   // szerokosc pulse; ustala sie z wejsciem na kanal i trwa do konca nuty
    int shift = 0;         // o ile poltonow wyzej gra niz w MIDI
    std::optional<DrumSound> effect; // ptaki albo telefon: wysokosc i obwiednia z efektu

    // Aktualizowane co takt silnika
    float pitch = 0.0f;    // klawisz z pitch bendem i strojeniem
    float vibrato = 0.0f;  // glebokosc w poltonach
    float glide = 0.0f;    // portamento: ile poltonow brakuje jeszcze do `pitch`
    float detune = 0.0f;   // centy, obecnie
    float detuneTo = 0.0f; // centy, dokad plynnie zmierza
    int detuneSide = 0;    // 0 = stroi, 1 = wyzej, -1 = nizej
    float steady = 0.0f;   // `pitch` bez vibrato
    float level = 0.0f;    // dB, waznosc: velocity, volume i expression wedlug GM oraz typowa glosnosc instrumentu
    float excess = 0.0f;   // o ile fonow za glosno zagralby te nute trojkat, ktory nie ma regulacji glosnosci
    float envelope = 0.0f; // dB
    float amplitude = 0.0f; // docelowa glosnosc na kanale NES, 0..1

    float age(double now) const { return static_cast<float>(now - start); }
};
