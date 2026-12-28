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
// na dluzej, a partia, dla ktorej kanalu nie ma, milczy w calosci zamiast wtracac pojedyncze nuty.
//   1. plan:  przy kazdym ataku wybierany jest najlepszy z wszystkich podzialow kanalow. Podzial zyskuje
//             za wage partii (melodia najwiecej, dalsze skladniki akordu mniej), a traci za kazda slyszalna
//             usterke: ucieta nute, zmiane barwy, linie, ktora milknie
//   2. wybor: gdy partia gra wiecej nut, niz ma kanalow, zostaja skrajne (melodia i bas akordu)
//   3. nuta trafia na ten z kanalow swojej partii, ktory ostatnio gral najblizej
//   4. podglad: kanal czeka na partie, ktora zaraz wejdzie
// Decyzje zapadaja tylko przy ataku. Nuta raz pominieta juz nie wchodzi, a grajaca nie zmienia kanalu.
// ============================================================================
class NoteRouter {
public:
    static constexpr int LOOKAHEAD_TICKS = 48;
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
        plan(notes, preview);
        for (int ch = 0; ch < CHANNELS; ch++)
            place(ch, notes, preview, now);
        remember(notes);
        for (Note& n : notes)
            n.decided = true;
    }

private:
    static constexpr int CHANNELS = 16;
    static constexpr float LEGATO = 0.06f;   // s; krotsze nakladanie sie nut to legato, nie dwuglos
    static constexpr double OVERLAP = 0.12;  // s; dluzsze nakladanie sie to juz na pewno dwa glosy
    static constexpr float HOLD_OUTER = 6.0f; // wiecej niz suma wszystkich premii nowej nuty wewnetrznej
    static constexpr double REST = 1.0;      // s; tak dlugo partia w pauzie wciaz wyznacza skraj utworu
    static constexpr float SMOOTHING = 3.0f; // s
    static constexpr float LINE_GAP = 1.0f;  // s; po dluzszej ciszy partia zaczyna nowa linie
    static constexpr double TOGETHER = 0.03; // s; tak blisko siebie wchodza nuty jednego akordu

    struct Line { // kanal NES
        int owner = -1;
        double lastUse = -100.0;
        float pitch = 0.0f;
        Note* note = nullptr; // co teraz gra, tylko w trakcie route()
        int target = -1;      // wlasciciel wedlug planu
    };
    struct Part { // kanal MIDI
        std::array<double, MELODIC_VOICES> lastVoices; // kiedy ostatnio gralo naraz k+1 glosow
        double lastPlayed = -100.0; // kiedy ostatnio byla slyszalna
        float weight = 0.0f, melody = 0.0f, doubled = 0.0f, pitch = 60.0f;
        float top = 0.0f, bottom = 0.0f; // skrajne glosy z ostatniej chwili, gdy bylo ja wyraznie slychac
        double lastLoud = -100.0;
        float side = 0.0f; // > 0: dolny glos partii bywa najnizszy w utworze czesciej, niz gorny najwyzszy
        bool low = false;  // wtedy, gdy brakuje kanalow, zostaje dolny
        const Program* program = nullptr;
        int wave = -1;             // na jakiej fali ostatnio grala
        double lastAttack = -100.0; // ostatni akord (albo pojedyncza nuta):
        int size = 0, heard = 0;    // ile mial nut i ile z nich zagrano
        float level = -200.0f, excess = 0.0f; // najglosniejsza z obecnych nut i to, o ile za glosno zagralby ja trojkat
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
                    parts[static_cast<size_t>(n.channel)].lastPlayed = now;
                    l.lastUse = now;
                    l.pitch = n.pitch;
                }
            }

        std::array<float, CHANNELS> level;
        level.fill(-200.0f);
        float loudest = -200.0f;
        const auto hear = [&](const Note& n) {
            const auto ch = static_cast<size_t>(n.channel);
            if (n.level > level[ch]) {
                level[ch] = parts[ch].level = n.level;
                parts[ch].excess = n.excess;
            }
            loudest = std::max(loudest, n.level);
            parts[ch].program = n.program;
        };
        for (const Note& n : notes)
            if (n.sounding) hear(n);
        for (const Note& n : upcoming)
            hear(n);

        float highest = -1.0f, lowest = 999.0f; // skrajne wsrod nut wyraznie slyszalnych, takze partii w krotkiej pauzie
        std::array<bool, CHANNELS> present{};
        const auto extend = [&](const Note& n) {
            if (n.level > loudest - 12.0f) {
                Part& p = parts[static_cast<size_t>(n.channel)];
                if (!present[static_cast<size_t>(n.channel)]) p.top = p.bottom = n.pitch;
                present[static_cast<size_t>(n.channel)] = true;
                p.top = std::max(p.top, n.pitch);
                p.bottom = std::min(p.bottom, n.pitch);
                p.lastLoud = now;
            }
        };
        for (const Note& n : notes)
            if (audible(n)) extend(n);
        for (const Note& n : upcoming)
            extend(n);
        for (const Part& p : parts)
            if (now - p.lastLoud < REST) {
                highest = std::max(highest, p.top);
                lowest = std::min(lowest, p.bottom);
            }
        loudestNow = loudest > -150.0f ? loudest : 0.0f;
        const float blend = std::min(1.0f, static_cast<float>(now - lastObserved) / SMOOTHING);
        lastObserved = now;
        for (int ch = 0; ch < CHANNELS; ch++) {
            Part& p = parts[static_cast<size_t>(ch)];
            if (level[static_cast<size_t>(ch)] < -150.0f)
                continue;
            const bool entering = now - p.lastVoices[0] > params.hold;
            const float a = entering ? 1.0f : blend;
            p.weight += (weightOf(level[static_cast<size_t>(ch)]) - p.weight) * a;
            p.melody += (analyzer.melody(ch) - p.melody) * a;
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
                        if (n.level > level) {
                            level = p.level = n.level;
                            p.excess = n.excess;
                        }
                        p.program = n.program;
                        p.pitch = n.pitch;
                    }
                p.weight = weightOf(level);
                p.melody = analyzer.melody(ch);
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
            if ((n.sounding && !n.ending) || !n.decided) playing(n);
        std::ranges::for_each(preview.chord, playing);
        std::ranges::for_each(preview.later, playing);
    }

    float weightOf(float level) const { return std::exp(params.loudness * 0.0693f * (level - loudestNow)); }

    // Ile glosow gra partia. Nakladanie sie kolejnych nut w legato to wciaz jedna linia.
    int voicesOf(int ch, const std::vector<Note>& notes, const std::vector<Note>& upcoming, double now) {
        int held = 0, fresh = 0;
        Part& p = parts[static_cast<size_t>(ch)];
        const auto attack = [&](const Note& n) {
            fresh++;
            p.pitch = fresh == 1 ? n.pitch : std::min(p.pitch, n.pitch);
        };
        for (const Note& n : upcoming)
            if (n.channel == ch) attack(n);
        for (const Note& n : notes)
            if (n.channel == ch && n.age(now) < LEGATO && audible(n)) attack(n);
        for (const Note& n : notes)
            if (n.channel == ch && n.age(now) >= LEGATO && audible(n))
                held += fresh == 0 || n.endsAt > now;
        return held + fresh;
    }

    float importance(int ch) const { // kto z grajacych unisono zostaje: raczej ten, kto juz gral
        const Part& p = parts[static_cast<size_t>(ch)];
        const bool owner = std::ranges::any_of(lines, [ch](const Line& l) { return l.owner == ch; });
        // Bas na trojkacie nikomu nie zabiera miejsca, a ten sam bas na pulse albo pile owszem.
        const bool onTriangle = p.program && p.program->wave == Wave::Triangle;
        return p.weight * (1.0f + p.melody) * (owner ? params.stick : 1.0f) * (onTriangle ? params.unisonBass : 1.0f);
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

    // Czy trzymana nuta to osobny glos, czy tylko zachodzi na nastepna nute tej samej linii (legato).
    // Glos trwa jeszcze dlugo, konczy sie razem z nowymi nutami albo dopiero po nich.
    bool holds(const Note& n, const std::vector<Note>& notes, const Preview& preview) const {
        if (!n.keyDown || n.envelope <= -12.0f) return false;
        const double end = std::min(n.endsAt, preview.horizon), left = end - now;
        if (left > OVERLAP || left > 0.3 * (end - n.start)) return true;
        return std::ranges::none_of(notes, [&](const Note& o) { return o.channel == n.channel && !o.decided && o.endsAt > n.endsAt + 0.01; });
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

    struct Demand { // sytuacja partii w chwili planowania
        int attacks = 0;            // ile nut wlasnie wchodzi
        bool top = false;           // jej jest najwyzsza z glosnych nut
        std::array<float, MELODIC_VOICES> cuts{}; // ile kosztuje przerwanie jej grajacych nut, od najtanszej
        int sounding = 0, wave = -1;
    };

    void listDemands(const std::vector<Note>& notes, const Preview& preview) {
        demands = {};
        const Note* highest = nullptr;
        const auto attack = [&](const Note& n) { demands[static_cast<size_t>(n.channel)].attacks++; };
        const auto extend = [&](const Note& n) {
            if (n.level < loudestNow - 7.0f) return;
            if (!highest || n.pitch > highest->pitch) highest = &n;
        };
        for (const Note& n : notes) {
            if (audible(n) && (n.voice >= 0 || !n.decided)) extend(n);
            if (!n.decided) attack(n);
        }
        for (const Note& n : preview.chord) {
            attack(n);
            extend(n);
        }
        if (highest && !highest->decided) demands[static_cast<size_t>(highest->channel)].top = true;
        for (int v = 0; v < MELODIC_VOICES; v++)
            if (const Note* n = lines[static_cast<size_t>(v)].note; n && audible(*n)) {
                Demand& d = demands[static_cast<size_t>(n->channel)];
                // Nuta trzymana dluzej, niz siega podglad, kosztuje pelna stawke, a puszczana wlasnie teraz prawie nic.
                const float left = static_cast<float>(std::clamp((std::min(n->endsAt, preview.horizon) - now) / (preview.horizon - now), 0.0, 1.0));
                d.cuts[static_cast<size_t>(d.sounding++)] = params.cut * left * std::clamp(1.0f + n->envelope / 15.0f, 0.0f, 1.0f);
                d.wave = waveOf(v);
            }
        for (Demand& d : demands)
            std::sort(d.cuts.begin(), d.cuts.begin() + d.sounding);
    }

    // Ile warte jest danie partii `count` kanalow danej fali (count = 0: milczy).
    float worth(int ch, int wave, int count) const {
        const Part& p = parts[static_cast<size_t>(ch)];
        const Demand& d = demands[static_cast<size_t>(ch)];
        const float needed = 1.0f - params.doubled * p.doubled;
        const bool line = now - p.lastAttack < LINE_GAP + 0.5f && p.size > 0; // przyblizenie: przerwe liczymy od ataku
        float x = 0.0f;
        const float fits = count ? fit(p, wave) : 0.0f;
        for (int k = 0; k < count; k++) {
            const float rest = std::min(1.0f, static_cast<float>(now - p.lastVoices[static_cast<size_t>(k)]) / params.hold);
            float value = (k == 0 ? 1.0f + params.melody * p.melody : params.second * std::pow(params.further, static_cast<float>(k - 1)));
            value *= 1.0f - rest * rest; // rezerwacja kanalu w pauzie slabnie
            if (p.wave == wave && k < std::max(p.heard, d.sounding)) {
                const float pause = std::clamp(static_cast<float>(now - p.lastPlayed) / params.hold, 0.0f, 1.0f);
                value *= 1.0f + (params.stick - 1.0f) * (1.0f - pause * pause) * (k == 0 ? 1.0f : params.chordGrip);
            }
            x += value * fits * needed;
        }
        if (line && d.attacks > 0) {
            if (p.heard > 0 && count == 0) x -= params.leave * needed;
            if (p.heard > 0 && count > 0 && p.wave >= 0 && p.wave != wave) x -= params.shift;
        }
        const int kept = wave == d.wave ? count : 0;
        for (int k = 0; k < d.sounding - kept; k++)
            x -= d.cuts[static_cast<size_t>(k)];
        if (count == 0)
            x -= d.top ? params.top : 0.0f;
        // Trojkat zawsze gra na pelnej glosnosci. Ciche tlo wyszloby na nim na pierwszy plan, wiec liczy sie to, co uslyszymy.
        const float overload = wave == TRIANGLE && count ? std::max(0.0f, weightOf(p.level + p.excess) - weightOf(p.level + loudness::triangleTolerance(*p.program, p.pitch))) : 0.0f;
        return x * p.weight - params.overload * overload;
    }

    // Kanaly pulse brzmia tak samo, wiec wystarczy ustalic, ile ich dostaje kazda partia, a kto pile i trojkat.
    // Stanow jest tylko 5 * 2 * 2, dlatego najlepszy podzial da sie znalezc dokladnie (jak w problemie plecakowym).
    // Akord partii nie miesza fal, wiec na pile albo trojkacie gra ona jednym glosem.
    void plan(const std::vector<Note>& notes, const Preview& preview) {
        listDemands(notes, preview);
        constexpr int PULSES = 4, STATES = (PULSES + 1) * 4;
        struct Choice { int wave = -1, count = 0; };
        std::array<float, STATES> best;
        best.fill(-1e9f);
        best[0] = 0.0f;
        std::array<std::array<Choice, STATES>, CHANNELS> choice{};
        const auto state = [](int pulses, int rest) { return pulses * 4 + rest; };
        for (int ch = 0; ch < CHANNELS; ch++) {
            const Part& p = parts[static_cast<size_t>(ch)];
            if (!p.program || silent[static_cast<size_t>(ch)] || now - p.lastVoices[0] > params.hold)
                continue;
            std::array<float, PULSES + 3> gain; // 0..4 pulse, pila, trojkat
            for (int n = 0; n <= PULSES; n++)
                gain[static_cast<size_t>(n)] = n && now - p.lastVoices[static_cast<size_t>(n - 1)] > params.hold ? -1e9f : worth(ch, PULSE1, n);
            gain[PULSES + 1] = worth(ch, SAW, 1);
            gain[PULSES + 2] = worth(ch, TRIANGLE, 1);
            std::array<float, STATES> after;
            after.fill(-1e9f);
            for (int used = 0; used <= PULSES; used++)
                for (int rest = 0; rest < 4; rest++) {
                    const float before = best[static_cast<size_t>(state(used, rest))];
                    if (before < -1e8f) continue;
                    const auto offer = [&](int s, float x, Choice c) {
                        if (before + x > after[static_cast<size_t>(s)]) {
                            after[static_cast<size_t>(s)] = before + x;
                            choice[static_cast<size_t>(ch)][static_cast<size_t>(s)] = c;
                        }
                    };
                    for (int n = 0; used + n <= PULSES; n++) offer(state(used + n, rest), gain[static_cast<size_t>(n)], {PULSE1, n});
                    if (!(rest & 1)) offer(state(used, rest | 1), gain[PULSES + 1], {SAW, 1});
                    if (!(rest & 2)) offer(state(used, rest | 2), gain[PULSES + 2], {TRIANGLE, 1});
                }
            best = after;
        }
        std::array<int, CHANNELS> pulses{};
        for (Line& l : lines)
            l.target = -1;
        int s = static_cast<int>(std::ranges::max_element(best) - best.begin());
        for (int ch = CHANNELS; ch-- > 0;) {
            const Part& p = parts[static_cast<size_t>(ch)];
            if (!p.program || silent[static_cast<size_t>(ch)] || now - p.lastVoices[0] > params.hold)
                continue;
            const Choice c = choice[static_cast<size_t>(ch)][static_cast<size_t>(s)];
            if (c.count == 0) continue;
            if (c.wave == PULSE1) {
                pulses[static_cast<size_t>(ch)] = c.count;
                s -= state(c.count, 0);
            } else {
                lines[static_cast<size_t>(c.wave)].target = ch;
                s -= c.wave == SAW ? 1 : 2;
            }
        }
        // Najpierw kanaly, na ktorych partia wlasnie gra, potem jej dotychczasowe, potem wolne, na koncu zajete przez inne.
        for (int pass = 0; pass < 4; pass++)
            for (int ch = 0; ch < CHANNELS; ch++)
                while (pulses[static_cast<size_t>(ch)] > 0) {
                    int found = -1;
                    for (int v = PULSE1; v <= VRC_PULSE2; v++) {
                        const Line& l = lines[static_cast<size_t>(v)];
                        const bool busy = l.note && audible(*l.note);
                        if (l.target >= 0 || (pass == 0 && !(busy && l.note->channel == ch)) || (pass == 1 && (busy || l.owner != ch)) || (pass == 2 && busy))
                            continue;
                        const auto better = [&](const Line& o) { // z grajacych zostaje skrajna, z wolnych najdluzej nieuzywany
                            return pass == 0 ? (parts[static_cast<size_t>(ch)].low ? l.pitch < o.pitch : l.pitch > o.pitch) : l.lastUse < o.lastUse;
                        };
                        if (found < 0 || better(lines[static_cast<size_t>(found)])) found = v;
                    }
                    if (found < 0) break;
                    lines[static_cast<size_t>(found)].target = ch;
                    pulses[static_cast<size_t>(ch)]--;
                }
    }

    // Zapamietuje, ile nut kazdego akordu zagrano: od tego zalezy, co bedzie brzmialo jak zmiana.
    void remember(const std::vector<Note>& notes) {
        for (const Note& n : notes) {
            if (n.decided) continue;
            Part& p = parts[static_cast<size_t>(n.channel)];
            if (now - p.lastAttack > TOGETHER) {
                p.size = p.heard = 0;
                p.lastAttack = now;
            }
            p.size++;
            p.heard += n.voice >= 0 || doubles(n, notes);
        }
        for (int v = 0; v < MELODIC_VOICES; v++)
            if (const Note* n = lines[static_cast<size_t>(v)].note) parts[static_cast<size_t>(n->channel)].wave = waveOf(v);
    }

    struct Candidate {
        Note* note;       // nullptr = dopiero nadejdzie
        float pitch, score;
        bool isNew;
        bool holds = false; // trzymana nuta, ktora jest osobnym glosem
    };

    void place(int ch, std::vector<Note>& notes, const Preview& preview, double now) {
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
        for (const Note& n : preview.chord)
            if (n.channel == ch)
                candidates.push_back({nullptr, n.pitch, 0.0f, true});

        const bool chords = now - parts[static_cast<size_t>(ch)].lastVoices[1] <= params.hold;
        float lowest = 999.0f, highest = -1.0f; // nuta, ktora i tak zaraz sie skonczy, nie wyznacza skraju
        for (Candidate& c : candidates) {
            c.holds = !c.isNew && holds(*c.note, notes, preview);
            if (!c.isNew && !c.holds && c.note->keyDown) continue;
            lowest = std::min(lowest, c.pitch);
            highest = std::max(highest, c.pitch);
        }
        const bool bassPart = parts[static_cast<size_t>(ch)].low;
        for (Candidate& c : candidates) {
            const float fresh = c.isNew ? 1.0f : std::clamp(1.0f + c.note->envelope / 15.0f, 0.0f, 1.0f);
            c.score = c.isNew ? 2.0f : 0.5f * std::exp(-c.note->age(now));
            const bool outer = bassPart ? c.pitch <= lowest + 0.1f : c.pitch >= highest - 0.1f;
            if (outer && c.holds)
                c.score += HOLD_OUTER; // glos, za ktorym idzie ucho, nie urywa sie dla glosu wewnetrznego
            if (chords && (c.isNew || c.holds || !c.note->keyDown)) { // w jednoglosie zawsze wygrywa nowa nuta
                if (c.pitch >= highest - 0.1f) c.score += (bassPart ? 1.0f : 2.5f) * fresh;
                if (c.pitch <= lowest + 0.1f) c.score += (bassPart ? 2.5f : 1.5f) * fresh;
            }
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
    std::array<Demand, CHANNELS> demands{};
    double lastObserved = 0.0, now = 0.0;
    float loudestNow = 0.0f; // dB
};
