#pragma once
#include "Trace.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <string_view>

// ============================================================================
// Liczy slyszalne usterki na minute w tym, co graja kanaly NES. 0 = brzmi czysto.
// ----------------------------------------------------------------------------
// Nie nagradza liczby zagranych nut ani podobienstwa do oryginalu: partia pominieta w calosci to nie usterka.
//   barwa     - linia zmienia fale albo wypelnienie miedzy kolejnymi nutami
//   migotanie - linia raz gra, raz milknie, choc w MIDI trwa bez przerwy
//   wtracenia - samotna nuta partii, ktora przed nia i po niej milczy, choc w MIDI gra
//               (na ktorym z kanalow pulse gra nuta, nie slychac: brzmia tak samo)
//   uciete    - nuta przerwana przed polowa, choc w MIDI jeszcze trwa
//   spoznione - nuta wchodzi po ataku
//   melodia   - brak nuty najwyzszej i jednej z najglosniejszych w calym utworze w tej chwili
//   bas       - brak najnizszej
//   akord     - z dwoch kolejnych akordow partii, w MIDI rownie licznych, jeden gra mniej glosow niz drugi
//   sciezka   - brak nuty z partii podpisanej w pliku jako melodia (tylko utwory z etykieta)
//   pustka    - glosna nuta pominieta, choc przez wiekszosc jej trwania milczal kanal pulse
//   zaglosno  - ciche tlo na trojkacie, ktory gra je na pelnej glosnosci (dluga nuta liczy sie wiecej)
// Osobno (Lead) liczy melodie prowadzaca: tu kazda usterka to 1, bo jedna potrafi zepsuc caly utwor.
//   ucieta    - nuta milknie wczesniej niz w MIDI, a nie przejela jej nastepna nuta melodii
//   brak      - nuty nie ma, choc sasiednia nuta melodii zabrzmiala
//   barwa     - zmiana fali miedzy kolejnymi nutami
// Melodie prowadzaca ustala z samych nut i z wiedzy o calym utworze (findLead), niezaleznie od routera.
// Linia = najwyzszy albo najnizszy glos kanalu MIDI. Usterka wazy tyle, ile glosnosc nuty wzgledem najglosniejszej w poblizu.
// ============================================================================
struct Faults {
    enum Kind { Timbre, Flicker, Foreign, Cut, Late, Melody, Bass, Chord, Track, Empty, Overload, KINDS };
    static constexpr std::array<std::string_view, KINDS> NAMES = {"barwa", "migotanie", "wtracenia", "uciete", "spoznione",
                                                                  "melodia", "bas", "akord", "sciezka", "pustka", "zaglosno"};
    static constexpr double EMPTY_WEIGHT = 0.3; // cisza razi mniej niz blad, ale bez tej kary oplacaloby sie grac malo
    std::array<double, KINDS> perMinute{};
    struct Lead { double cut = 0.0, missing = 0.0, wave = 0.0; double total() const { return cut + missing + wave; } } lead;
    struct Spot { char kind; double time; int channel, key; };
    std::vector<Spot> spots; // gdzie sa usterki melodii prowadzacej: u = ucieta, b = brak, f = fala
    double leadRight = 0.0; // jak czesto rozpoznana melodia to partia podpisana w pliku
    double voices = 0.0; // srednia liczba grajacych kanalow

    double total() const {
        double sum = 0.0;
        for (const double x : perMinute) sum += x;
        return sum;
    }

    Faults() = default;

