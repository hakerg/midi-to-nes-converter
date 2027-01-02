#pragma once
#include "Score.h"
#include <bit>
#include <functional>
#include <numeric>
#include <ranges>
#include <set>

// ============================================================================
// Plan calego utworu: ktora nuta gra, na ktorym kanale i jak dlugo.
// ----------------------------------------------------------------------------
// Wartosc nuty przewiduje, o ile spadnie ocena AI, gdy nuty zabraknie. Zmierzone na kilku tysiacach fragmentow, z ktorych znikaly losowe
// nuty albo partie:
//   - rosnie z pierwiastkiem czasu, przez ktory nuta brzmi
//   - najwieksza jest tam, gdzie lezy melodia, czyli przy C5. Bas ma tyle samo na kazdej wysokosci
//   - druga z gory nuta akordu jest warta polowe pierwszej, trzecia jedna trzecia
//   - echo, czyli ton, ktory inna partia zagrala do pol sekundy wczesniej, jest warte polowe: inaczej mogloby grac zamiast melodii
//   - to iloczyn zagranej czesci nuty i zagranej czesci do nastepnej nuty tej linii. Nuta ucieta w polowie jest warta cwierc, wiec lepiej
//     jej nie zaczynac, gdy inna zagra cala. Gdy przerywa ja dopiero nastepna nuta linii, jak w arpeggio z pedalem, traci tylko wybrzmienie.
//     Nizsza nuta jej nie konczy: to akompaniament pod trzymana melodia
//   - nuta linii, z ktorej w poblizu gra polowa, jest warta cwierc, wiec graja raczej cale linie niz strzepy wielu. Linia to jeden glos
//     akordow partii: najwyzszy, drugi z gory i tak dalej
// Glosnosc partii nie ma znaczenia. Plan szuka najwiekszej sumy wartosci.
// ============================================================================
class Planner {
public:
    Planner(const Score& score, bool vrc6) : score(score), vrc6(vrc6), wave(score.parts.size(), Wave::Pulse), weight(score.notes.size(), 1.0), stop(score.notes.size()) {
        for (const Part& p : score.parts) low.push_back(isBass(p));
        if (const auto lowest = std::ranges::min_element(score.parts, {}, &Part::pitch); !std::ranges::contains(low, true) && lowest != score.parts.end())
            low[static_cast<size_t>(lowest - score.parts.begin())] = lowest->pitch <= LOW;
        const std::vector<bool> isBassNote = findBass();
        for (size_t i = 0; i < score.notes.size(); i++) {
            const ScoreNote& n = score.notes[i];
            const double away = (n.pitch - MELODY) / NEAR;
            whole.push_back((isBassNote[i] ? 1.0 : (FAR + std::exp2(-away * away)) / (1.0 + n.above)) * std::sqrt(static_cast<double>(n.end - n.start)) * (isEcho(i) ? 0.5 : 1.0));
            next.push_back(n.end);
        }
        for (const auto& [line, notes] : score.lines)
            for (auto i = notes.begin(); i != notes.end(); ++i)
                if (const auto o = std::find_if(i + 1, notes.end(), [&](size_t k) { return score.notes[k].pitch >= score.notes[*i].pitch; }); o != notes.end())
                    next[*i] = std::min(next[*i], score.notes[*o].start);
    }

    Plan run() {
        for (int round = 0; round < 3; round++) {
            chooseWaves();
            weighLines();
        }
        beam = 24;
        do {
            for (const Wave w : WAVES) schedule(w);
            weighLines();
        } while (silenceScraps());
        return assign();
    }

private:
    static constexpr std::array WAVES{Wave::Pulse, Wave::Saw, Wave::Triangle};
    static constexpr float MELODY = 72.0f, NEAR = 9.0f; // C5; o tyle poltonow dalej wartosc spada do polowy
    static constexpr double FAR = 1e-4;                 // najdalsza nuta tez ma wartosc, wiec nie milczy, gdy jakis kanal jest wolny
    static constexpr double LOW = 57.0;                 // srednia wysokosc partii. Wyzej gra melodie takze instrument basowy
    static constexpr double FOREIGN = 0.8;              // wartosc partii na innej fali niz jej wlasna
    static constexpr double NEARBY = 20.0;              // s: tyle linii w obie strony decyduje, czy gra
    static constexpr double SCRAP = 0.5;                // linia, z ktorej gralaby mniejsza czesc, milczy cala. Tak samo jej kolejne nuty

