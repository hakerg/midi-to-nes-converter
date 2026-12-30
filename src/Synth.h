#pragma once
#include "Arranger.h"
#include "chip/DcBlocker.h"
#include "chip/NesChip.h"
#include <array>
#include <cmath>
#include <vector>

// Laczy Arranger z ukladem dzwiekowym: przelicza wysokosci na okresy, a amplitudy na rejestry.
class Synth {
public:
    Arranger arranger;
    float gain = 0.7f;

    // `ticks` to liczba taktow silnika na sekunde; wtyczka gra zawsze 240.
    void init(double rate, double ticks = Arranger::TICK_RATE) {
        tickRate = ticks;
        arranger.setTickRate(ticks);
        framesPerTick = rate / ticks;
        chip.init(rate, static_cast<int>(framesPerTick) + 2);
        dcBlocker.init(rate);
        reset();
    }

    void reset() {
        arranger.reset();
        chip.reset();
        dcBlocker.reset();
        periods.fill(0);
        lastSample = 0;
        sinceRest = 0.0;
        untilTick = 0.0;
    }

    int period(size_t voice) const { return periods[voice]; }
    int sampleLevel() const { return chip.sampleLevel(); }

    void midiMessage(uint8_t status, uint8_t d1, uint8_t d2) { arranger.midiMessage(status, d1, d2); }
    void sysEx(std::span<const uint8_t> data) { arranger.sysEx(data); }

    // Gra `frames` probek mono. Przed kazdym taktem wola `events(probka)`, by przyjac (midiMessage,
    // sysEx) zdarzenia, ktore do tej chwili nadeszly, a po takcie `ticked(stan ukladu)`.
    template <class Events> void render(float* out, int frames, Events&& events) {
        render(out, frames, events, [](const ChipState&) {});
    }
    template <class Events, class Ticked> void render(float* out, int frames, Events&& events, Ticked&& ticked) {
        int done = 0;
        while (done < frames) {
            if (untilTick < 1.0) {
                events(done);
                arranger.tick();
                const ChipState state = nextState();
                chip.write(state);
                ticked(state);
                untilTick += framesPerTick;
            }
            const int run = std::min(frames - done, static_cast<int>(untilTick));
            chip.render(out + done, run, gain);
            dcBlocker.process(out + done, run);
            untilTick -= run;
            done += run;
        }
    }

    // Odstrojenie to tylko cale kroki timera, ktore mieszcza sie w `cents`. Gdy juz jeden jest wiekszy, dzwiek stroi.
    static int detuneSteps(double period, float cents) {
        return -static_cast<int>(static_cast<double>(cents) * (period + 1.0) / CENTS + std::copysign(0.01, cents));
    }

private:
    static constexpr double CENTS = 1731.23; // 1200 / ln 2
    static constexpr double PULSE_CLOCK = NesChip::CPU_CLOCK / 16.0;
    static constexpr double TRIANGLE_CLOCK = NesChip::CPU_CLOCK / 32.0;
    static constexpr double SAW_CLOCK = NesChip::CPU_CLOCK / 14.0;

    static double periodFor(double clock, float pitch, int maxPeriod) {
        double p = clock / (440.0 * std::exp2((static_cast<double>(pitch) - 69.0) / 12.0)) - 1.0;
        while (p > maxPeriod + 0.5) // ponizej zasiegu rejestru: oktawa wyzej
            p = (p + 1.0) / 2.0 - 1.0;
        return std::max(0.0, p);
    }

    static uint8_t volumeOf(float amplitude) { // cicha nuta gra najcichszym stopniem, zamiast znikac
        return static_cast<uint8_t>(amplitude <= 0.0f ? 0 : std::clamp(static_cast<int>(std::lround(amplitude * 15.0f)), 1, 15));
    }