    explicit Faults(const Trace& trace, int melodyChannel = -1) : N(trace.notes) {
        if (N.empty()) return;
        std::map<int, size_t> index;
        for (size_t i = 0; i < N.size(); i++) index[N[i].id] = i;
        std::vector<Trace::Segment> V;
        for (Trace::Segment s : trace.segments)
            if (const auto it = index.find(s.note); it != index.end()) {
                s.note = static_cast<int>(it->second);
                V.push_back(s);
            }
        findWeights();
        findPlayed(V);
        parts();
        outline(melodyChannel);
        emptiness(V);
        findLead(melodyChannel);
        double end = 0.0, sounding = 0.0;
        for (const auto& n : N) end = std::max(end, n.end);
        for (const double d : duration) sounding += d;
        for (double& x : perMinute) x /= end / 60.0;
        for (double* x : {&lead.cut, &lead.missing, &lead.wave}) *x /= end / 60.0;
        voices = sounding / end;
        N = {};
    }

private:
    std::vector<Trace::PlayedNote> N;
    std::vector<double> weight, first, duration; // first < 0 = nuta pominieta
    std::vector<int> tone;
    std::map<int, std::vector<double>> attacks; // klawisz -> ataki zagranych nut
    std::map<int, std::vector<size_t>> byKey;   // klawisz -> zagrane nuty

    static double distance(int a, int b) { return a == b ? 0.0 : a > 7 || b > 7 ? 1.0 : std::min(1.0, std::abs(a - b) / 4.0); }
    double length(size_t i) const { return N[i].end - N[i].start; }
    bool played(size_t i) const { return first[i] >= 0.0; }
    void fault(Kind k, size_t i, double x = 1.0) { perMinute[k] += weight[i] * x; }

    // Nuta slyszana dzieki unisonowi w innej partii nie jest ani zagrana, ani brakujaca.
    bool covered(size_t i) const {
        const auto it = attacks.find(N[i].key);
        if (played(i) || it == attacks.end()) return false;
        const auto a = std::ranges::lower_bound(it->second, N[i].start - 0.2);
        return a != it->second.end() && *a < N[i].start + 0.2;
    }
    bool heard(size_t i) const { return played(i) || covered(i); }
    // Unisono na innej fali nie zakrywa przerwy: gdy trojkat raz wzmacnia bas, a raz nie, bas slychac na przemian w dwoch barwach.
    bool hidden(size_t missing, size_t neighbour) const {
        if (!covered(missing)) return false;
        const auto wave = [](int t) { return std::max(t, 7); };
        for (const size_t j : byKey.at(N[missing].key))
            if (std::abs(N[j].start - N[missing].start) < 0.2 && wave(tone[j]) == wave(tone[neighbour])) return true;
        return false;
    }

    void findWeights() {
        double end = 0.0;
        for (const auto& n : N) end = std::max(end, n.end);
        std::vector<float> loudest(static_cast<size_t>(end) + 3, -99.0f); // sekunda t pod indeksem t + 1
        for (const auto& n : N)
            for (size_t t = static_cast<size_t>(n.start); t <= static_cast<size_t>(n.end); t++) loudest[t + 1] = std::max(loudest[t + 1], n.level);
        for (const auto& n : N) {
            const auto t = static_cast<size_t>(n.start);
            weight.push_back(std::exp2((n.level - std::max({loudest[t], loudest[t + 1], loudest[t + 2]})) / 10.0));
        }
    }

    void findPlayed(const std::vector<Trace::Segment>& V) {
        first.assign(N.size(), -1.0);
        duration.assign(N.size(), 0.0);
        tone.assign(N.size(), -1);
        for (const auto& s : V) {
            if (s.amplitude <= 0.0f) continue;
            const auto i = static_cast<size_t>(s.note);
            if (first[i] < 0.0) first[i] = s.start;
            duration[i] += std::min(s.end, std::max(N[i].end, s.start)) - s.start;
            if (tone[i] >= 0 && tone[i] != s.timbre) fault(Timbre, i, distance(tone[i], s.timbre));
            tone[i] = s.timbre;
        }
        for (size_t i = 0; i < N.size(); i++)
            if (played(i)) {
                attacks[N[i].key].push_back(N[i].start);
                byKey[N[i].key].push_back(i);
            }
        for (auto& [key, list] : attacks) std::ranges::sort(list);
        for (size_t i = 0; i < N.size(); i++) {
            if (!played(i)) continue;
            if (duration[i] < 0.5 * length(i) && length(i) > 0.15) fault(Cut, i);
            if (first[i] - N[i].start > 0.03) fault(Late, i);
            if (tone[i] == 9 && N[i].excess > N[i].tolerance)
                fault(Overload, i, (std::exp2(N[i].excess / 10.0) - std::exp2(N[i].tolerance / 10.0)) * std::max(1.0, duration[i] / 0.5));
        }
    }