    const Score& score;
    const bool vrc6;
    std::vector<double> whole;  // wartosc calej nuty
    std::vector<long> next;     // koniec nuty albo poczatek nastepnej nie nizszej nuty tej samej linii, jesli jest wczesniej
    std::vector<bool> low;      // partie, ktore moga grac na trojkacie: basy, a gdy ich nie ma, najnizsza
    std::vector<Wave> wave;     // jedyna fala partii: zmiany barwy slychac
    std::vector<double> weight; // kwadrat czesci linii, ktora gra w poblizu nuty; 0 = nuta milczy
    std::vector<long> stop;     // takt, do ktorego gra nuta; jej poczatek = milczy
    size_t beam = 4;            // ile zestawow pamieta schedule(); do wyboru fal wystarczy malo

    static bool isBass(const Part& p) { return p.pitch <= LOW && (p.program->wave == Wave::Triangle || loudness::bassShift(*p.program) > 0.0f); }
    // Bas jest jeden naraz: najnizsza z nut partii basowych. Gdy te milcza dluzej, niz trwa nuta, i to przed nia i po niej, basem jest
    // najnizsza ze wszystkich.
    std::vector<bool> findBass() const {
        std::vector<bool> bass(score.notes.size());
        const auto ofBass = [this](size_t i) { return isBass(score.parts[score.notes[i].part]); };
        long last = 0;
        for (const ScoreNote& n : score.notes) last = std::max(last, n.end);
        std::vector<long> time(static_cast<size_t>(last) + 1); // ile taktow dotad gral bas
        for (size_t i = 0; i < score.notes.size(); i++)
            if (ofBass(i)) std::fill(time.begin() + score.notes[i].start + 1, time.begin() + score.notes[i].end + 1, 1);
        std::partial_sum(time.begin(), time.end(), time.begin());
        if (!time.back()) return bass;
        const auto rests = [&](const ScoreNote& n) {
            const long length = n.end - n.start;
            return time[static_cast<size_t>(std::min(last, n.end + length))] == time[static_cast<size_t>(std::max(0l, n.start - length))];
        };
        std::vector<size_t> now;
        const auto pitch = [this](size_t i) { return score.notes[i].pitch; };
        for (size_t i = 0; i < score.notes.size();) {
            const long start = score.notes[i].start;
            std::erase_if(now, [&](size_t k) { return score.notes[k].end <= start; });
            for (; i < score.notes.size() && score.notes[i].start == start; i++) now.push_back(i);
            auto basses = now | std::views::filter(ofBass);
            if (!basses.empty()) bass[*std::ranges::min_element(basses, {}, pitch)] = true;
            else if (const size_t n = *std::ranges::min_element(now, {}, pitch); pitch(n) <= LOW && rests(score.notes[n])) bass[n] = true;
        }
        return bass;
    }

    bool isEcho(size_t i) const {
        const ScoreNote& n = score.notes[i];
        for (size_t k = i; k-- > 0 && score.notes[k].start >= n.start - score.tickRate / 2;)
            if (const ScoreNote& o = score.notes[k]; o.part != n.part && o.start < n.start - score.chord && std::abs(o.pitch - n.pitch) < 0.5f) return true;
        return false;
    }

    size_t room(Wave w) const { return w == Wave::Pulse ? (vrc6 ? 4 : 2) : w == Wave::Saw ? vrc6 : 1; }
    bool mayPlay(size_t part, Wave w) const { return room(w) && (w != Wave::Triangle || low[part]); }
    double suits(size_t part, Wave w) const {
        const Wave own = low[part] ? Wave::Triangle : score.parts[part].program->wave == Wave::Saw && vrc6 ? Wave::Saw : Wave::Pulse;
        return w == own ? 1.0 : FOREIGN;
    }

