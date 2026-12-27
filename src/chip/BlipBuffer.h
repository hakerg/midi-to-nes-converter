#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

// Synteza skokow o ograniczonym pasmie (z AudioStream w NitroNES; filtry RC pominiete).
// Kazda zmiana poziomu dodaje przesuniety ulamkowo impuls sinc; wyjscie to suma biegnaca.
class BlipBuffer {
public:
    static constexpr int KERNEL_SIZE = 16;
    static constexpr int PHASES = 128;

    void prepare(int maxFrames) { accum.assign(static_cast<size_t>(maxFrames) + 2 * (KERNEL_SIZE + 2), 0.0f); }

    void reset() {
        std::ranges::fill(accum, 0.0f);
        sum = 0.0;
    }

    // position: ulamkowy numer probki wzgledem poczatku biezacego bloku
    void addDelta(double position, float delta) {
        const int index = static_cast<int>(position);
        const int phase = static_cast<int>((position - index) * PHASES + 0.5);
        const auto& row = KERNEL[static_cast<size_t>(phase)];
        float* out = accum.data() + index;
        for (int i = 0; i < KERNEL_SIZE; i++)
            out[i] += row[static_cast<size_t>(i)] * delta;
    }

    void read(float* out, int frames, float gain) {
        for (int i = 0; i < frames; i++) {
            sum += accum[static_cast<size_t>(i)];
            out[i] = static_cast<float>(sum) * gain;
        }
        const auto tail = accum.begin() + frames;
        std::copy(tail, tail + KERNEL_SIZE + 2, accum.begin());
        std::fill(accum.begin() + KERNEL_SIZE + 2, accum.begin() + KERNEL_SIZE + 2 + frames, 0.0f);
    }

    int capacity() const { return static_cast<int>(accum.size()) - 2 * (KERNEL_SIZE + 2); }

private:
    using Kernel = std::array<std::array<float, KERNEL_SIZE>, PHASES + 1>;

    static Kernel buildKernel() {
        Kernel kernel{};
        constexpr double pi = std::numbers::pi;
        for (int phase = 0; phase <= PHASES; phase++) {
            auto& row = kernel[static_cast<size_t>(phase)];
            double total = 0.0;
            for (int i = 0; i < KERNEL_SIZE; i++) {
                const double x = i - KERNEL_SIZE / 2 + 1 - static_cast<double>(phase) / PHASES;
                const double sinc = std::abs(x) < 1e-9 ? 1.0 : std::sin(pi * x) / (pi * x);
                const double n = static_cast<double>(i) / (KERNEL_SIZE - 1);
                const double window = 0.42 - 0.5 * std::cos(2 * pi * n) + 0.08 * std::cos(4 * pi * n);
                row[static_cast<size_t>(i)] = static_cast<float>(sinc * window);
                total += sinc * window;
            }
            for (float& v : row)
                v = static_cast<float>(v / total);
        }
        return kernel;
    }

    static inline const Kernel KERNEL = buildKernel();

    std::vector<float> accum;
    double sum = 0.0;
};
