#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

enum class Wave : uint8_t { None, Pulse, Triangle, Saw, Noise, Dpcm };

// Opis instrumentu GM w kategoriach tego, co potrafi NES: podstawowa fala oraz obwiednia
// zmierzona na soundfoncie (spadek dwuodcinkowy w dB, bo tak zanikaja struny i mlotkowe).
struct Program {
    Wave wave;
    uint8_t duty;      // 0..7 w skali VRC6: (duty+1)/16
    float gainDb;      // glosnosc wzgledem mediany instrumentow
    float attackMs;
    float decay1;      // dB/s az do kneeDb
    float kneeDb;      // <= 0
    float decay2;      // dB/s za kolanem, 0 = podtrzymanie
    float releaseRate; // dB/s po puszczeniu klawisza
    float brightness;  // srodek ciezkosci widma / f0

    bool sustains() const { return decay2 <= 0.0f && kneeDb > -9.0f; }

    // Poziom w dB wzgledem szczytu po `t` sekundach. Wysokie struny gasna szybciej.
    float envelopeDb(float t, int key) const {
        const float attack = attackMs * 0.001f;
        if (t < attack)
            return -9.0f * (1.0f - t / attack);
        t -= attack;
        if (decay1 <= 0.0f && decay2 <= 0.0f)
            return 0.0f;
        const float k = std::exp2f(static_cast<float>(key - 60) / 24.0f);
        const float first = -decay1 * k * t;
        if (first > kneeDb)
            return first;
        const float kneeTime = decay1 > 0.0f ? -kneeDb / (decay1 * k) : 0.0f;
        return kneeDb - decay2 * k * (t - kneeTime);
    }
};
