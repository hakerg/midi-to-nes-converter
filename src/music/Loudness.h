#pragma once
#include "LoudnessTable.h"
#include "ProgramTable.h"
#include <algorithm>
#include <cmath>

// Proporcje glosnosci miedzy instrumentami i wysokosciami takie jak w Sound Canvas VA, zmierzone w sonach.
namespace loudness {

inline float at(const LoudnessCurve& curve, float key) {
    const float x = std::clamp((key - 24.0f) / 12.0f, 0.0f, 7.0f);
    const auto i = std::min<size_t>(static_cast<size_t>(x), 6);
    return curve[i] + (curve[i + 1] - curve[i]) * (x - static_cast<float>(i));
}

inline size_t indexOf(const Program& p) { return static_cast<size_t>(&p - PROGRAM_TABLE.data()); }

// Glosnosc wzgledem przecietnego instrumentu; +10 = dwa razy wiecej sonow.
inline float phons(const Program& p, float key) { return at(PROGRAM_LOUDNESS[indexOf(p)], key) - 73.0f; }

inline const LoudnessCurve& curveOf(Wave wave, int duty) {
    return WAVE_LOUDNESS[wave == Wave::Triangle ? 4 : wave == Wave::Saw ? 3 : duty >= 6 ? 2 : duty >= 3 ? 1 : 0];
}

// Korekta dB, gdy instrument gra na fali `wave`.
inline float gainDb(const Program& p, Wave wave, float key) {
    const float own = at(PROGRAM_GAIN[indexOf(p)], key);
    if (wave == p.wave)
        return own;
    // Trojkat nie ma regulacji, wiec jego instrumenty nie maja tez korekty: na innej fali celem jest glosnosc z SCVA.
    const float target = p.wave == Wave::Triangle ? at(PROGRAM_LOUDNESS[indexOf(p)], key) : own + at(curveOf(p.wave, p.duty), key);
    return std::clamp(target - at(curveOf(wave, p.duty), key), -20.0f, 8.0f);
}

} // namespace loudness
