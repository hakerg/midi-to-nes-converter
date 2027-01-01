#pragma once
#include "BlipBuffer.h"
#include "ChipState.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>

// ============================================================================
// Uklad dzwiekowy 2A03 + VRC6, wyprowadzony z APU.h i VRC6Audio.h emulatora NitroNES.
// ----------------------------------------------------------------------------
// Zostalo to, co slychac: sekwencery, LFSR, jednostka delta, nieliniowy mikser i proporcje VRC6.
// Zniknelo to, czego nie potrzebuje syntezator bez CPU: liczniki dlugosci, sweep, sprzetowe
// obwiednie, sekwencer ramek, DMA, IRQ i rejestry. Zamiast taktowania cykl po cyklu kanaly
// przeskakuja od zdarzenia do zdarzenia, wiec koszt zalezy od liczby zboczy, nie od 1.79 MHz.
// Kanaly dzielace mikser nieliniowy (pulse 1+2 oraz TND) musza byc liczone razem; VRC6 sumuje
// sie liniowo, wiec kazdy jego kanal jest niezalezny.
// ============================================================================
class NesChip {
public:
    static constexpr std::array<int, 16> DMC_PERIODS = {428, 380, 340, 320, 286, 254, 226, 214,
                                                        190, 160, 142, 128, 106, 84,  72,  54};

    static constexpr double CPU_CLOCK = (315.0 / 88.0) * 6.0e6 / 12.0;

    // Najnizszy dzwiek kanalu (MIDI), ktorego fala trwa `divider` * (okres + 1) cykli.
    static float lowestPitch(int divider, int longestPeriod) { return static_cast<float>(69.0 + 12.0 * std::log2(CPU_CLOCK / (divider * (longestPeriod + 1.5)) / 440.0)); }

    void init(double sampleRate, int maxFrames) {
        cyclesPerFrame = CPU_CLOCK / sampleRate;
        framesPerCycle = sampleRate / CPU_CLOCK;
        blip.prepare(maxFrames);
        reset();
    }

    void reset() {
        pulse = {};
        triangle = {};
        noise = {};
        dmc = {};
        vrcPulse = {};
        saw = {};
        levels = {0.0f, TND_MIXER[DMC_REST]}; // skok do poziomu spoczynkowego nie moze strzelic
        blockPhase = 0.0;
        blip.reset();
        // Trojkat spoczywa na swoim aktualnym kroku; ustawiamy krok zerowy, zeby cisza byla zerem.
        triangle.step = 15;
    }

    // duty: 0..2 (12.5%, 25%, 50%), volume 0..15, period jak w rejestrach (11 bitow)
    void setPulse(int index, int duty, int volume, int period) {
        Pulse& p = pulse[static_cast<size_t>(index)];
        p.duty = static_cast<uint8_t>(duty);
        p.volume = static_cast<uint8_t>(period < 8 ? 0 : volume);
        p.reload = 2 * (period + 1);
    }
    void setTriangle(bool on, int period) {
        triangle.on = on && period >= 2;
        triangle.reload = period + 1;
    }
    void setNoise(int volume, int periodIndex, bool shortMode) {
        noise.volume = static_cast<uint8_t>(volume);
        noise.shortMode = shortMode;
        noise.reload = NOISE_PERIODS[static_cast<size_t>(periodIndex)];
    }
    void playSample(std::span<const uint8_t> data, int rateIndex) {
        dmc.data = data;
        dmc.bit = 0;
        dmc.reload = DMC_PERIODS[static_cast<size_t>(rateIndex)];
        dmc.counter = dmc.reload;
    }
    void stopSample() { dmc.data = {}; }
    void setSampleLevel(int level) { dmc.level = level; }
    int sampleLevel() const { return dmc.level; }
    // Miedzy probkami poziom DPCM (rejestr $4011) wraca po kroku na srodek. Bez tego zostawal tam, gdzie skonczyl sie ostatni beben,
    // a od niego zalezy glosnosc trojkata i szumu (mikser jest nieliniowy) i to, czy nastepna probka zmiesci sie w zakresie.
    int restedLevel() const { return dmc.active() ? dmc.level : dmc.level + (dmc.level < DMC_REST) - (dmc.level > DMC_REST); }
    bool samplePlaying() const { return !dmc.data.empty(); }

