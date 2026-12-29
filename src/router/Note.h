#pragma once
#include "../music/Program.h"
#include <array>
#include <cmath>
#include <vector>

// Grajaca nuta MIDI. Istnieje takze wtedy, gdy zaden kanal NES jej nie gra, bo nadal
// swiadczy o roli swojej partii.
struct Note {
    int id = 0;
    int channel = 0;
    int key = 0;
    int velocity = 0;
    const Program* program = nullptr;
    double start = 0.0;
    double releaseTime = -1.0;
    double endsAt = 1e9;   // z podgladu: kiedy zostanie puszczona; 1e9 = jeszcze nie wiadomo
    double keyUpAt = 1e9;  // z podgladu: kiedy zostanie puszczony klawisz, takze gdy trzyma pedal
    bool keyDown = true;   // klawisz wcisniety
    bool sounding = true;  // klawisz albo pedal
    bool decided = false;  // router juz raz o niej rozstrzygnal
    int voice = -1;
    int duty = -1;         // wypelnienie inne niz instrumentu; -1 = instrumentu
    bool arpeggio = false; // dzieli kanal z inna nuta tego akordu
    bool ending = false;   // skonczy sie, zanim wybrzmi caly nadchodzacy akord

    // Aktualizowane co takt silnika
    float pitch = 0.0f;    // klawisz z pitch bendem i strojeniem
    float glide = 0.0f;    // portamento: ile poltonow brakuje jeszcze do `pitch`
    float detune = 0.0f;   // centy, obecnie
    float detuneTo = 0.0f; // centy, dokad plynnie zmierza
    float level = 0.0f;    // dB, waznosc: velocity, volume i expression wedlug GM oraz typowa glosnosc instrumentu
    float excess = 0.0f;   // o ile fonow za glosno zagralby te nute trojkat, ktory nie ma regulacji glosnosci
    float envelope = 0.0f; // dB
    float amplitude = 0.0f; // docelowa glosnosc na kanale NES, 0..1

    float age(double now) const { return static_cast<float>(now - start); }
};

// Co router wie o najblizszej przyszlosci.
struct Preview {
    std::vector<Note> chord; // wejda w ciagu kilkunastu ms: reszta tego samego akordu
    std::vector<Note> later; // wejda pozniej, ale przed `horizon`
    double horizon = 0.0;
};

namespace loudness {

// Krzywa GM: 40*log10(v/127)
inline float gm(int value) {
    static const auto table = [] {
        std::array<float, 128> t{};
        t[0] = -90.0f;
        for (int i = 1; i < 128; i++)
            t[static_cast<size_t>(i)] = 40.0f * std::log10(static_cast<float>(i) / 127.0f);
        return t;
    }();
    return table[static_cast<size_t>(value & 127)];
}

// Uproszczone krzywe jednakowej glosnosci dla tonow harmonicznych.
inline float keyWeight(float key) {
    if (key < 45.0f)
        return (key - 45.0f) * 0.35f;
    if (key > 90.0f)
        return (90.0f - key) * 0.35f;
    return 0.0f;
}

inline float sones(float db) { return std::exp2f(db / 10.0f); }

} // namespace loudness