    static double part(long start, long to, long end) { return static_cast<double>(std::min(to, end) - start) / static_cast<double>(end - start); }
    double heard(size_t i, long to) const { return part(score.notes[i].start, to, next[i]); } // jaka czesc nuty slychac przed nastepna nuta linii
    double plays(size_t i, long to) const { return part(score.notes[i].start, to, score.notes[i].end) * heard(i, to); }
    double value(size_t i, long to) const {
        const size_t p = score.notes[i].part;
        return whole[i] * weight[i] * suits(p, wave[p]) * plays(i, to);
    }
    // Czy cos wlasnie zamilklo; inne linie dostaja jego miejsce. Jedna ucieta nuta gra dalej: bez niej melodia mialaby dziure.
    bool silenceScraps() {
        bool any = false;
        for (double& w : weight)
            if (w > 0.0 && w < SCRAP * SCRAP) w = 0.0, any = true;
        const auto silence = [&](size_t i) { if (weight[i] > 0.0 && heard(i, stop[i]) > 0.0) weight[i] = 0.0, any = true; };
        for (const auto& [line, notes] : score.lines)
            for (size_t k = 1; k < notes.size(); k++)
                if (heard(notes[k - 1], stop[notes[k - 1]]) < SCRAP && heard(notes[k], stop[notes[k]]) < SCRAP) silence(notes[k - 1]), silence(notes[k]);
        return any;
    }
    void weighLines() {
        const long nearby = std::lround(NEARBY * score.tickRate);
        for (const auto& [line, notes] : score.lines) {
            double played = 0.0, all = 0.0;
            const auto add = [&](size_t i, double sign) {
                played += sign * whole[i] * plays(i, stop[i]), all += sign * whole[i];
            };
            size_t from = 0, to = 0;
            for (const size_t i : notes) {
                for (; to < notes.size() && score.notes[notes[to]].start <= score.notes[i].start + nearby; to++) add(notes[to], 1.0);
                for (; score.notes[notes[from]].start < score.notes[i].start - nearby; from++) add(notes[from], -1.0);
                const double share = std::max(0.01, played / all);
                if (weight[i] > 0.0) weight[i] = share * share;
            }
        }
    }

    // Najlepszy rozklad nut partii z fala `w` na jej rownych kanalach. Idzie od akordu do akordu i pamieta najlepsze zestawy
    // nut, ktore moga teraz brzmiec. Gdy brakuje miejsca, ktoras milknie albo nie wchodzi; rozwaza te, ktorych strata jest najmniejsza.
    // Zwraca sume wartosci i ustala `stop`.
    double schedule(Wave w) {
        constexpr size_t CHOICES = 3; // o tyle nut wiecej rozwaza, niz musi zamilknac
        using Held = std::array<int, PULSES>; // indeksy nut, rosnaco; -1 = wolne miejsce
        constexpr Held NOTHING{-1, -1, -1, -1};
        struct State { Held held; double value; size_t from; };
        struct Loss { double value; int note; };
        std::vector<State> history{{NOTHING, 0.0, 0}}, next;
        std::vector<size_t> steps{0}; // gdzie w `history` zaczynaja sie zestawy kolejnych akordow
        std::vector<Loss> loss;
        std::vector<long> times;
        for (size_t at = 0; at < score.notes.size();) {
            const long now = score.notes[at].start;
            std::vector<size_t> entering;
            for (; at < score.notes.size() && score.notes[at].start <= now + score.chord; at++)
                if (wave[score.notes[at].part] == w) {
                    stop[at] = score.notes[at].start;
                    if (weight[at] > 0.0) entering.push_back(at);
                }
            if (entering.empty()) continue;
            next.clear();
            for (size_t s = steps.back(); s < history.size(); s++) {
                State state{NOTHING, history[s].value, s};
                loss.clear();
                for (const int i : history[s].held)
                    if (i >= 0 && score.notes[static_cast<size_t>(i)].end > now) loss.push_back({value(static_cast<size_t>(i), score.notes[static_cast<size_t>(i)].end) - value(static_cast<size_t>(i), now), i});
                for (const size_t i : entering) loss.push_back({value(i, score.notes[i].end), static_cast<int>(i)}), state.value += loss.back().value;
                std::ranges::sort(loss, {}, &Loss::value);
                const size_t out = loss.size() > room(w) ? loss.size() - room(w) : 0, sure = out > CHOICES ? out - CHOICES : 0;
                for (size_t k = 0; k < sure; k++) state.value -= loss[k].value;
                const size_t open = std::min(loss.size() - sure, out - sure + CHOICES);
                for (unsigned silent = 0; silent < 1u << open; silent++) {
                    if (static_cast<size_t>(std::popcount(silent)) != out - sure) continue;
                    State to = state;
                    size_t n = 0;
                    for (size_t k = sure; k < loss.size(); k++)
                        if (k - sure < open && silent >> (k - sure) & 1) to.value -= loss[k].value;
                        else to.held[n++] = loss[k].note;
                    std::ranges::sort(to.held);
                    const auto same = std::ranges::find(next, to.held, &State::held);
                    if (same == next.end()) next.push_back(to);
                    else if (same->value < to.value) *same = to;
                }
            }
            if (next.size() > beam) {
                std::ranges::nth_element(next, next.begin() + static_cast<std::ptrdiff_t>(beam), std::greater{}, &State::value);
                next.resize(beam);
            }
            steps.push_back(history.size()), times.push_back(now);
            history.insert(history.end(), next.begin(), next.end());
        }
        // Od konca: nuta gra, poki jest w zestawie, a milknie przy pierwszym akordzie, przy ktorym jej nie ma.
        size_t s = static_cast<size_t>(std::ranges::max_element(history.begin() + static_cast<std::ptrdiff_t>(steps.back()), history.end(), {}, &State::value) - history.begin());
        const double sum = history[s].value;
        for (size_t t = times.size(); t-- > 0; s = history[s].from)
            for (const int i : history[s].held)
                if (const size_t n = static_cast<size_t>(i); i >= 0 && stop[n] == score.notes[n].start)
                    stop[n] = t + 1 < times.size() ? std::min(score.notes[n].end, times[t + 1]) : score.notes[n].end;
        return sum;
    }