    // duty: 0..7, volume 0..15, period 12 bitow
    void setVrcPulse(int index, int duty, int volume, int period) {
        VrcPulse& p = vrcPulse[static_cast<size_t>(index)];
        p.duty = static_cast<uint8_t>(duty);
        p.volume = static_cast<uint8_t>(volume);
        p.reload = period + 1;
    }
    // rate: 0..42 (powyzej akumulator sie przepelnia)
    void setSaw(int rate, int period) {
        saw.rate = static_cast<uint8_t>(rate);
        saw.reload = period + 1;
    }

    void write(const ChipState& s) {
        for (int i = 0; i < 2; i++) {
            const auto &p = s.pulse[static_cast<size_t>(i)], &v = s.vrcPulse[static_cast<size_t>(i)];
            setPulse(i, p.duty, p.volume, p.period);
            setVrcPulse(i, v.duty, v.volume, v.period);
        }
        setSaw(s.saw.rate, s.saw.period);
        setTriangle(s.triangle.on, s.triangle.period);
        setNoise(s.noise.volume, s.noise.period, s.noise.shortMode);
        switch (s.dpcm) {
        case ChipState::Dpcm::Play: setSampleLevel(s.level), playSample(s.sample, s.sampleRate); break;
        case ChipState::Dpcm::Stop: stopSample(); break;
        case ChipState::Dpcm::Level: setSampleLevel(s.level); break;
        case ChipState::Dpcm::None: break;
        }
    }

    void render(float* out, int frames, float gain) {
        const double end = blockPhase + frames * cyclesPerFrame;
        const int cycles = static_cast<int>(end);
        runPulses(cycles);
        runTnd(cycles);
        for (size_t i = 0; i < 2; i++)
            runSingle(vrcPulse[i], levels[2 + i], cycles);
        runSingle(saw, levels[4], cycles);
        // Zaleglosc ulamka cyklu przechodzi na nastepny blok, wiec bloki sklejaja sie bez dryfu.
        blockPhase = end - cycles;
        phaseFrames = blockPhase * framesPerCycle;
        blip.read(out, frames, gain);
    }

    int maxFrames() const { return blip.capacity(); }

private:
    static constexpr std::array<int, 16> NOISE_PERIODS = {4,   8,   16,  32,  64,  96,   128,  160,
                                                          202, 254, 380, 508, 762, 1016, 2034, 4068};
    static constexpr int DMC_REST = 64;
    static constexpr std::array<uint8_t, 3> DUTY_LENGTH = {1, 2, 4};
    static constexpr auto PULSE_MIXER = [] {
        std::array<float, 31> t{};
        for (size_t i = 1; i < t.size(); i++)
            t[i] = 95.52f / (8128.0f / static_cast<float>(i) + 100.0f);
        return t;
    }();
    static constexpr float VRC6_UNIT = PULSE_MIXER[15] / 15.0f; // najglosniejszy pulse VRC6 gra jak pulse 2A03 (pomiary konsol, forums.nesdev.org t=17741)
    static constexpr auto TND_MIXER = [] {
        std::array<float, 203> t{};
        for (size_t i = 1; i < t.size(); i++)
            t[i] = 163.67f / (24329.0f / static_cast<float>(i) + 100.0f);
        return t;
    }();

