#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

enum class Wave : uint8_t { None, Pulse, Triangle, Saw, Noise, Dpcm };

// Opis instrumentu GM w kategoriach tego, co potrafi NES: podstawowa fala oraz obwiednia
// zmierzona w Sound Canvas VA (spadek dwuodcinkowy w dB, bo tak zanikaja struny i mlotkowe).
struct Program {
    Wave wave;
    uint8_t duty;      // 0..7 w skali VRC6: (duty+1)/16
    float attackMs;    // do polowy amplitudy
    float decay1;      // dB/s az do kneeDb
    float kneeDb;      // <= 0
    float decay2;      // dB/s za kolanem, 0 = podtrzymanie
    float releaseRate; // dB/s po puszczeniu klawisza

    bool sustains() const { return decay2 <= 8.0f && kneeDb > -9.0f; } // syntezatory opadaja o kilka dB, fortepian o kilkadziesiat

    static float attackTime(float ms) { return ms * 0.002f; } // s, do pelnej glosnosci
    // Narastanie amplitudy 0..1 po `t` sekundach.
    static float attack(float t, float ms) { return ms <= 0.0f ? 1.0f : std::min(1.0f, t / attackTime(ms)); }

    // Spadek w dB po `t` sekundach od ataku. Wysokie struny gasna szybciej.
    float envelopeDb(float t, int key) const {
        t = std::max(0.0f, t - attackTime(attackMs));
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
