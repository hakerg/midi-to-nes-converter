#pragma once
#include "../../src/router/NoteRouter.h"
#include <tuple>

// Punkty odniesienia dla metryk: proste strategie, ktore router ma pobic.
namespace baseline {

inline std::vector<int> voicesFor(const Note& n) {
    if (n.program->wave == Wave::Triangle) return {TRIANGLE};
    if (n.program->wave == Wave::Saw) return {SAW};
    return {PULSE2, PULSE1, VRC_PULSE2, VRC_PULSE1};
}

struct Base {
    RouterParams params;
    static constexpr int LOOKAHEAD_TICKS = 48;
    void reset() {}
};

// Typowy syntezator: wolny glos, potem wybrzmiewajacy, potem najstarszy.
struct StealOldest : Base {
    void route(std::vector<Note>& notes, const Preview&, const ChannelAnalyzer&, double) {
        std::array<Note*, MELODIC_VOICES> held{};
        for (Note& n : notes)
            if (n.voice >= 0) held[static_cast<size_t>(n.voice)] = &n;
        for (Note& n : notes) {
            if (n.decided) continue;
            n.decided = true;
            int target = -1;
            double oldest = 1e18;
            for (int v = 0; v < MELODIC_VOICES; v++) {
                const Note* h = held[static_cast<size_t>(v)];
                const double age = !h ? -2e9 : !h->sounding ? -1e9 + h->start : h->start;
                if (age < oldest) { oldest = age; target = v; }
            }
            if (Note* h = held[static_cast<size_t>(target)]) h->voice = -1;
            held[static_cast<size_t>(target)] = &n;
            n.voice = target;
        }
    }
};

// Zasady PlayScore z konwertera bez wiedzy o przyszlosci i bez ChannelAssigner:
// partia gra tylko na kanale swojej fali, wygrywa wyzszy i glosniejszy dzwiek.
struct ConverterRules : Base {
    void route(std::vector<Note>& notes, const Preview&, const ChannelAnalyzer&, double now) {
        std::array<Note*, MELODIC_VOICES> held{};
        for (Note& n : notes)
            if (n.voice >= 0) held[static_cast<size_t>(n.voice)] = &n;
        const auto score = [now](const Note& n) {
            return std::tuple(n.sounding ? 2 : 1, -std::max(0.0, now - n.start - 0.05), n.key, n.velocity);
        };
        for (Note& n : notes) {
            if (n.decided) continue;
            n.decided = true;
            int target = -1;
            for (const int v : voicesFor(n)) {
                const Note* h = held[static_cast<size_t>(v)];
                if (!h) { target = v; break; }
                if (target < 0 || score(*h) < score(*held[static_cast<size_t>(target)])) target = v;
            }
            if (Note* h = held[static_cast<size_t>(target)]) {
                if (score(n) < score(*h)) continue;
                h->voice = -1;
            }
            held[static_cast<size_t>(target)] = &n;
            n.voice = target;
        }
    }
};

} // namespace baseline