    struct Pulse {
        uint8_t duty = 0, volume = 0, step = 0;
        int reload = 2, counter = 2;
        bool active() const { return volume > 0; }
        void clock() {
            step = (step + 1) & 7;
            counter = reload;
        }
        int output() const { return step >= 1 && step <= DUTY_LENGTH[duty] ? volume : 0; }
    };
    struct Triangle {
        bool on = false;
        uint8_t step = 15;
        int reload = 2, counter = 2;
        bool active() const { return on; }
        void clock() {
            step = (step + 1) & 31;
            counter = reload;
        }
        int output() const { return step < 16 ? 15 - step : step - 16; }
    };
    struct Noise {
        uint8_t volume = 0;
        bool shortMode = false;
        uint16_t shift = 1;
        int reload = 4, counter = 4;
        bool active() const { return volume > 0; }
        void clock() {
            const uint16_t feedback = (shift ^ (shortMode ? shift >> 6 : shift >> 1)) & 1;
            shift = static_cast<uint16_t>((shift >> 1) | (feedback << 14));
            counter = reload;
        }
        int output() const { return shift & 1 ? 0 : volume; }
    };
    struct Dmc {
        std::span<const uint8_t> data;
        size_t bit = 0;
        int level = DMC_REST;
        int reload = 54, counter = 54;
        bool active() const { return !data.empty(); }
        void clock() {
            counter = reload;
            const bool up = (data[bit >> 3] >> (bit & 7)) & 1;
            if (up && level < 126)
                level += 2;
            else if (!up && level > 1)
                level -= 2;
            if (++bit >= data.size() * 8)
                data = {};
        }
        int output() const { return level; }
    };
    struct VrcPulse {
        uint8_t duty = 0, volume = 0, step = 0;
        int reload = 2, counter = 2;
        bool active() const { return volume > 0; }
        void clock() {
            step = (step + 1) & 15;
            counter = reload;
        }
        float output() const { return step <= duty ? static_cast<float>(volume) * VRC6_UNIT : 0.0f; }
    };
    struct Saw {
        uint8_t rate = 0, step = 0;
        int reload = 2, counter = 2;
        bool active() const { return rate > 0; }
        // Akumulator rosnie co drugi takt i zeruje sie po 14.
        void clock() {
            step = step == 13 ? 0 : step + 1;
            counter = reload;
        }
        float output() const { return static_cast<float>((step / 2 * rate) >> 3) * VRC6_UNIT; }
    };

    void emit(float& level, float value, int cycle) {
        if (value == level)
            return;
        blip.addDelta(std::max(0.0, cycle * framesPerCycle - phaseFrames), value - level);
        level = value;
    }

    template <class Output, class... Channels>
    void runGroup(float& level, int cycles, Output output, Channels&... channels) {
        int now = 0;
        emit(level, output(), now);
        while (true) {
            int step = std::numeric_limits<int>::max();
            ((step = channels.active() ? std::min(step, channels.counter) : step), ...);
            if (step > cycles - now)
                break;
            now += step;
            ((channels.active() && (channels.counter -= step) <= 0 ? channels.clock() : void()), ...);
            emit(level, output(), now);
        }
        const int rest = cycles - now;
        ((channels.active() ? void(channels.counter -= rest) : void()), ...);
    }

    void runPulses(int cycles) {
        runGroup(
            levels[0], cycles,
            [this] { return PULSE_MIXER[static_cast<size_t>(pulse[0].output() + pulse[1].output())]; }, pulse[0],
            pulse[1]);
    }
    void runTnd(int cycles) {
        runGroup(
            levels[1], cycles,
            [this] {
                return TND_MIXER[static_cast<size_t>(3 * triangle.output() + 2 * noise.output() + dmc.output())];
            },
            triangle, noise, dmc);
    }
    template <class Channel> void runSingle(Channel& channel, float& level, int cycles) {
        runGroup(level, cycles, [&channel] { return channel.output(); }, channel);
    }

    std::array<Pulse, 2> pulse;
    Triangle triangle;
    Noise noise;
    Dmc dmc;
    std::array<VrcPulse, 2> vrcPulse;
    Saw saw;

    std::array<float, 5> levels{}; // pulse, tnd, vrc pulse 1, vrc pulse 2, saw
    double cyclesPerFrame = 0.0, framesPerCycle = 0.0;
    double blockPhase = 0.0, phaseFrames = 0.0;
    BlipBuffer blip;
};
