#pragma once
#include "../midi/MidiState.h"
#include "LoudnessTable.h"
#include "ProgramTable.h"
#include <algorithm>
#include <array>
#include <cmath>

// Proporcje glosnosci miedzy instrumentami i wysokosciami takie jak w Sound Canvas VA, zmierzone w sonach.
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

inline float at(const LoudnessCurve& curve, float key) {
    const float x = std::clamp((key - 24.0f) / 12.0f, 0.0f, 7.0f);
    const auto i = std::min<size_t>(static_cast<size_t>(x), 6);
    return curve[i] + (curve[i + 1] - curve[i]) * (x - static_cast<float>(i));
}

inline size_t indexOf(const Program& p) { return static_cast<size_t>(&p - PROGRAM_TABLE.data()); }

// Ile instrument dodaje do waznosci partii, dB. Celowo nie zalezy od granej nuty: linia, ktora idzie w dol, nie moze
// przez to tracic kanalu.
inline float importance(const Program& p) { return PROGRAM_IMPORTANCE[indexOf(p)]; }

inline const LoudnessCurve& curveOf(Wave wave, int duty) {
    return WAVE_LOUDNESS[wave == Wave::Triangle ? 4 : wave == Wave::Saw ? 3 : duty >= 6 ? 2 : duty >= 3 ? 1 : 0];
}

inline float decibels(float x) { return 20.0f * std::log10(x); }

// Glosnosc wedlug MIDI, dB: 0 = wszystko na 127. Velocity, volume i expression dzialaja jak w Sound Canvas VA.
inline float midiDb(int velocity, const MidiChannel& c, float masterVolume) {
    return gm(velocity) + gm(c.volume) + gm(c.expression) + (masterVolume < 1.0f ? gm(static_cast<int>(masterVolume * 127.0f)) : 0.0f);
}
inline constexpr float MEASURED = -8.3f; // midiDb przy velocity i volume 100: wtedy powstaly pomiary
inline constexpr float REFERENCE = 0.62f; // amplituda pulse, przy ktorej je zrobiono

// O ile dB glosniej niz w Sound Canvas VA: fortepiany, dzwonki, pizzicato, harfa i instrumenty ludowe szybko gasna i gina
// pod tymi, ktore trwaja. Wybrane ocena AI; dla pozostalych grup nic sie nie potwierdzilo. Waznosci partii to nie zmienia.
inline float louder(const Program& p) {
    const size_t i = indexOf(p);
    return i < 16 || i == 45 || i == 46 || (i >= 104 && i < 112) ? 2.0f : 0.0f;
}

// Korekta dB, gdy instrument gra na fali `wave`, a na pulse z wypelnieniem `duty`.
// `shift`: o ile poltonow wyzej, niz zapisano, zabrzmi; glosnosc zostaje jak dla `key`.
inline float gainDb(const Program& p, Wave wave, float key, int duty, float shift = 0.0f) {
    const float own = at(PROGRAM_GAIN[indexOf(p)], key), more = louder(p);
    if (shift == 0.0f && wave == p.wave && (wave != Wave::Pulse || duty == p.duty))
        return own + more;
    // Trojkat nie ma regulacji, wiec jego instrumenty nie maja tez korekty: na innej fali celem jest glosnosc z SCVA.
    const float target = p.wave == Wave::Triangle ? at(PROGRAM_LOUDNESS[indexOf(p)], key) : own + at(curveOf(p.wave, p.duty), key);
    return std::clamp(target - at(curveOf(wave, duty), key + shift), -20.0f, 8.0f) + more;
}

// Trojkat nie ma parzystych harmonicznych, a w Sound Canvas VA druga harmoniczna basow GM (32-39, takze kontrabas, tuba i Bass & Lead)
// jest dla ucha glosniejsza od podstawowej o 1-14 dB. Dlatego graja o oktawe wyzej, na kazdym kanale, zeby linia nie skakala. Poltony.
inline float bassShift(const Program& p) {
    const size_t i = indexOf(p);
    return (i >= 32 && i <= 39) || i == 43 || i == 58 || i == 87 ? 12.0f : 0.0f;
}

// O ile fonow trojkat zagra glosniej, niz nuta ma brzmiec: zawsze gra na pelnej glosnosci. `midiDb`: 0 = wszystko na 127.
inline float triangleExcess(const Program& p, float key, float midiDb) {
    return at(WAVE_LOUDNESS[4], key + bassShift(p)) - at(PROGRAM_LOUDNESS[indexOf(p)], key) - (midiDb - MEASURED);
}

// Ile z tego jeszcze nie razi. Bas na trojkacie to zwykle brzmienie NES i nawet za glosny jest lepszy niz na pile.
inline float triangleTolerance(const Program& p, float key) { return p.wave == Wave::Triangle && key < 55.0f ? 14.0f : 6.0f; }

} // namespace loudness
