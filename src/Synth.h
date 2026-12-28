#pragma once
#include "Arranger.h"
#include "chip/DcBlocker.h"
#include "chip/NesChip.h"
#include <array>
#include <cmath>
#include <deque>
#include <vector>

// Laczy Arranger z ukladem dzwiekowym: przelicza wysokosci na okresy, a amplitudy na rejestry.
template <class ArrangerType> class BasicSynth {
public:
    ArrangerType arranger;
    float gain = 0.7f;

    void init(double rate) {
        framesPerTick = rate / ArrangerType::TICK_RATE;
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
        untilTick = 0.0;
        queue.clear();
        tickIndex = 0;
    }

    // Opoznienie wyjscia wzgledem zdarzen, potrzebne na podglad. Zmiana w trakcie grania dotyczy nastepnych zdarzen.
    double latencySeconds() const { return arranger.lookahead / static_cast<double>(ArrangerType::TICK_RATE); }
    void setLatency(double seconds) { arranger.lookahead = std::max(0, static_cast<int>(std::lround(seconds * ArrangerType::TICK_RATE))); }

    void midiMessage(uint8_t status, uint8_t d1, uint8_t d2) {
        const long long due = dueTick();
        arranger.announce(status, d1, d2, arranger.now() + static_cast<double>(due - tickIndex) / ArrangerType::TICK_RATE);
        queue.push_back({due, {status, d1, d2}, {}});
    }

    void sysEx(std::span<const uint8_t> data) {
        arranger.announce(data);
        queue.push_back({dueTick(), {}, {data.begin(), data.end()}});
    }

    // Gra `frames` probek mono. Przed kazdym taktem wola `events(probka)`, by przyjac (midiMessage,
    // sysEx) zdarzenia, ktore do tej chwili nadeszly.
    template <class Events> void render(float* out, int frames, Events&& events) {
        int done = 0;
        while (done < frames) {
            if (untilTick < 1.0) {
                events(done);
                deliverDue();
                arranger.tick();
                tickIndex++;
                writeRegisters();
                untilTick += framesPerTick;
            }
            const int run = std::min(frames - done, static_cast<int>(untilTick));
            chip.render(out + done, run, gain);
            dcBlocker.process(out + done, run);
            untilTick -= run;
            done += run;
        }
    }

private:
    static constexpr double PULSE_CLOCK = NesChip::CPU_CLOCK / 16.0;
    static constexpr double TRIANGLE_CLOCK = NesChip::CPU_CLOCK / 32.0;
    static constexpr double SAW_CLOCK = NesChip::CPU_CLOCK / 14.0;

    struct Queued {
        long long tick;
        std::array<uint8_t, 3> data;
        std::vector<uint8_t> sysex;
    };

    long long dueTick() const { // po skroceniu opoznienia zdarzenia nie moga sie wyprzedzic
        const long long due = tickIndex + arranger.lookahead;
        return queue.empty() ? due : std::max(due, queue.back().tick);
    }

    void deliverDue() {
        for (; !queue.empty() && queue.front().tick <= tickIndex; queue.pop_front()) {
            const Queued& e = queue.front();
            if (e.sysex.empty())
                arranger.midiMessage(e.data[0], e.data[1], e.data[2]);
            else
                arranger.sysEx(e.sysex);
        }
    }

    static int periodFor(double clock, float pitch, int maxPeriod) {
        double p = clock / (440.0 * std::exp2((static_cast<double>(pitch) - 69.0) / 12.0)) - 1.0;
        while (p > maxPeriod + 0.5) // ponizej zasiegu rejestru: oktawa wyzej
            p = (p + 1.0) / 2.0 - 1.0;
        return std::max(0, static_cast<int>(std::lround(p)));
    }

    static int volumeOf(float amplitude) { // cicha nuta gra najcichszym stopniem, zamiast znikac
        return amplitude <= 0.0f ? 0 : std::clamp(static_cast<int>(std::lround(amplitude * 15.0f)), 1, 15);
    }

    void writeRegisters() {
        for (size_t i = 0; i < MELODIC_VOICES; i++) {
            const Voice& v = arranger.voices[i];
            if (v.noteId == 0)
                continue;
            const double clock = i == SAW ? SAW_CLOCK : i == TRIANGLE ? TRIANGLE_CLOCK : PULSE_CLOCK;
            const int longest = i == PULSE1 || i == PULSE2 || i == TRIANGLE ? 0x7FF : 0xFFF;
            periods[i] = periodFor(clock, v.pitch + v.detune / 100.0f, longest);
            if (v.detuneSteps) { // wyzszy dzwiek to krotszy okres
                const int apart = periodFor(clock, v.pitch, longest) - v.detuneSteps;
                periods[i] = std::clamp(v.detuneSteps > 0 ? std::min(periods[i], apart) : std::max(periods[i], apart), 0, longest);
            }
        }
        // Dwa pulse o identycznym okresie maja stala, przypadkowa roznice faz i moga sie znosic.
        for (size_t i = PULSE2; i <= VRC_PULSE2; i++)
            for (size_t j = 0; j < i; j++)
                if (arranger.voices[i].noteId && arranger.voices[j].noteId && periods[i] == periods[j] && periods[i] > 200)
                    periods[i]++;

        for (int i = 0; i < 2; i++) {
            const Voice& v = arranger.voices[static_cast<size_t>(PULSE1 + i)];
            chip.setPulse(i, v.duty >= 6 ? 2 : v.duty >= 3 ? 1 : 0, volumeOf(v.amplitude), periods[static_cast<size_t>(PULSE1 + i)]);
            // Pulse VRC6 jest w mikserze o 24% glosniejszy od pulse 2A03.
            const Voice& w = arranger.voices[static_cast<size_t>(VRC_PULSE1 + i)];
            chip.setVrcPulse(i, w.duty, volumeOf(w.amplitude * 0.87f), periods[static_cast<size_t>(VRC_PULSE1 + i)]);
        }
        const float saw = arranger.voices[SAW].amplitude;
        chip.setSaw(saw <= 0.0f ? 0 : std::clamp(static_cast<int>(std::lround(saw * 30.0f)), 2, 42), periods[SAW]);
        chip.setTriangle(arranger.voices[TRIANGLE].amplitude > 0.0f, periods[TRIANGLE]);
        writeNoise();
        writeSample();
    }

    void writeNoise() {
        const DrumHit& hit = arranger.noiseHit;
        if (!hit.sound) {
            chip.setNoise(0, 0, false);
            return;
        }
        const DrumSound& s = *hit.sound;
        const int frame = static_cast<int>((arranger.now() - hit.start) * 60.0);
        const float progress = static_cast<float>(frame) / static_cast<float>(std::abs(s.decayFrames));
        const float envelope = s.decayFrames > 0 ? 1.0f - progress : progress;
        const int drop = s.pitchDrop ? (frame < 2 ? 2 : frame < 4 ? 1 : 0) : 0;
        chip.setNoise(volumeOf(std::max(0.0f, envelope) * hit.amplitude * static_cast<float>(s.peakVolume) / 15.0f),
                      std::min(15, s.noisePeriod + drop), s.shortMode);
    }

    void writeSample() {
        const DrumHit& hit = arranger.sampleHit;
        if (hit.hitId != lastSample && hit.sound)
            chip.playSample(hit.sound->sample, hit.sound->rate);
        else if (!hit.sound && chip.samplePlaying())
            chip.stopSample();
        lastSample = hit.hitId;
    }

    NesChip chip;
    DcBlocker dcBlocker;
    std::deque<Queued> queue;
    long long tickIndex = 0;
    std::array<int, MELODIC_VOICES> periods{};
    int lastSample = 0;
    double framesPerTick = 0.0, untilTick = 0.0;
};

using Synth = BasicSynth<Arranger>;