    void parts() {
        std::array<std::vector<size_t>, 16> ids;
        for (size_t i = 0; i < N.size(); i++)
            if (length(i) > 0.03) ids[static_cast<size_t>(N[i].channel)].push_back(i);
        for (const auto& part : ids) {
            if (part.empty()) continue;
            std::vector<std::vector<size_t>> lines = {outer(part, 1), outer(part, -1)};
            if (lines[0] == lines[1]) lines.pop_back();
            continuity(lines);
            chords(part);
            strays(part);
        }
    }

    // Najwyzszy (sign = 1) albo najnizszy glos partii.
    std::vector<size_t> outer(const std::vector<size_t>& part, int sign) const {
        std::vector<size_t> line, held;
        for (size_t x = 0; x < part.size(); x++) {
            const size_t i = part[x];
            const double s = N[i].start;
            std::erase_if(held, [&](size_t j) { return N[j].end <= s + 0.06; });
            held.push_back(i);
            const auto below = [&](size_t j) { return sign * N[i].key >= sign * N[j].key; };
            bool outermost = std::ranges::all_of(held, below);
            for (size_t y = x; outermost && y-- > 0 && N[part[y]].start >= s - 0.03;) outermost = below(part[y]);
            for (size_t y = x + 1; outermost && y < part.size() && N[part[y]].start <= s + 0.03; y++) outermost = below(part[y]);
            if (outermost) line.push_back(i);
        }
        return line;
    }

    void continuity(const std::vector<std::vector<size_t>>& lines) {
        std::set<std::pair<size_t, size_t>> done;
        std::map<int, std::array<std::vector<size_t>, 2>> flicker;
        for (size_t x = 0; x < lines.size(); x++)
            for (size_t k = 1; k < lines[x].size(); k++) {
                const size_t i = lines[x][k - 1], j = lines[x][k];
                if (N[j].start - N[i].end > 1.0) continue;
                if (played(i) && played(j)) {
                    if (tone[i] != tone[j] && !done.contains({i, j})) fault(Timbre, j, distance(tone[i], tone[j]) / static_cast<double>(lines.size()));
                    done.insert({i, j});
                } else if (played(i) != played(j)) {
                    const size_t missing = played(j) ? i : j;
                    if (hidden(missing, played(j) ? j : i)) continue;
                    flicker[static_cast<int>(N[missing].start / 4.0)][x].push_back(missing);
                }
            }
        // Partia na jednym kanale prowadzi tylko jeden ze skrajnych glosow, wiec liczy sie ten spokojniejszy.
        const auto cost = [&](const std::vector<size_t>& l) { double s = 0.0; for (const size_t i : l) s += weight[i]; return s; };
        for (const auto& [window, f] : flicker) perMinute[Flicker] += lines.size() == 1 ? cost(f[0]) : std::min(cost(f[0]), cost(f[1]));
    }

    void chords(const std::vector<size_t>& part) {
        std::vector<std::vector<size_t>> list;
        for (const size_t i : part) {
            if (length(i) <= 0.1) continue;
            if (!list.empty() && N[i].start - N[list.back()[0]].start < 0.03) list.back().push_back(i);
            else list.push_back({i});
        }
        for (size_t k = 1; k < list.size(); k++) {
            const auto &a = list[k - 1], &b = list[k];
            double end = 0.0;
            for (const size_t i : a) end = std::max(end, N[i].end);
            if (a.size() != b.size() || a.size() < 2 || N[b[0]].start - end > 1.0) continue;
            const auto count = [&](const std::vector<size_t>& c) { return std::ranges::count_if(c, [&](size_t i) { return heard(i); }); };
            const auto p = count(a), q = count(b);
            if (p == 0 || q == 0 || p == q) continue;
            double worst = 0.0;
            for (const size_t i : p < q ? a : b)
                if (!heard(i)) worst = std::max(worst, weight[i]);
            perMinute[Chord] += worst * (std::min(p, q) == 1 ? 1.0 : 0.3); // utrata calej harmonii razi bardziej niz jednego skladnika
        }
        lineOf[static_cast<size_t>(N[part[0]].channel)] = outer(part, 1);
    }