    // Zaczynaja wszystkie partie na pulse, a potem kazda przechodzi na inna fale, jesli caly utwor na tym zyska.
    void chooseWaves() {
        std::map<Wave, double> sum;
        for (const Wave w : WAVES) sum[w] = schedule(w);
        for (bool better = true; better;) {
            better = false;
            for (size_t p = 0; p < score.parts.size(); p++)
                for (const Wave w : WAVES) {
                    const Wave from = wave[p];
                    if (w == from || !mayPlay(p, w)) continue;
                    wave[p] = w;
                    const double without = schedule(from), with = schedule(w);
                    if (without + with > (sum[from] + sum[w]) * (1.0 + 1e-6)) sum[from] = without, sum[w] = with, better = true;
                    else wave[p] = from;
                }
        }
        for (const Wave w : WAVES) schedule(w);
    }

    // Partie, ktore graja razem na pulse, dostaja rozne szerokosci: kazda, od tej, ktora gra najdluzej, te, z ktora najkrocej sie nalozy.
    // Wysokie partie wola najwezszy pulse, a reszta 1/4. Partia ma jedna szerokosc przez caly utwor: zmiany slychac.
    std::vector<int> chooseWidths() const {
        constexpr std::array WIDTHS{NARROW, QUARTER, HALF};
        const size_t parts = score.parts.size();
        struct Edge { long time; size_t part; int change; };
        std::vector<Edge> edges;
        for (size_t i = 0; i < score.notes.size(); i++)
            if (const ScoreNote& n = score.notes[i]; wave[n.part] == Wave::Pulse && stop[i] > n.start) edges.push_back({n.start, n.part, 1}), edges.push_back({stop[i], n.part, -1});
        std::ranges::sort(edges, {}, &Edge::time);
        std::map<std::vector<int>, double> mixes; // ile kanalow zajmuje kazda partia i jak dlugo trwa taki stan
        std::vector<int> now(parts);
        for (size_t e = 0; e + 1 < edges.size(); e++) {
            now[edges[e].part] += edges[e].change;
            if (edges[e + 1].time > edges[e].time) mixes[now] += static_cast<double>(edges[e + 1].time - edges[e].time);
        }
        std::vector<std::vector<double>> with(parts, std::vector<double>(parts)); // czas razem; na przekatnej czas samej partii
        for (const auto& [mix, time] : mixes)
            for (size_t a = 0; a < parts; a++)
                for (size_t b = 0; mix[a] && b < parts; b++)
                    if (mix[b]) with[a][b] += time;
        std::vector<size_t> order;
        for (size_t p = 0; p < parts; p++)
            if (with[p][p] > 0.0) order.push_back(p);
        std::ranges::stable_sort(order, std::greater{}, [&](size_t p) { return with[p][p]; });

        std::vector<int> width(parts);
        for (const size_t p : order) {
            std::array cost{-0.5 * (score.parts[p].pitch - 66.0) / 12.0, -0.3, 0.0};
            for (size_t w = 0; w < WIDTHS.size(); w++)
                for (const size_t o : order)
                    if (width[o] == WIDTHS[w]) cost[w] += with[p][o] / with[p][p];
            width[p] = WIDTHS[static_cast<size_t>(std::ranges::min_element(cost) - cost.begin())];
        }
        if (!vrc6) return width;
        // Szerokosci samego VRC6 dostaja partie, ktore zmieszcza sie razem na jego dwoch pulse. Inaczej ich nuty zmienialyby szerokosc na 2A03.
        // Kanaly z tym samym instrumentem slychac jako jedna linie, wiec dostaja je razem albo wcale.
        std::set<size_t> full;
        for (const size_t p : order) {
            if (width[p] == NARROW || full.contains(p)) continue;
            std::set<size_t> wider = full;
            for (const size_t o : order)
                if (score.parts[o].program == score.parts[p].program && width[o] == width[p]) wider.insert(o);
            double all = 0.0, crowded = 0.0;
            for (const auto& [mix, time] : mixes) {
                const int channels = std::accumulate(wider.begin(), wider.end(), 0, [&](int sum, size_t o) { return sum + mix[o]; });
                all += channels > 0 ? time : 0.0, crowded += channels > 2 ? time : 0.0;
            }
            if (crowded <= 0.001 * all) full = std::move(wider);
        }
        for (const size_t p : full) width[p] = width[p] == QUARTER ? FULL_QUARTER : FULL_HALF;
        return width;
    }

