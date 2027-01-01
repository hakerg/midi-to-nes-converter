#pragma once
#include <cmath>
#include <numbers>
#include <vector>

// Jeden filtr: 8 dB ciszej przy 6 kHz, 4 dB przy 3 i 11 kHz. Pulse i pila maja tam o 5-7 dB wiecej niz te same utwory na Sound Canvas VA.
// Wybrany ocena AI, ale nie do konca: glebszy dolek ma coraz wyzsza srednia, a traci u sedziego, ktory slyszy pelne pasmo.
inline void equalize(std::vector<float>& sound, double rate) {
    constexpr double HZ = 6000.0, DECIBELS = -8.0, Q = 0.7;
    if (HZ >= rate / 2) return;
    const double w = 2.0 * std::numbers::pi * HZ / rate, gain = std::pow(10.0, DECIBELS / 40.0), alpha = std::sin(w) / (2.0 * Q);
    const double a0 = 1.0 + alpha / gain, a1 = -2.0 * std::cos(w) / a0, a2 = (1.0 - alpha / gain) / a0, b0 = (1.0 + alpha * gain) / a0, b2 = (1.0 - alpha * gain) / a0;
    double s1 = 0.0, s2 = 0.0;
    for (float& x : sound) {
        const double in = x, out = b0 * in + s1;
        s1 = a1 * (in - out) + s2, s2 = b2 * in - a2 * out;
        x = static_cast<float>(out);
    }
}
