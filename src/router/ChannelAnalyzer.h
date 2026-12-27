#pragma once
#include "../music/Loudness.h"
#include "Note.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// ============================================================================
// Rozpoznaje na biezaco role kanalow MIDI: ktory niesie melodie, a ktory bas.
// ----------------------------------------------------------------------------
// Nie zna przyszlosci, wiec opiera sie na przeszlosci kanalu (srednie wykladnicze) i na wiedzy
// wstepnej o barwie. Cechy odpowiadaja temu, co sluch uznaje za melodie: najwyzszy glos,
// jednoglosowosc, glosnosc, zmiennosc wysokosci, ozywienie artykulacja (bend, modulacja).
// Wagi to regresja softmax wyuczona na utworach ze sciezka podpisana "melody"/"vocal".
// ============================================================================
class ChannelAnalyzer {
public:
    static constexpr int CHANNELS = 16;
    static constexpr int FEATURES = 14;
    using Features = std::array<float, FEATURES>;

    void reset() { channels = {}; }

    void programChanged(int ch) {
        // Nowa barwa zwykle oznacza nowa role; zostawiamy tylko slad po starej.
        Channel& c = channels[static_cast<size_t>(ch)];
        c.confidence *= 0.3f;
    }

    void expressive(int ch, double now) { // pitch bend albo modulacja
        Channel& c = channels[static_cast<size_t>(ch)];
        if (now - c.lastExpressive > 0.03) {
            c.expressive = std::min(1.0f, c.expressive + 0.04f);
            c.lastExpressive = now;
        }
    }

    void noteOn(const Note& note, const std::vector<Note>& notes) {
        Channel& c = channels[static_cast<size_t>(note.channel)];
        int chord = 0;
        for (const Note& other : notes)
            chord += other.channel == note.channel && other.sounding;
        const float a = std::max(0.08f, 1.0f / static_cast<float>(c.count + 1));
        const float gap = static_cast<float>(note.start - c.lastOnset);
        if (c.count == 0) {
            c.pitchMean = static_cast<float>(note.key);
        } else if (gap > 0.02f) {
            const float leap = static_cast<float>(std::abs(note.key - c.lastKey));
            mix(c.repeat, leap < 0.5f ? 1.0f : 0.0f, a);
            mix(c.step, leap > 0.5f && leap < 4.5f ? 1.0f : 0.0f, a);
            mix(c.gap, std::min(gap, 2.0f), a);
        }
        mix(c.mono, 1.0f / static_cast<float>(std::max(chord, 1)), a);
        mix(c.pitchMean, static_cast<float>(note.key), a);
        mix(c.velocity, static_cast<float>(note.velocity) / 127.0f, a);
        c.recent[static_cast<size_t>(c.count % RECENT)] = note.key;
        c.count++;
        c.confidence = std::min(1.0f, c.confidence + 0.06f);
        c.lastKey = note.key;
        c.lastOnset = note.start;
        c.program = note.program;
    }

    // Raz na takt silnika; `dt` w sekundach.
    void update(const std::vector<Note>& notes, double now, float dt) {
        std::array<float, CHANNELS> top, low, loud, marked;
        top.fill(-1.0f);
        low.fill(999.0f);
        loud.fill(-99.0f);
        marked.fill(-99.0f);
        float best = -99.0f, mostMarked = -99.0f;
        for (const Note& n : notes) {
            if (!n.sounding)
                continue;
            const auto ch = static_cast<size_t>(n.channel);
            top[ch] = std::max(top[ch], n.pitch);
            low[ch] = std::min(low[ch], n.pitch);
            loud[ch] = std::max(loud[ch], n.level);
            best = std::max(best, n.level);
            // Samo velocity i volume: zamiar aranzera zdradza melodie lepiej niz glosnosc razem z instrumentem.
            const float intent = n.level - loudness::phons(*n.program, static_cast<float>(n.key));
            marked[ch] = std::max(marked[ch], intent);
            mostMarked = std::max(mostMarked, intent);
        }
        float highest = -1.0f, lowest = 999.0f;
        for (size_t ch = 0; ch < CHANNELS; ch++) {
            if (top[ch] >= 0.0f && loud[ch] > best - 15.0f) {
                highest = std::max(highest, top[ch]);
                lowest = std::min(lowest, low[ch]);
            }
        }
        const float a = std::min(1.0f, dt / 3.0f);
        for (size_t ch = 0; ch < CHANNELS; ch++) {
            Channel& c = channels[ch];
            const bool on = top[ch] >= 0.0f;
            c.expressive *= 1.0f - dt / 6.0f;
            mix(c.coverage, on ? 1.0f : 0.0f, a);
            if (!on)
                continue;
            mix(c.topShare, top[ch] >= highest - 0.1f ? 1.0f : 0.0f, a);
            mix(c.lowShare, low[ch] <= lowest + 0.1f ? 1.0f : 0.0f, a);
            mix(c.relLevel, std::max(-20.0f, marked[ch] - mostMarked) / 10.0f, a);
        }
        score(now);
    }