    static float lowest(int voice) {
        const bool wide = voice == VRC_PULSE1 || voice == VRC_PULSE2 || voice == SAW; // 12 bitow okresu
        return NesChip::lowestPitch(voice == TRIANGLE ? 32 : voice == SAW ? 14 : 16, wide ? 0xFFF : 0x7FF);
    }

    Plan assign() const {
        constexpr float DEEP = 57.0f; // ponizej lepszy jest pulse VRC6: siega oktawe nizej i ma dokladniejszy strojnik
        const std::vector<int> width = chooseWidths();
        Plan plan{.isMt32 = score.isMt32, .notes = {}};
        std::array<long, MELODIC_VOICES> busy{}; // do kiedy
        for (size_t i = 0; i < score.notes.size(); i++) {
            const ScoreNote& n = score.notes[i];
            if (stop[i] == n.start) continue;
            const float octave = loudness::bassShift(*score.parts[n.part].program), pitch = n.pitch + octave;
            int voice = wave[n.part] == Wave::Saw ? SAW : TRIANGLE;
            if (wave[n.part] == Wave::Pulse) {
                const bool needsVrc6 = vrc6 && (width[n.part] == FULL_QUARTER || width[n.part] == FULL_HALF || pitch < DEEP);
                const std::array order = needsVrc6 ? std::array{VRC_PULSE1, VRC_PULSE2, PULSE1, PULSE2} : std::array{PULSE1, PULSE2, VRC_PULSE1, VRC_PULSE2};
                voice = *std::ranges::find_if(order, [&](int v) { return busy[static_cast<size_t>(v)] <= n.start; });
            }
            busy[static_cast<size_t>(voice)] = stop[i];
            plan.notes.resize(std::max(plan.notes.size(), static_cast<size_t>(n.id)));
            plan.notes[static_cast<size_t>(n.id) - 1] = {voice, width[n.part], static_cast<int>(octave) + (pitch < lowest(voice) ? 12 : 0)};
        }
        return plan;
    }
};

inline Plan makePlan(const MidiFile& file, bool vrc6, double tickRate) {
    const Score score = readScore(file, tickRate);
    return Planner(score, vrc6).run();
}
