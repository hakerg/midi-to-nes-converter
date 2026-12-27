#pragma once
#include "ChannelAnalyzer.h"
#include "Note.h"
#include "RouterParams.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

enum VoiceId { PULSE1, PULSE2, VRC_PULSE1, VRC_PULSE2, SAW, TRIANGLE, MELODIC_VOICES };

// ============================================================================
// Rozdziela kanaly NES miedzy partie (kanaly MIDI), a nie miedzy pojedyncze nuty.
// ----------------------------------------------------------------------------
// Sluch laczy w melodie dzwieki o tej samej barwie i bliskiej wysokosci. Dlatego partia dostaje kanal
// na wlasnosc i trzyma go takze w pauzach, a kolejne nuty jednej linii graja na tym samym kanale.
// Partia, dla ktorej kanalu nie ma, milczy w calosci zamiast wtracac pojedyncze nuty.
//   1. plan:  kazda partia zglasza tyle glosow, ile gra naraz; glosy dostaja kanaly od najcenniejszego,
//             przy czym pierwszy glos kazdej partii liczy sie bardziej niz dalsze skladniki akordow
//   2. wybor: gdy partia gra wiecej nut, niz ma kanalow, zostaja skrajne (melodia i bas akordu)
//   3. nuta trafia na ten z kanalow swojej partii, ktory ostatnio gral najblizej
// Decyzje zapadaja tylko przy ataku. Nuta raz pominieta juz nie wchodzi, a grajaca nie zmienia kanalu.
// ============================================================================
class NoteRouter {
public:
    RouterParams params;

    void reset() {
        lines = {};
        parts = {};
        lastObserved = 0.0;
    }

    // Zapisuje wynik w Note::voice. `upcoming`: nuty, ktore wejda w ciagu kilkunastu ms (reszta akordu).
    void route(std::vector<Note>& notes, const std::vector<Note>& upcoming, const ChannelAnalyzer& analyzer, double now) {
        observe(notes, upcoming, analyzer, now);
        if (std::ranges::all_of(notes, &Note::decided))
            return;
        plan();
        for (int ch = 0; ch < CHANNELS; ch++)
            place(ch, notes, upcoming, analyzer, now);
        for (Note& n : notes)
            n.decided = true;
    }

private:
    static constexpr int CHANNELS = 16;
    static constexpr float LEGATO = 0.06f;   // s; krotsze nakladanie sie nut to legato, nie dwuglos
    static constexpr float LEGATO_STEP = 7.5f; // polton; szerszy odstep to od razu osobny glos
    static constexpr float SMOOTHING = 1.0f; // s

    struct Line { // kanal NES
        int owner = -1;
        double lastUse = -100.0;
        float pitch = 0.0f;
        Note* note = nullptr; // co teraz gra, tylko w trakcie route()
        int target = -1;      // wlasciciel wedlug planu
    };
    struct Part { // kanal MIDI
        std::array<double, MELODIC_VOICES> lastVoices; // kiedy ostatnio gralo naraz k+1 glosow
        float weight = 0.0f, melody = 0.0f, bass = 0.0f, doubled = 0.0f, pitch = 60.0f;
        const Program* program = nullptr;
        Part() { lastVoices.fill(-100.0); }
    };

    static bool audible(const Note& n) { return n.sounding && !n.ending && n.envelope > -15.0f; }

    void observe(std::vector<Note>& notes, const std::vector<Note>& upcoming, const ChannelAnalyzer& analyzer, double now) {
        for (Line& l : lines)
            l.note = nullptr;
        for (Note& n : notes)
            if (n.voice >= 0) {
                Line& l = lines[static_cast<size_t>(n.voice)];
                l.note = &n;
                if (n.sounding) {
                    l.lastUse = now;
                    l.pitch = n.pitch;
                }
            }

        std::array<float, CHANNELS> level;
        level.fill(-200.0f);
        float loudest = -200.0f;
        const auto hear = [&](const Note& n) {
            const auto ch = static_cast<size_t>(n.channel);
            level[ch] = std::max(level[ch], n.level);
            loudest = std::max(loudest, n.level);
            parts[ch].program = n.program;
        };
        for (const Note& n : notes)
            if (n.sounding) hear(n);
        for (const Note& n : upcoming)
            hear(n);

        const float blend = std::min(1.0f, static_cast<float>(now - lastObserved) / SMOOTHING);
        lastObserved = now;
        for (int ch = 0; ch < CHANNELS; ch++) {
            Part& p = parts[static_cast<size_t>(ch)];
            if (level[static_cast<size_t>(ch)] < -150.0f)
                continue;
            const bool entering = now - p.lastVoices[0] > params.hold;
            const float a = entering ? 1.0f : blend;
            p.weight += (std::exp(params.loudness * 0.0693f * (level[static_cast<size_t>(ch)] - loudest)) - p.weight) * a;
            p.melody += (analyzer.melody(ch) - p.melody) * a;
            p.bass += (analyzer.bass(ch) - p.bass) * a;
            const int count = std::min<int>(voicesOf(ch, notes, upcoming, now), MELODIC_VOICES);
            for (int k = 0; k < count; k++)
                p.lastVoices[static_cast<size_t>(k)] = now;
        }
        for (const Note& n : notes)
            if (!n.decided) hearDoubling(n, notes);
        this->now = now;
    }

