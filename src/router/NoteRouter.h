#pragma once
#include "ChannelAnalyzer.h"
#include "Note.h"
#include "RouterParams.h"
#include <algorithm>
#include <array>
#include <bit>
#include <vector>

enum VoiceId { PULSE1, PULSE2, VRC_PULSE1, VRC_PULSE2, SAW, TRIANGLE, MELODIC_VOICES };

// ============================================================================
// Decyduje, ktore nuty zagrac i na ktorych kanalach NES.
// ----------------------------------------------------------------------------
// Przy kazdej zmianie (nuta wchodzi, gasnie, zmienia glosnosc) rozwiazuje od nowa caly przydzial:
//   zysk(nuta, kanal) = waznosc(nuta) * dopasowanie(barwa, kanal) * ciaglosc
// Nuty dobierane sa zachlannie wedlug przyrostu, bo waznosc zalezy od juz wybranych (unison,
// oktawa, maskowanie, kolejny skladnik tego samego akordu), a dla kazdego zestawu przydzial do
// kanalow jest optymalny (programowanie dynamiczne po maskach zajetych kanalow).
// Uwzgledniane sa tez nuty pominiete wczesniej, wiec dlugi dzwiek wraca, gdy zwolni sie miejsce.
// ============================================================================
class NoteRouter {
public:
    RouterParams params;

    void reset() {
        presence.fill(0.5f);
        lastChannel.fill(-1);
        lastUse.fill(-100.0);
    }

    float channelPresence(int ch) const { return presence[static_cast<size_t>(ch)]; }

    // Zapisuje wynik w Note::voice.
    void route(std::vector<Note>& notes, const ChannelAnalyzer& analyzer, double now) {
        collect(notes, analyzer, now);

        std::array<int, MELODIC_VOICES> order{};
        std::array<std::array<float, MASKS>, MELODIC_VOICES + 1> best;
        std::array<std::array<int8_t, MASKS>, MELODIC_VOICES + 1> choice{};
        best[0].fill(IMPOSSIBLE);
        best[0][0] = 0.0f;
        int count = 0;
        float total = 0.0f;

        while (count < MELODIC_VOICES) {
            int winner = -1;
            float winnerTotal = total + MIN_GAIN;
            for (size_t i = 0; i < candidates.size(); i++) {
                const Candidate& c = candidates[i];
                if (c.chosen)
                    continue;
                for (unsigned mask = 0; mask < MASKS; mask++) {
                    const float base = best[static_cast<size_t>(count)][mask];
                    if (base < 0.0f)
                        continue;
                    for (int v = 0; v < MELODIC_VOICES; v++) {
                        if (mask >> v & 1)
                            continue;
                        const float value = base + c.gain[static_cast<size_t>(v)] * c.redundancy;
                        if (value > winnerTotal) {
                            winnerTotal = value;
                            winner = static_cast<int>(i);
                        }
                    }
                }
            }
            if (winner < 0)
                break;

            Candidate& c = candidates[static_cast<size_t>(winner)];
            auto& from = best[static_cast<size_t>(count)];
            auto& to = best[static_cast<size_t>(count) + 1];
            to.fill(IMPOSSIBLE);
            for (unsigned mask = 0; mask < MASKS; mask++) {
                if (from[mask] < 0.0f)
                    continue;
                for (int v = 0; v < MELODIC_VOICES; v++) {
                    const unsigned next = mask | 1u << v;
                    const float value = from[mask] + c.gain[static_cast<size_t>(v)] * c.redundancy;
                    if (next != mask && c.gain[static_cast<size_t>(v)] > 0.0f && value > to[next]) {
                        to[next] = value;
                        choice[static_cast<size_t>(count) + 1][next] = static_cast<int8_t>(v);
                    }
                }
            }
            c.chosen = true;
            order[static_cast<size_t>(count++)] = winner;
            total = winnerTotal;
            for (Candidate& other : candidates)
                if (!other.chosen)
                    other.redundancy *= redundancy(*other.note, *c.note);
        }

        apply(notes, order, best, choice, count, now);
    }

private:
    static constexpr unsigned MASKS = 1u << MELODIC_VOICES;
    static constexpr float IMPOSSIBLE = -1.0f;
    static constexpr float MIN_GAIN = 0.004f;
    static constexpr size_t MAX_CANDIDATES = 20;

    struct Candidate {
        Note* note = nullptr;
        float importance = 0.0f;
        float redundancy = 1.0f;
        bool chosen = false;
        std::array<float, MELODIC_VOICES> gain{};
    };