    void strays(const std::vector<size_t>& part) {
        struct Attack { double start, end; bool heard; size_t loudest; };
        std::vector<Attack> list;
        for (const size_t i : part) {
            if (list.empty() || N[i].start - list.back().start >= 0.03) list.push_back({N[i].start, N[i].end, false, i});
            Attack& a = list.back();
            a.end = std::max(a.end, N[i].end);
            a.heard |= heard(i);
            if (weight[i] > weight[a.loudest]) a.loudest = i;
        }
        for (size_t k = 2; k < list.size(); k++)
            if (!list[k - 2].heard && list[k - 1].heard && !list[k].heard && list[k - 1].start - list[k - 2].end < 1.0 && list[k].start - list[k - 1].end < 1.0)
                fault(Foreign, list[k - 1].loudest);
    }
    std::array<std::vector<size_t>, 16> lineOf; // najwyzszy glos kazdej partii

    // Skrajne glosy calego utworu: te sluch na pewno sledzi.
    void outline(int melodyChannel) {
        std::vector<size_t> order, held;
        for (size_t i = 0; i < N.size(); i++)
            if (length(i) > 0.06) order.push_back(i);
        for (size_t x = 0; x < order.size(); x++) {
            const size_t i = order[x];
            const double s = N[i].start;
            std::erase_if(held, [&](size_t j) { return N[j].end <= s + 0.06; });
            if (weight[i] >= 0.6 && !heard(i)) {
                int high = N[i].key, low = N[i].key;
                const auto extend = [&](size_t j) {
                    if (weight[j] < 0.6) return;
                    high = std::max(high, N[j].key);
                    low = std::min(low, N[j].key);
                };
                std::ranges::for_each(held, extend);
                for (size_t y = x; y-- > 0 && N[order[y]].start >= s - 0.03;) extend(order[y]);
                for (size_t y = x + 1; y < order.size() && N[order[y]].start <= s + 0.03; y++) extend(order[y]);
                if (N[i].key >= high) fault(Melody, i);
                else if (N[i].key <= low && N[i].key < 55) fault(Bass, i);
            }
            held.push_back(i);
        }
        if (melodyChannel >= 0)
            for (const size_t i : lineOf[static_cast<size_t>(melodyChannel)])
                if (!heard(i) && length(i) > 0.06) perMinute[Track] += 1.0;
    }

