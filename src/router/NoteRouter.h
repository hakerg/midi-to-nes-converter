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
//   4. podglad: kanal czeka na partie, ktora zaraz wejdzie; nuta, ktora i tak zostalaby zaraz ucieta,
//             nie zaczyna sie kosztem dluzszej
//   5. zmiana sekcji: gdy wiekszosc partii konczy naraz, nowa partia uzupelnia akord ich kanalami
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

    // Zapisuje wynik w Note::voice.
    void route(std::vector<Note>& notes, const Preview& preview, const ChannelAnalyzer& analyzer, double now) {
        observe(notes, preview.chord, analyzer, now);
        foresee(preview.later, analyzer, now);
        if (std::ranges::all_of(notes, &Note::decided))
            return;
        findSilent(notes, preview);
        plan();
        if (sectionEnded())
            completeChords();
        for (int ch = 0; ch < CHANNELS; ch++)
            place(ch, notes, preview, now);
        for (Note& n : notes)
            n.decided = true;
    }

private:
    static constexpr int CHANNELS = 16;
    static constexpr float LEGATO = 0.06f;   // s; krotsze nakladanie sie nut to legato, nie dwuglos
    static constexpr float LEGATO_STEP = 7.5f; // polton; szerszy odstep to od razu osobny glos
    static constexpr float SMOOTHING = 3.0f; // s
    static constexpr double SETTLED = 2.0;   // s; partia grajaca krocej nalezy do nowej sekcji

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
        float side = 0.0f; // > 0: dolny glos partii bywa najnizszy w utworze czesciej, niz gorny najwyzszy
        bool low = false;  // wtedy, gdy brakuje kanalow, zostaje dolny
        const Program* program = nullptr;
        double entered = -100.0; // poczatek gry po ostatniej dluzszej przerwie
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

        float highest = -1.0f, lowest = 999.0f; // skrajne wsrod nut wyraznie slyszalnych
        const auto extend = [&](const Note& n) {
            if (n.level > loudest - 12.0f) {
                highest = std::max(highest, n.pitch);
                lowest = std::min(lowest, n.pitch);
            }
        };
        for (const Note& n : notes)
            if (audible(n)) extend(n);
        for (const Note& n : upcoming)
            extend(n);
        loudestNow = loudest > -150.0f ? loudest : 0.0f;
        const float blend = std::min(1.0f, static_cast<float>(now - lastObserved) / SMOOTHING);
        lastObserved = now;
        for (int ch = 0; ch < CHANNELS; ch++) {
            Part& p = parts[static_cast<size_t>(ch)];
            if (level[static_cast<size_t>(ch)] < -150.0f)
                continue;
            const bool entering = now - p.lastVoices[0] > params.hold;
            const float a = entering ? 1.0f : blend;
            if (entering)
                p.entered = now;
            p.weight += (weightOf(level[static_cast<size_t>(ch)]) - p.weight) * a;
            p.melody += (analyzer.melody(ch) - p.melody) * a;
            p.bass += (analyzer.bass(ch) - p.bass) * a;
            const int count = std::min<int>(voicesOf(ch, notes, upcoming, now), MELODIC_VOICES);
            for (int k = 0; k < count; k++)
                p.lastVoices[static_cast<size_t>(k)] = now;
        }
        for (const Note& n : notes)
            if (!n.decided) {
                Part& p = parts[static_cast<size_t>(n.channel)];
                const bool same = doubles(n, notes);
                p.doubled += ((same ? 1.0f : 0.0f) - p.doubled) * 0.35f;
                const float side = (n.pitch <= lowest + 0.1f ? 1.0f : 0.0f) - (n.pitch >= highest - 0.1f ? 1.0f : 0.0f);
                if (side != 0.0f && !same) // dublowanie innej partii nie czyni glosu skrajnym
                    p.side += (side - p.side) * 0.15f;
                p.low = p.side > (p.low ? -0.3f : 0.3f);
            }
        this->now = now;
    }

    // Partia, ktora zaraz wejdzie, juz teraz zglasza potrzebe kanalu, wiec nikt nie zajmie go na chwile.
    void foresee(const std::vector<Note>& later, const ChannelAnalyzer& analyzer, double now) {
        std::array<int, CHANNELS> voices{};
        for (const Note& n : later) {
            const auto together = std::ranges::count_if(later, [&](const Note& o) { return o.channel == n.channel && std::abs(o.start - n.start) < 0.02; });
            int& most = voices[static_cast<size_t>(n.channel)];
            most = std::max(most, std::min<int>(static_cast<int>(together), MELODIC_VOICES));
        }
        for (int ch = 0; ch < CHANNELS; ch++) {
            Part& p = parts[static_cast<size_t>(ch)];
            if (voices[static_cast<size_t>(ch)] == 0)
                continue;
            if (now - p.lastVoices[0] > params.hold) {
                float level = -200.0f;
                for (const Note& n : later)
                    if (n.channel == ch) {
                        level = std::max(level, n.level);
                        p.program = n.program;
                        p.pitch = n.pitch;
                    }
                p.weight = weightOf(level);
                p.entered = now;
                p.melody = analyzer.melody(ch);
                p.bass = analyzer.bass(ch);
            }
            for (int k = 0; k < voices[static_cast<size_t>(ch)]; k++)
                p.lastVoices[static_cast<size_t>(k)] = now;
        }
    }

    // Partie, ktore milcza i wedlug podgladu zaraz nie wroca.
    void findSilent(const std::vector<Note>& notes, const Preview& preview) {
        silent.fill(true);
        const auto playing = [&](const Note& n) { silent[static_cast<size_t>(n.channel)] = false; };
        for (const Note& n : notes)
            if (n.sounding && !n.ending) playing(n);
        std::ranges::for_each(preview.chord, playing);
        std::ranges::for_each(preview.later, playing);
    }

    bool settled(size_t ch) const { return now - parts[ch].entered > SETTLED; }

    // Pauza jednej partii to oddech. Gdy naraz milknie kilka, wiecej niz gra dalej, skonczyla sie sekcja.
    bool sectionEnded() const {
        int stopped = 0, going = 0;
        for (size_t ch = 0; ch < parts.size(); ch++) {
            stopped += silent[ch] && now - parts[ch].lastVoices[0] < params.hold;
            going += !silent[ch] && settled(ch);
        }
        return stopped >= 3 && stopped > going;
    }

    // Kanaly zarezerwowane przez partie skonczonej sekcji dostaja brakujace glosy akordow nowych partii.
    void completeChords() {
        for (int ch = 0; ch < CHANNELS; ch++) {
            const Part& p = parts[static_cast<size_t>(ch)];
            const auto lead = std::ranges::find(lines, ch, &Line::target);
            if (lead == lines.end() || silent[static_cast<size_t>(ch)] || settled(static_cast<size_t>(ch)))
                continue;
            const int wave = waveOf(static_cast<int>(lead - lines.begin()));
            auto k = static_cast<size_t>(std::ranges::count(lines, ch, &Line::target));
            for (int v = 0; v < MELODIC_VOICES && k < MELODIC_VOICES && p.lastVoices[k] == now; v++) {
                Line& l = lines[static_cast<size_t>(v)];
                const bool idle = l.target < 0 || silent[static_cast<size_t>(l.target)];
                if (l.target == ch || !idle || waveOf(v) != wave || fit(p, v) < 0.5f || (l.note && audible(*l.note)))
                    continue;
                l.target = ch;
                k++;
            }
        }
    }

    float weightOf(float level) const { return std::exp(params.loudness * 0.0693f * (level - loudestNow)); }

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

    float importance(int ch) const { // kto z grajacych unisono zostaje: raczej ten, kto juz gral
        const Part& p = parts[static_cast<size_t>(ch)];
        const bool owner = std::ranges::any_of(lines, [ch](const Line& l) { return l.owner == ch; });
        return p.weight * (1.0f + p.melody) * (owner ? params.stick : 1.0f);
    }

    // Czy nuta gra unisono (takze z echem) z wazniejsza partia.
    bool doubles(const Note& n, const std::vector<Note>& notes) const {
        const float mine = importance(n.channel);
        return std::ranges::any_of(notes, [&](const Note& o) {
            if (o.channel == n.channel || !audible(o) || std::abs(o.pitch - n.pitch) >= 0.5f || std::abs(o.start - n.start) >= 0.2)
                return false;
            const float theirs = importance(o.channel);
            return theirs > mine || (theirs == mine && o.channel < n.channel);
        });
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

    static int waveOf(int voice) { return voice == SAW || voice == TRIANGLE ? voice : PULSE1; } // pulse obu ukladow brzmia tak samo
    static bool sameWave(int a, int b) { return waveOf(a) == waveOf(b); }

    void plan() {
        std::array<int, CHANNELS> given{}, first{};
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
                float value = p.weight * (1.0f - params.doubled * p.doubled);
                const float rest = static_cast<float>(now - p.lastVoices[static_cast<size_t>(k)]) / params.hold;
                value *= 1.0f - rest * rest; // rezerwacja kanalu w pauzie slabnie
                value *= k == 0 ? 1.0f + params.melody * p.melody + params.bass * p.bass
                                : params.second * std::pow(params.further, static_cast<float>(k - 1));
                for (int v = 0; v < MELODIC_VOICES; v++) {
                    const Line& l = lines[static_cast<size_t>(v)];
                    if (l.target >= 0)
                        continue;
                    float x = value * fit(p, v);
                    if (k > 0 && !sameWave(first[static_cast<size_t>(ch)], v)) // akord partii nie miesza fal
                        x *= params.mixed;
                    if (l.owner == ch) {
                        // Przewaga wlasciciela slabnie dopiero w dluzszej pauzie, a nie miedzy nutami.
                        const float silence = std::clamp(static_cast<float>(now - l.lastUse) / params.hold, 0.0f, 1.0f);
                        const float grip = (params.stick - 1.0f) * (1.0f - silence * silence);
                        x *= 1.0f + (k == 0 ? grip : grip * params.chordGrip); // skladnik akordu ustepuje nowej partii
                    }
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
            if (!given[static_cast<size_t>(bestPart)])
                first[static_cast<size_t>(bestPart)] = bestVoice;
            given[static_cast<size_t>(bestPart)]++;
        }
    }

    struct Candidate {
        Note* note;       // nullptr = dopiero nadejdzie
        float pitch, level, score;
        bool isNew;
    };

    void place(int ch, std::vector<Note>& notes, const Preview& preview, double now) {
        size_t room = 0;
        for (const Line& l : lines)
            room += l.target == ch;
        candidates.clear();
        bool attack = false;
        for (Note& n : notes)
            if (n.channel == ch && (!n.decided || (n.voice >= 0 && n.sounding && !n.ending && lines[static_cast<size_t>(n.voice)].target == ch))) {
                candidates.push_back({&n, n.pitch, n.level, 0.0f, !n.decided});
                attack |= !n.decided;
            }
        if (!attack || room == 0)
            return;
        for (const Note& n : preview.chord)
            if (n.channel == ch)
                candidates.push_back({nullptr, n.pitch, n.level, 0.0f, true});

        const bool chords = now - parts[static_cast<size_t>(ch)].lastVoices[1] <= params.hold;
        const auto [low, high] = std::ranges::minmax_element(candidates, {}, &Candidate::pitch);
        const float lowest = low->pitch, highest = high->pitch;
        const bool bassPart = parts[static_cast<size_t>(ch)].low;
        const float loudest = std::ranges::max(candidates, {}, &Candidate::level).level;
        for (Candidate& c : candidates) {
            const float fresh = c.isNew ? 1.0f : std::clamp(1.0f + c.note->envelope / 15.0f, 0.0f, 1.0f);
            c.score = (c.isNew ? 2.0f : 0.5f * std::exp(-c.note->age(now))) - params.quiet * (loudest - c.level);
            if (chords) { // w jednoglosie zawsze wygrywa nowa nuta
                if (c.pitch >= highest - 0.1f) c.score += (bassPart ? 1.0f : 2.5f) * fresh;
                if (c.pitch <= lowest + 0.1f) c.score += (bassPart ? 2.5f : 1.5f) * fresh;
            }
            if (!c.note)
                continue;
            const double start = c.note->start, half = start + 0.5 * (std::min(c.note->endsAt, preview.horizon) - start);
            if (!c.isNew)
                c.score += now < half - 0.01 ? params.keepHeld : 0.0f;
            else if (chords && std::ranges::any_of(preview.later, [&](const Note& n) {
                         return n.channel == ch && n.start < half && (bassPart ? n.pitch < c.pitch - 0.1f : n.pitch > c.pitch + 0.1f);
                     }))
                c.score -= params.doomed;
        }
        std::ranges::stable_sort(candidates, std::greater{}, &Candidate::score);
        if (candidates.size() > room)
            candidates.resize(room);

        std::array<bool, MELODIC_VOICES> held{};
        for (const Candidate& c : candidates)
            if (!c.isNew)
                held[static_cast<size_t>(c.note->voice)] = true;
        std::erase_if(candidates, [](const Candidate& c) { return !c.isNew; });
        std::ranges::sort(candidates, {}, &Candidate::pitch);

        // Glosy sie nie krzyzuja: nuty i kanaly ustawione wedlug wysokosci laczymy po kolei tak, zeby suma skokow byla najmniejsza.
        std::vector<int>& free = freeVoices;
        free.clear();
        for (int v = 0; v < MELODIC_VOICES; v++)
            if (lines[static_cast<size_t>(v)].target == ch && !held[static_cast<size_t>(v)])
                free.push_back(v);
        const size_t count = free.size();
        const auto last = [&](int v) {
            const Line& l = lines[static_cast<size_t>(v)];
            return l.owner == ch ? l.pitch : candidates.back().pitch - 100.0f; // nowy kanal: tylko gdy starych nie starcza
        };
        std::ranges::stable_sort(free, {}, last);
        constexpr float FAR = 1e9f;
        std::array<std::array<float, MELODIC_VOICES + 1>, MELODIC_VOICES + 1> cost; // [ile nut][ile kanalow]
        for (size_t c = 0; c <= count; c++)
            cost[0][c] = 0.0f;
        for (size_t n = 1; n <= candidates.size(); n++) {
            cost[n][0] = FAR;
            for (size_t c = 1; c <= count; c++)
                cost[n][c] = std::min(cost[n][c - 1], cost[n - 1][c - 1] + std::abs(last(free[c - 1]) - candidates[n - 1].pitch));
        }
        for (size_t n = candidates.size(), c = count; n > 0 && c > 0;) {
            if (cost[n][c] == cost[n][c - 1]) {
                c--;
                continue;
            }
            const int voice = free[--c];
            if (Note* note = candidates[--n].note) {
                Line& l = lines[static_cast<size_t>(voice)];
                if (l.note)
                    l.note->voice = -1;
                l.note = note;
                l.owner = ch;
                l.pitch = note->pitch;
                l.lastUse = now;
                note->voice = voice;
            }
        }
    }

    std::array<Line, MELODIC_VOICES> lines{};
    std::array<Part, CHANNELS> parts{};
    std::vector<Candidate> candidates;
    std::vector<int> freeVoices;
    std::array<bool, CHANNELS> silent{};
    double lastObserved = 0.0, now = 0.0;
    float loudestNow = 0.0f; // dB
};
