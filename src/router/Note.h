#pragma once
#include "../music/DrumMap.h"
#include "../music/Program.h"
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
    bool decided = false;  // router juz o niej rozstrzygnal
    int voice = -1;
    bool top = false, low = false; // najwyzsza i najnizsza z glosnych
    int layer = 0;         // ile nut akordu jest nad nia
    bool melody = false, inner = false; // jak `top` i `layer` > 0, ale z chwili, gdy nuta weszla: brzmienie nie zmienia sie w polowie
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
    float mix = 0.0f;      // dB, z proporcji calego utworu
    std::optional<bool> leads = {}; // czy jej partia prowadzi; nic, gdy pliku nie znamy
    float excess = 0.0f;   // o ile fonow za glosno zagralby te nute trojkat, ktory nie ma regulacji glosnosci
    float envelope = 0.0f; // dB
    float amplitude = 0.0f; // docelowa glosnosc na kanale NES, 0..1

    float age(double now) const { return static_cast<float>(now - start); }
};