    // Partia, ktorej gorny glos w oknie +-LEAD_WINDOW najczesciej jest najwyzszy sposrod glosnych.
    static constexpr double LEAD_WINDOW = 4.0;
    void findLead(int melodyChannel) {
        constexpr double STEP = 0.1;
        double end = 0.0;
        for (const auto& n : N) end = std::max(end, n.end);
        const auto frames = static_cast<size_t>(end / STEP) + 1;
        std::vector<std::array<int, 16>> top(frames);
        std::vector<std::array<float, 16>> level(frames), count(frames);
        for (size_t t = 0; t < frames; t++) { top[t].fill(-1); level[t].fill(-99.0f); count[t].fill(0.0f); }
        for (const auto& n : N)
            for (size_t t = static_cast<size_t>(n.start / STEP + 0.999); t < frames && static_cast<double>(t) * STEP < std::min(n.end, n.fades); t++) {
                const auto c = static_cast<size_t>(n.channel);
                top[t][c] = std::max(top[t][c], n.key);
                level[t][c] = std::max(level[t][c], n.level);
                count[t][c]++;
            }
        std::vector<std::array<float, 16>> sum(frames + 1);
        sum[0].fill(0.0f);
        for (size_t t = 0; t < frames; t++) {
            const float loudest = std::ranges::max(level[t]);
            int highest = -1;
            for (size_t c = 0; c < 16; c++)
                if (level[t][c] > loudest - 9.0f) highest = std::max(highest, top[t][c]);
            for (size_t c = 0; c < 16; c++) {
                float x = 0.0f;
                if (top[t][c] >= 0) x = std::exp2((level[t][c] - loudest) / 10.0f) * (top[t][c] >= highest && level[t][c] > loudest - 9.0f ? 1.0f : 0.2f) / std::sqrt(count[t][c]);
                sum[t + 1][c] = sum[t][c] + x;
            }
        }
        const auto leadAt = [&](double s) {
            const auto a = static_cast<size_t>(std::max(0.0, s - LEAD_WINDOW) / STEP), b = std::min(frames, static_cast<size_t>((s + LEAD_WINDOW) / STEP));
            size_t best = 0;
            for (size_t c = 1; c < 16; c++)
                if (sum[b][c] - sum[a][c] > sum[b][best] - sum[a][best]) best = c;
            return static_cast<int>(best);
        };
        if (melodyChannel >= 0) {
            double right = 0.0, all = 0.0;
            for (size_t t = 0; t < frames; t++)
                if (top[t][static_cast<size_t>(melodyChannel)] >= 0) { all++; right += leadAt(static_cast<double>(t) * STEP) == melodyChannel; }
            leadRight = right / std::max(1.0, all);
        }
        const auto wave = [](int t) { return std::max(t, 7); };
        for (int c = 0; c < 16; c++) {
            const auto& line = lineOf[static_cast<size_t>(c)];
            for (size_t k = 0; k < line.size(); k++) {
                const size_t i = line[k];
                if (melodyChannel >= 0 ? c != melodyChannel : leadAt(N[i].start) != c) continue;
                const bool near = k > 0 && N[i].start - N[line[k - 1]].end < 1.0, before = near && played(line[k - 1]);
                const bool after = k + 1 < line.size() && N[line[k + 1]].start - N[i].end < 1.0 && played(line[k + 1]);
                if (!played(i)) {
                    if (length(i) > 0.06 && (before || after) && !hidden(i, before ? line[k - 1] : line[k + 1])) { lead.missing++; spots.push_back({'b', N[i].start, c, N[i].key}); }
                    continue;
                }
                double stop = std::min(N[i].end, N[i].fades);
                if (k + 1 < line.size()) stop = std::min(stop, N[line[k + 1]].start);
                if (stop - (first[i] + duration[i]) > std::max(0.08, 0.15 * (stop - N[i].start))) { lead.cut++; spots.push_back({'u', first[i] + duration[i], c, N[i].key}); }
                if (before && wave(tone[i]) != wave(tone[line[k - 1]])) { lead.wave++; spots.push_back({'f', N[i].start, c, N[i].key}); }
            }
        }
    }

    void emptiness(const std::vector<Trace::Segment>& V) {
        std::array<std::vector<const Trace::Segment*>, SAW> byVoice;
        for (const auto& s : V)
            if (s.voice < SAW && s.amplitude > 0.0f) byVoice[static_cast<size_t>(s.voice)].push_back(&s);
        for (size_t i = 0; i < N.size(); i++) {
            if (heard(i) || weight[i] < 0.6 || length(i) <= 0.1) continue;
            double most = 0.0;
            for (const auto& l : byVoice) {
                double busy = 0.0;
                auto it = std::ranges::upper_bound(l, N[i].start, {}, [](const Trace::Segment* s) { return s->end; });
                for (; it != l.end() && (*it)->start < N[i].end; ++it) busy += std::min(N[i].end, (*it)->end) - std::max(N[i].start, (*it)->start);
                most = std::max(most, 1.0 - busy / length(i));
            }
            if (most > 0.6) fault(Empty, i, EMPTY_WEIGHT);
        }
    }
};