    // Ile glosow gra partia. Nakladanie sie kolejnych nut w legato to wciaz jedna linia.
    int voicesOf(int ch, const std::vector<Note>& notes, const std::vector<Note>& upcoming, double now) {
        int held = 0, fresh = 0;
        float freshPitch = 0.0f;
        Part& p = parts[static_cast<size_t>(ch)];
        const auto attack = [&](const Note& n) {
            fresh++;
            freshPitch = n.pitch;
            p.pitch = fresh == 1 ? n.pitch : std::min(p.pitch, n.pitch);
        };
        for (const Note& n : upcoming)
            if (n.channel == ch) attack(n);
        for (const Note& n : notes)
            if (n.channel == ch && n.age(now) < LEGATO && audible(n)) attack(n);
        for (const Note& n : notes)
            if (n.channel == ch && n.age(now) >= LEGATO && audible(n))
                held += fresh == 0 || std::abs(n.pitch - freshPitch) > LEGATO_STEP || held > 0;
        return held + fresh;
    }

    void hearDoubling(const Note& n, const std::vector<Note>& notes) {
        Part& p = parts[static_cast<size_t>(n.channel)];
        bool same = false;
        for (const Note& o : notes) {
            const Part& other = parts[static_cast<size_t>(o.channel)];
            const float mine = p.weight * (1.0f + p.melody), theirs = other.weight * (1.0f + other.melody);
            if (o.channel != n.channel && audible(o) && std::abs(o.pitch - n.pitch) < 0.5f && std::abs(o.start - n.start) < 0.2 && // takze echo
               
                (theirs > mine || (theirs == mine && o.channel < n.channel)))
                same = true;
        }
        p.doubled += ((same ? 1.0f : 0.0f) - p.doubled) * 0.35f;
    }

    float fit(const Part& p, int voice) const {
        const Wave wave = p.program->wave;
        if (voice == TRIANGLE) // nie umie gasnac, wiec nie zagra np. fortepianu
            return wave == Wave::Triangle ? 1.0f : !p.program->sustains() ? 0.0f : params.otherWave * (p.pitch < 60.0f ? 1.0f : 0.4f);
        if (voice == SAW)
            return wave == Wave::Saw ? 1.0f : params.otherWave;
        if (voice <= PULSE2 && p.pitch < 33.0f) // 11-bitowy okres nie siega nizej
            return 0.05f;
        return wave == Wave::Pulse ? 1.0f : params.otherWave;
    }

    void plan() {
        std::array<int, CHANNELS> given{};
        for (Line& l : lines)
            l.target = -1;
        for (int step = 0; step < MELODIC_VOICES; step++) {
            float best = 0.0f;
            int bestPart = -1, bestVoice = -1;
            for (int ch = 0; ch < CHANNELS; ch++) {
                const Part& p = parts[static_cast<size_t>(ch)];
                const int k = given[static_cast<size_t>(ch)];
                if (!p.program || k >= MELODIC_VOICES || now - p.lastVoices[static_cast<size_t>(k)] > params.hold)
                    continue;
                // Im dluzej partia milczy, tym latwiej oddaje kanal.
                const float silence = static_cast<float>(now - p.lastVoices[static_cast<size_t>(k)]) / params.hold;
                float value = p.weight * (1.0f - params.doubled * p.doubled) * (1.0f - silence);
                value *= k == 0 ? 1.0f + params.melody * p.melody + params.bass * p.bass
                                : params.second * std::pow(params.further, static_cast<float>(k - 1));
                for (int v = 0; v < MELODIC_VOICES; v++) {
                    const Line& l = lines[static_cast<size_t>(v)];
                    if (l.target >= 0)
                        continue;
                    float x = value * fit(p, v);
                    if (l.owner == ch)
                        x *= params.stick * (l.note && audible(*l.note) ? params.cut : 1.0f);
                    if (x > best) {
                        best = x;
                        bestPart = ch;
                        bestVoice = v;
                    }
                }
            }
            if (bestPart < 0)
                break;
            lines[static_cast<size_t>(bestVoice)].target = bestPart;
            given[static_cast<size_t>(bestPart)]++;
        }
    }

