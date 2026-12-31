#pragma once
#include "../router/Router.h"
#include "NesChip.h"
#include <algorithm>
#include <cmath>

// Okresy timerow: rejestr przyjmuje tylko liczby calkowite, wiec wysoko kanal rzadko trafia dokladnie w dzwiek.
namespace timer {
inline constexpr double CENTS = 1731.23; // 1200 / ln 2

inline int longest(size_t voice) { return voice == PULSE1 || voice == PULSE2 || voice == TRIANGLE ? 0x7FF : 0xFFF; }

// Okres, jakiego wymaga ta wysokosc, z ulamkiem.
inline double exactPeriod(size_t voice, float pitch) {
    const double clock = NesChip::CPU_CLOCK / (voice == SAW ? 14.0 : voice == TRIANGLE ? 32.0 : 16.0);
    double p = clock / (440.0 * std::exp2((static_cast<double>(pitch) - 69.0) / 12.0)) - 1.0;
    while (p > longest(voice) + 0.5) // ponizej zasiegu rejestru: oktawa wyzej
        p = (p + 1.0) / 2.0 - 1.0;
    return std::max(0.0, p);
}

// Czy kanal zagra ten dzwiek odrobine za nisko.
inline bool isFlat(size_t voice, float pitch) {
    const double p = exactPeriod(voice, pitch);
    return static_cast<double>(std::lround(p)) > p;
}

// O ile krokow odstroic: tyle, ile miesci sie w `cents` od wlasciwej wysokosci. Wysoko, gdzie krok jest wiekszy, jeden, o ile
// lezy nie dalej niz COARSE; jeszcze wyzej zaden, bo slychac by bylo falsz.
inline constexpr double COARSE = 10.0; // centy
inline int detuneSteps(double period, float cents) {
    if (cents == 0.0f) return 0;
    const double side = cents > 0.0f ? -1.0 : 1.0, start = static_cast<double>(std::lround(period)), step = CENTS / (period + 1.0);
    const double room = side * (period - start); // kroki od najblizszego okresu do wlasciwej wysokosci
    const double steps = std::floor(room + std::abs(static_cast<double>(cents)) / step + 0.001);
    return static_cast<int>(side * (steps >= 1.0 ? steps : (1.0 - room) * step <= COARSE ? 1.0 : 0.0));
}
} // namespace timer
