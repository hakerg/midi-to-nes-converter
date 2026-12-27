#pragma once
#include <cmath>
#include <numbers>

// Filtr gornoprzepustowy 1 Hz (hpf01 z NitroNES). Mikser NES nie schodzi ponizej zera, wiec bez niego
// wyjscie ma skladowa stala, ktora zjada zapas glosnosci i trzaska przy starcie i zatrzymaniu.
class DcBlocker {
public:
    void init(double rate) {
        const double rc = 1.0 / (2.0 * std::numbers::pi * CUTOFF_HZ);
        alpha = rc / (rc + 1.0 / rate);
    }

    void reset() { previousIn = previousOut = 0.0; }

    void process(float* samples, int frames) {
        for (int i = 0; i < frames; i++) {
            const double in = samples[i];
            previousOut = alpha * (previousOut + in - previousIn);
            previousIn = in;
            samples[i] = static_cast<float>(previousOut);
        }
        if (std::abs(previousOut) < 1e-9) // cisza: bez liczb zdenormalizowanych, ktore spowalniaja procesor
            previousOut = 0.0;
    }

private:
    static constexpr double CUTOFF_HZ = 1.0;

    double alpha = 1.0;
    double previousIn = 0.0, previousOut = 0.0;
};