    struct Candidate {
        Note* note;       // nullptr = dopiero nadejdzie
        float pitch, score;
        bool isNew;
    };

    void place(int ch, std::vector<Note>& notes, const std::vector<Note>& upcoming, const ChannelAnalyzer& analyzer, double now) {
        size_t room = 0;
        for (const Line& l : lines)
            room += l.target == ch;
        candidates.clear();
        bool attack = false;
        for (Note& n : notes)
            if (n.channel == ch && (!n.decided || (n.voice >= 0 && n.sounding && !n.ending && lines[static_cast<size_t>(n.voice)].target == ch))) {
                candidates.push_back({&n, n.pitch, 0.0f, !n.decided});
                attack |= !n.decided;
            }
        if (!attack || room == 0)
            return;
        for (const Note& n : upcoming)
            if (n.channel == ch)
                candidates.push_back({nullptr, n.pitch, 0.0f, true});

        const bool chords = now - parts[static_cast<size_t>(ch)].lastVoices[1] <= params.hold;
        const auto [low, high] = std::ranges::minmax_element(candidates, {}, &Candidate::pitch);
        const float lowest = low->pitch, highest = high->pitch;
        const bool bassPart = analyzer.bass(ch) > 0.5f;
        for (Candidate& c : candidates) {
            const float fresh = c.isNew ? 1.0f : std::clamp(1.0f + c.note->envelope / 15.0f, 0.0f, 1.0f);
            c.score = c.isNew ? 2.0f : 0.5f * std::exp(-c.note->age(now));
            if (chords) { // w jednoglosie zawsze wygrywa nowa nuta
                if (c.pitch >= highest - 0.1f) c.score += (bassPart ? 1.0f : 2.5f) * fresh;
                if (c.pitch <= lowest + 0.1f) c.score += (bassPart ? 2.5f : 1.5f) * fresh;
            }
        }
        std::ranges::stable_sort(candidates, std::greater{}, &Candidate::score);
        if (candidates.size() > room)
            candidates.resize(room);

        std::array<bool, MELODIC_VOICES> taken{};
        for (const Candidate& c : candidates)
            if (!c.isNew)
                taken[static_cast<size_t>(c.note->voice)] = true;
        std::erase_if(candidates, [](const Candidate& c) { return !c.isNew; });
        while (!candidates.empty()) {
            float best = 1e9f;
            size_t which = 0;
            int voice = -1;
            for (size_t i = 0; i < candidates.size(); i++)
                for (int v = 0; v < MELODIC_VOICES; v++) {
                    const Line& l = lines[static_cast<size_t>(v)];
                    if (l.target != ch || taken[static_cast<size_t>(v)])
                        continue;
                    const float distance = l.owner == ch ? std::abs(l.pitch - candidates[i].pitch) : 24.0f;
                    const float cost = distance + 30.0f * (1.0f - fit(parts[static_cast<size_t>(ch)], v));
                    if (cost < best) {
                        best = cost;
                        which = i;
                        voice = v;
                    }
                }
            if (voice < 0)
                break;
            taken[static_cast<size_t>(voice)] = true;
            if (Note* n = candidates[which].note) {
                Line& l = lines[static_cast<size_t>(voice)];
                if (l.note)
                    l.note->voice = -1;
                l.note = n;
                l.owner = ch;
                l.pitch = n->pitch;
                l.lastUse = now;
                n->voice = voice;
            }
            candidates.erase(candidates.begin() + static_cast<ptrdiff_t>(which));
        }
    }

    std::array<Line, MELODIC_VOICES> lines{};
    std::array<Part, CHANNELS> parts{};
    std::vector<Candidate> candidates;
    double lastObserved = 0.0, now = 0.0;
};