    float melody(int ch) const { return channels[static_cast<size_t>(ch)].melody; }
    float bass(int ch) const { return channels[static_cast<size_t>(ch)].bass; }
    bool active(int ch, double now) const {
        const Channel& c = channels[static_cast<size_t>(ch)];
        return c.count > 0 && now - c.lastOnset < 4.0;
    }

    Features features(int ch) const {
        const Channel& c = channels[static_cast<size_t>(ch)];
        const float trust = c.confidence;
        int distinct = 0;
        const int n = std::min(c.count, RECENT);
        for (int i = 0; i < n; i++) {
            bool seen = false;
            for (int j = 0; j < i; j++)
                seen |= c.recent[static_cast<size_t>(j)] == c.recent[static_cast<size_t>(i)];
            distinct += !seen;
        }
        const float variety = n > 3 ? static_cast<float>(distinct) / static_cast<float>(n) : 0.5f;
        const float rate = 1.0f / std::max(0.06f, c.gap);
        const Program& p = *c.program;
        const float key = (c.pitchMean - 72.0f) / 12.0f;
        const bool percussive = p.decay2 > 15.0f;
        return {trust * (c.topShare - 0.3f),
                trust * (c.lowShare - 0.2f),
                trust * (c.mono - 0.7f),
                c.relLevel + 0.6f,
                trust * (variety - 0.5f),
                trust * (c.repeat - 0.2f),
                trust * (c.step - 0.4f),
                std::log2(std::clamp(rate, 0.5f, 16.0f)) - 1.6f,
                key,
                -key * key,
                c.expressive,
                c.coverage - 0.5f,
                p.wave == Wave::Triangle ? 1.0f : 0.0f,
                percussive ? 1.0f : 0.0f};
    }
    float programPrior(int ch) const { return PRIOR[static_cast<size_t>(family(ch))]; }
    int family(int ch) const { return familyIndex[static_cast<size_t>(ch)]; }
    void setProgram(int ch, int program) { familyIndex[static_cast<size_t>(ch)] = program / 8; }

private:
    static constexpr int RECENT = 16;

    struct Channel {
        int count = 0;
        double lastOnset = -10.0, lastExpressive = -1.0;
        int lastKey = 60;
        std::array<int, RECENT> recent{};
        float confidence = 0.0f;
        float topShare = 0.3f, lowShare = 0.2f, mono = 0.7f, relLevel = -0.6f;
        float repeat = 0.2f, step = 0.4f, gap = 0.4f, coverage = 0.0f;
        float pitchMean = 60.0f, velocity = 0.7f, expressive = 0.0f;
        float melody = 0.0f, bass = 0.0f;
        const Program* program = nullptr;
    };

    static void mix(float& value, float target, float a) { value += (target - value) * a; }

    void score(double now) {
        std::array<float, CHANNELS> z{};
        float total = 0.0f;
        for (int ch = 0; ch < CHANNELS; ch++) {
            Channel& c = channels[static_cast<size_t>(ch)];
            if (!active(ch, now)) {
                c.melody = 0.0f;
                continue;
            }
            const Features f = features(ch);
            float v = programPrior(ch);
            for (size_t i = 0; i < FEATURES; i++)
                v += WEIGHTS[i] * f[i];
            z[static_cast<size_t>(ch)] = std::exp(std::clamp(v, -15.0f, 15.0f));
            total += z[static_cast<size_t>(ch)];
            const float low = 0.5f * c.lowShare + (c.program->wave == Wave::Triangle ? 0.5f : 0.0f) +
                              (c.pitchMean < 48.0f ? 0.15f : c.pitchMean > 60.0f ? -0.4f : 0.0f);
            c.bass = std::clamp(low, 0.0f, 1.0f);
        }
        if (total <= 0.0f)
            return;
        for (size_t ch = 0; ch < CHANNELS; ch++)
            channels[ch].melody = z[ch] / total;
    }

#include "MelodyWeights.inc"

    std::array<Channel, CHANNELS> channels{};
    std::array<int, CHANNELS> familyIndex{};
};
