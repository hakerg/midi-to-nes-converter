#pragma once
#include "../music/DrumMap.h"
#include "../music/Program.h"
#include "Plan.h"
#include <optional>
#include <vector>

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
    bool decided = false;  // plan juz o niej rozstrzygnal
    int voice = -1;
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
    float level = 0.0f;    // dB: velocity, volume, expression i typowa glosnosc instrumentu
    float excess = 0.0f;   // o ile fonow za glosno zagralby te nute trojkat, ktory nie ma regulacji glosnosci
    float envelope = 0.0f; // dB
    float amplitude = 0.0f; // docelowa glosnosc na kanale NES, 0..1

    float age(double now) const { return static_cast<float>(now - start); }
};