    ChipState nextState() {
        ChipState out;
        for (size_t i = 0; i < MELODIC_VOICES; i++) {
            const Voice& v = arranger.voices[i];
            if (v.noteId == 0)
                continue;
            const double clock = i == SAW ? SAW_CLOCK : i == TRIANGLE ? TRIANGLE_CLOCK : PULSE_CLOCK;
            const int longest = i == PULSE1 || i == PULSE2 || i == TRIANGLE ? 0x7FF : 0xFFF;
            periods[i] = static_cast<uint16_t>(std::clamp(static_cast<int>(std::lround(periodFor(clock, v.pitch, longest))) + detuneSteps(periodFor(clock, v.pitch, longest), v.detune), 0, longest));
        }
        for (size_t i = 0; i < 2; i++) {
            const Voice& v = arranger.voices[PULSE1 + i];
            const uint16_t period = periods[PULSE1 + i];
            out.pulse[i] = {.duty = static_cast<uint8_t>(v.duty >= 6 ? 2 : v.duty >= 3 ? 1 : 0), .volume = volumeOf(period < 8 ? 0.0f : v.amplitude), .period = period};
            // Pulse VRC6 jest w mikserze o 24% glosniejszy od pulse 2A03.
            const Voice& w = arranger.voices[VRC_PULSE1 + i];
            out.vrcPulse[i] = {.duty = static_cast<uint8_t>(w.duty), .volume = volumeOf(w.amplitude * 0.87f), .period = periods[VRC_PULSE1 + i]};
        }
        const float saw = arranger.voices[SAW].amplitude;
        out.saw = {.rate = static_cast<uint8_t>(saw <= 0.0f ? 0 : std::clamp(static_cast<int>(std::lround(saw * 30.0f)), 2, 42)), .period = periods[SAW]};
        out.triangle = {.on = arranger.voices[TRIANGLE].amplitude > 0.0f && periods[TRIANGLE] >= 2, .period = periods[TRIANGLE]};
        out.noise = noiseState();
        sampleState(out);
        return out;
    }

    ChipState::Noise noiseState() const {
        const DrumHit* hit = arranger.noise();
        if (!hit) return {};
        const DrumSound& s = *hit->sound;
        const int frame = hit->frame(arranger.now());
        const int drop = s.pitchDrop ? (frame < 2 ? 2 : frame < 4 ? 1 : 0) : 0;
        const int volume = s.held() ? static_cast<int>(std::lround(hit->envelope(arranger.now()) * static_cast<float>(volumeOf(hit->peak())))) // od ciszy
                                    : volumeOf(hit->level(arranger.now()));
        return {.volume = static_cast<uint8_t>(volume), .period = static_cast<uint8_t>(std::min(15, s.noisePeriod + drop)), .shortMode = s.shortMode};
    }

    void sampleState(ChipState& out) {
        const DrumHit& hit = arranger.sampleHit;
        out.level = static_cast<uint8_t>(chip.sampleLevel());
        if (hit.hitId != lastSample && hit.sound) {
            out.dpcm = ChipState::Dpcm::Play;
            out.sample = dpcm::encode(arranger.sampleMix());
            out.sampleRate = 15;
        } else if (!hit.sound && chip.samplePlaying()) {
            out.dpcm = ChipState::Dpcm::Stop;
        }
        lastSample = hit.hitId;
        // Miedzy probkami poziom wraca na srodek o jeden krok 30 razy na sekunde: nie slychac.
        sinceRest += REST_STEPS / tickRate;
        if (sinceRest < 1.0 || out.dpcm == ChipState::Dpcm::Play) return;
        sinceRest -= 1.0;
        if (const int level = chip.restedLevel(); out.dpcm == ChipState::Dpcm::None && level != chip.sampleLevel()) {
            out.dpcm = ChipState::Dpcm::Level;
            out.level = static_cast<uint8_t>(level);
        }
    }

    static constexpr double REST_STEPS = 30.0;
    NesChip chip;
    DcBlocker dcBlocker;
    std::array<uint16_t, MELODIC_VOICES> periods{};
    int lastSample = 0;
    double sinceRest = 0.0;
    double tickRate = Arranger::TICK_RATE;
    double framesPerTick = 0.0, untilTick = 0.0;
};