    void collect(std::vector<Note>& notes, const ChannelAnalyzer& analyzer, double now) {
        candidates.clear();
        float loudest = -120.0f, highest = -1.0f;
        std::array<float, 16> top, low;
        top.fill(-1.0f);
        low.fill(999.0f);
        for (const Note& n : notes) {
            loudest = std::max(loudest, n.level + n.envelope);
            if (n.sounding) {
                top[static_cast<size_t>(n.channel)] = std::max(top[static_cast<size_t>(n.channel)], n.pitch);
                low[static_cast<size_t>(n.channel)] = std::min(low[static_cast<size_t>(n.channel)], n.pitch);
            }
        }
        for (const Note& n : notes)
            if (n.sounding && n.level + n.envelope > loudest - 12.0f)
                highest = std::max(highest, n.pitch);

        for (Note& n : notes) {
            const float db = n.level + n.envelope;
            const bool waiting = n.voice < 0 && n.age(now) > FRESH;
            if (n.blocked || db < loudest - 40.0f || (n.voice < 0 && !n.sounding))
                continue;
            const auto ch = static_cast<size_t>(n.channel);
            const float melody = analyzer.melody(n.channel) * (n.pitch >= top[ch] - 0.1f ? 1.0f : params.melodyInner);
            const float bass = n.pitch <= low[ch] + 0.1f && n.pitch < 62.0f ? analyzer.bass(n.channel) : 0.0f;
            float log = params.loudness * 0.0693f * (db + loudness::keyWeight(n.pitch)) + params.melody * melody +
                        params.bass * bass + params.onset * std::exp(-n.age(now) / params.onsetTau) +
                        params.presence * (presence[ch] - 0.5f);
            if (n.pitch >= highest - 0.1f)
                log += params.topVoice;
            if (!n.sounding)
                log += params.released;
            float importance = std::exp(log);
            if (waiting)
                importance *= params.lateEntry;
            Candidate c{.note = &n, .importance = importance};
            for (int v = 0; v < MELODIC_VOICES; v++)
                c.gain[static_cast<size_t>(v)] = importance * fit(n, v) * continuity(n, v, now);
            // Trojkat nie umie narastac, wiec nuta dolaczona po ataku brzmialaby na nim jak spozniony akcent.
            if (n.voice != TRIANGLE && n.age(now) > FRESH)
                c.gain[TRIANGLE] = 0.0f;
            candidates.push_back(c);
        }
        if (candidates.size() > MAX_CANDIDATES) {
            std::ranges::nth_element(candidates, candidates.begin() + MAX_CANDIDATES, std::greater{}, &Candidate::importance);
            candidates.resize(MAX_CANDIDATES);
        }
    }

    float fit(const Note& n, int voice) const {
        const Wave wave = n.program->wave;
        const bool bassPart = wave == Wave::Triangle;
        if (voice == TRIANGLE) {
            float f = bassPart ? 1.0f : params.triangleFit;
            if (!bassPart && !n.program->sustains())
                f *= params.triangleDecay;
            // Trojkat gra zawsze z pelna sila, wiec cicha partia by na nim wyskoczyla.
            f *= std::clamp(1.0f + (n.level + 14.0f) * 0.05f, 0.3f, 1.0f);
            return n.pitch > 96.0f ? f * 0.5f : f;
        }
        if (voice == SAW)
            return wave == Wave::Saw ? 1.0f : bassPart ? params.sawBass : params.sawFit;
        const float range = n.pitch < 32.5f && voice <= PULSE2 ? 0.7f : 1.0f; // 11-bitowy okres nie siega nizej
        return range * (wave == Wave::Saw ? params.sawFit : bassPart ? params.pulseBass : 1.0f);
    }

    float continuity(const Note& n, int voice, double now) const {
        if (n.voice == voice)
            return 1.0f + params.hysteresis + params.cutPenalty * std::exp(-n.age(now) / params.cutTau);
        if (n.voice >= 0)
            return 1.0f - params.migrate;
        const auto v = static_cast<size_t>(voice);
        const float planned = n.planned >= 0 && n.planned != voice ? 1.0f - params.migrate : 1.0f;
        return lastChannel[v] == n.channel && now - lastUse[v] < 2.0 ? planned * (1.0f + params.affinity) : planned;
    }

    // Ile z waznosci nuty `n` zostaje, gdy slychac juz `chosen`.
    float redundancy(const Note& n, const Note& chosen) const {
        const float distance = n.pitch - chosen.pitch;
        const float gap = std::abs(distance);
        float r = n.channel == chosen.channel ? params.sameChannel : 1.0f;
        if (gap < 0.5f)
            return r * params.unison;
        const float octaves = gap / 12.0f;
        if (std::abs(octaves - std::round(octaves)) < 0.04f)
            r *= params.octave;
        // Maskowanie: niskie dzwieki maskuja w gore znacznie szerzej niz wysokie w dol.
        const float masker = chosen.level + chosen.envelope - gap * (distance > 0 ? 1.5f : 4.0f);
        const float excess = masker - (n.level + n.envelope) - 6.0f;
        return r * (1.0f - params.masking / (1.0f + std::exp(-excess * 0.35f)));
    }

    template <class Best, class Choice>
    void apply(std::vector<Note>& notes, const std::array<int, MELODIC_VOICES>& order, const Best& best,
               const Choice& choice, int count, double now) {
        for (Note& n : notes)
            n.voice = -1;
        const auto& last = best[static_cast<size_t>(count)];
        auto mask = static_cast<unsigned>(std::ranges::max_element(last) - last.begin());
        for (int k = count; k > 0; k--) {
            const int v = choice[static_cast<size_t>(k)][mask];
            Note& n = *candidates[static_cast<size_t>(order[static_cast<size_t>(k) - 1])].note;
            n.voice = v;
            lastChannel[static_cast<size_t>(v)] = n.channel;
            lastUse[static_cast<size_t>(v)] = now;
            mask &= ~(1u << v);
        }
        for (Note& n : notes) {
            if (!n.decided) {
                float& p = presence[static_cast<size_t>(n.channel)];
                p += ((n.voice >= 0 ? 1.0f : 0.0f) - p) * 0.12f;
                n.decided = true;
            }
        }
    }

    static constexpr float FRESH = 0.012f;

    std::vector<Candidate> candidates;
    std::array<float, 16> presence{};
    std::array<int, MELODIC_VOICES> lastChannel{};
    std::array<double, MELODIC_VOICES> lastUse{};
};
