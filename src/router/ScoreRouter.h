#pragma once
#include "../music/Loudness.h"
#include "ChannelAnalyzer.h"
#include "Note.h"
#include "NoteRouter.h"
#include "RouterParams.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <map>
#include <string>
#include <string_view>
#include <vector>

struct ScoreParams {
    // Waznosc partii
    float loud = 0.5f;      // oktawy punktow na 10 dB glosnosci partii
    float rank = 0.3f;      // oktawy punktow na stopien w kolejnosci partii wedlug glosnosci
    float attack = 0.6f;    // ile traci nuta za kazde 50 ms narastania
    float length = 0.1f;    // wykladnik dlugosci nuty
    // Miejsce nuty
    float top = 4.5f;       // premia najwyzszej z glosnych nut
    float lasting = 0.25f;  // s; od tej dlugosci premia najwyzszej nuty jest pelna
    float line = 4.0f;      // premia gornego glosu kazdej partii
    float chord = 1.4f;     // nuta w akordzie n glosow jednej partii: punkty / n^chord
    float solo = 0.6f;      // jaka czesc tej straty dotyczy gornego glosu
    float twin = 0.3f;      // czesc punktow za ton, ktory juz gra
    float least = 0.6f;     // nuta musi byc warta tyle, co ta czesc najglosniejszej...
    float leastChord = 0.7f; // ...pomniejszona o tyle samego podzialu punktow w akordzie
    float low = 1.0f;       // premia najnizszej nuty
    // Fala
    float other = 0.5f;     // nuta na obcej fali
    float tri = 0.4f;       // dodatkowo, gdy to trojkat
    float overload = 7.0f;  // fony ponad tolerancje, przy ktorych nuta na trojkacie nie jest juz nic warta
    float bassTri = 3.0f;   // bas na trojkacie, takze gdy jego instrument ma inna fale
    float bassOther = 0.1f; // taki bas poza trojkatem
    float bassKey = 56.0f;  // do tej wysokosci
    float bassOver = 12.0f; // jak `overload`, dla basu
    float bassLoud = 0.5f;  // ile poltonow nizej warty jest 1 dB przy szukaniu partii basu
    float bassNative = 8.0f; // to samo za to, ze trojkat jest jej wlasna fala
    float bassStick = 7.0f; // histereza w poltonach
    // Kary
    float cut = 8.0f;       // za uciecie, razy to, ile nuty jeszcze zostalo
    float pedal = 0.02f;    // ile z tego zostaje, gdy nute trzyma juz tylko pedal
    float shift = 2.0f;     // za przejscie partii na inna fale
    float leave = 4.0f;     // gdy partia grana przed chwila milknie

    // Plan utworu (SongPlans.h). Kanal MIDI zmienia instrumenty, wiec partia to kanal * 128 + instrument.
    std::map<int, float> partBoost; // oktawy punktow
    std::map<int, int> partDuty;    // wypelnienie pulse w skali VRC6
    static int partOf(const Note& n) { return n.channel * 128 + static_cast<int>(loudness::indexOf(*n.program)); }

    // Nazwa parametru albo b<kanal>_<instrument> i d<kanal>_<instrument>, liczone od zera.
    void set(std::string_view name, float value) {
        for (const Entry& e : entries())
            if (e.name == name)
                this->*e.field = std::clamp(value, e.min, e.max);
        int channel = 0, program = 0;
        char kind = 0;
        if (std::sscanf(std::string(name).c_str(), "%c%d_%d", &kind, &channel, &program) != 3 || channel < 0 || channel > 15 || program < 0 || program > 127)
            return;
        if (kind == 'b') partBoost[channel * 128 + program] = std::clamp(value, -3.0f, 3.0f);
        if (kind == 'd') partDuty[channel * 128 + program] = std::clamp(static_cast<int>(value), 0, 7);
    }

    struct Entry { std::string_view name; float ScoreParams::*field; float min, max; };
    static const std::array<Entry, 27>& entries() {
        using P = ScoreParams;
        static const std::array<Entry, 27> t = {{{"loud", &P::loud, 0.0f, 1.5f}, {"rank", &P::rank, 0.0f, 1.0f}, {"attack", &P::attack, 0.0f, 2.0f}, {"length", &P::length, -0.8f, 1.2f},
            {"top", &P::top, 0.0f, 10.0f}, {"lasting", &P::lasting, 0.02f, 0.6f}, {"line", &P::line, 0.0f, 8.0f}, {"chord", &P::chord, 0.0f, 2.0f}, {"solo", &P::solo, 0.0f, 1.0f},
            {"twin", &P::twin, 0.0f, 1.0f}, {"least", &P::least, 0.0f, 1.2f}, {"leastChord", &P::leastChord, 0.0f, 1.0f}, {"low", &P::low, 0.0f, 6.0f}, {"other", &P::other, 0.05f, 1.0f}, {"tri", &P::tri, 0.0f, 2.0f},
            {"overload", &P::overload, 1.0f, 24.0f}, {"bassTri", &P::bassTri, 0.0f, 4.0f}, {"bassOther", &P::bassOther, 0.0f, 1.0f}, {"bassKey", &P::bassKey, 44.0f, 68.0f},
            {"bassOver", &P::bassOver, 1.0f, 60.0f}, {"bassLoud", &P::bassLoud, 0.0f, 2.0f}, {"bassNative", &P::bassNative, 0.0f, 24.0f}, {"bassStick", &P::bassStick, 0.0f, 12.0f},
            {"cut", &P::cut, 0.0f, 10.0f}, {"pedal", &P::pedal, 0.0f, 1.0f}, {"shift", &P::shift, 0.0f, 4.0f}, {"leave", &P::leave, 0.0f, 8.0f}}};
        return t;
    }
};

// ============================================================================
// Kazda nuta MIDI ma punkty; plan na najblizsze 500 ms ma ich zebrac jak najwiecej. Nuta, ktora zaczela grac, nie zmienia
// kanalu, a jej uciecie kosztuje. Plan powstaje od nowa przy kazdym ataku (przeszukiwanie wiazkowe), wykonywana jest tylko
// jego pierwsza chwila. Kolejnosc nut akordu nie ma znaczenia. Nie ma statystyk calego utworu: router pamieta tylko, na
// jakiej fali grala przed chwila (do 1 s) linia kazdej partii, wiec zapetlony utwor gra prawie tak samo.
// ============================================================================
inline ScoreParams defaultScore;

class ScoreRouter {
public:
    static constexpr int LOOKAHEAD_TICKS = 120; // 500 ms
    RouterParams params; // tylko drumSteal
    ScoreParams score = defaultScore;

    void reset() { known.clear(); recent = {}; }

    void route(std::vector<Note>& notes, const Preview& preview, const ChannelAnalyzer&, double now) {
        std::erase_if(known, [&](const Known& k) { return std::none_of(notes.begin(), notes.end(), [&](const Note& n) { return n.id == k.id; }); });
        for (Recent& r : recent)
            for (const Note& n : notes)
                if (r.id && n.id == r.id && n.sounding && n.voice >= 0) r.time = now;
        if (std::all_of(notes.begin(), notes.end(), [](const Note& n) { return n.decided; }))
            return;
        collect(notes, preview, now);
        plan();
        apply(notes, now);
    }

private:
    static constexpr double CHORD = 0.021, MEMORY = 1.0;
    static constexpr double OVERLAP = 0.12; // tyle nut tej samej partii moze zachodzic na siebie w legato
    static constexpr size_t BEAM = 32;
    enum Class : int8_t { Pulse, Tri, Saw, CLASSES };
    static constexpr std::array<int, CLASSES> SLOTS = {4, 1, 1};

    struct Item {
        const Note* note; // w `notes` albo w podgladzie
        int id;           // 0 = dopiero wejdzie
        int channel;
        double start, end;
        float pitch, weight, points, left = 1.0f; // left: ile glosnosci zostalo po zaniku
        bool mute = false;   // trwa, ale nie dostala kanalu
        bool first = false;  // najwyzszy glos partii w tej grupie
        bool under = false;  // bas pod linia tej samej partii: nie zmienia jej fali
        float bass = 0.0f;   // 1 = bas utworu, choc jego instrument ma inna fale niz trojkat
        float share = 1.0f;  // czesc progu `least`, ktora obowiazuje te nute
    };
    struct Part { float level = 0.0f, pitch = 0.0f, rank = 0.0f; int count = 0; bool tri = false, bass = false; };
    struct Known { int id; float points; };
    struct Recent { double time = -1e9; int8_t wave = -1; int id = 0; }; // gorny glos partii: do kiedy i na czym gral
    struct State {
        std::array<int16_t, 6> slot; // pulse 0-3, trojkat 4, pila 5; indeks w items albo -1
        std::array<int8_t, 16> wave;
        std::array<float, 16> last;
        int16_t root = 0;
        float total = 0.0f;
        std::array<int16_t, 24> pick; // decyzje pierwszej grupy: klasa albo -1
    };

    static int classOf(int voice) { return voice == TRIANGLE ? Tri : voice == SAW ? Saw : Pulse; }
    static int classOf(const Program& p) { return p.wave == Wave::Triangle ? Tri : p.wave == Wave::Saw ? Saw : Pulse; }
    static bool sameTone(float a, float b) { return std::abs(a - b) < 0.5f; }

    Item make(const Note& n) const {
        Item i{};
        i.note = &n;
        i.id = n.id;
        i.channel = n.channel;
        i.start = n.start;
        i.end = n.sounding ? n.endsAt : n.releaseTime;
        i.pitch = n.pitch;
        const Part& part = parts[static_cast<size_t>(n.channel)];
        const auto boost = score.partBoost.find(ScoreParams::partOf(n));
        i.weight = std::exp2f(score.loud * (part.level + loudness::keyWeight(n.pitch)) / 10.0f - score.rank * part.rank + (boost == score.partBoost.end() ? 0.0f : boost->second));
        const double seconds = std::clamp(std::min(i.end, n.keyUpAt) - i.start, 0.02, 1.0);
        i.points = i.weight * std::pow(static_cast<float>(seconds) / 0.25f, score.length) / (1.0f + score.attack * n.program->attackMs / 50.0f);
        return i;
    }

    void collect(const std::vector<Note>& notes, const Preview& preview, double now) {
        items.clear();
        groups.clear();
        begin = State{};
        begin.slot.fill(-1);
        begin.pick.fill(-1);
        for (size_t c = 0; c < 16; c++) {
            begin.wave[c] = recent[c].wave;
            begin.last[c] = static_cast<float>(recent[c].time - now);
        }
        origin = now;
        rankParts(notes, preview);
        std::vector<Item> fresh;
        for (const Note& n : notes) {
            Item i = make(n);
            if (!n.decided) { fresh.push_back(i); continue; }
            if (!n.sounding || n.endsAt <= now + 0.004) continue;
            for (const Known& k : known) if (k.id == n.id) i.points = k.points;
            i.left = std::exp2f(n.envelope / 10.0f);
            if (n.voice >= 0) {
                const int base = classOf(n.voice) == Tri ? 4 : classOf(n.voice) == Saw ? 5 : 0;
                for (int s = base; s < 4 || s == base; s++)
                    if (begin.slot[static_cast<size_t>(s)] < 0) { begin.slot[static_cast<size_t>(s)] = static_cast<int16_t>(items.size()); break; }
            }
            i.mute = n.voice < 0;
            items.push_back(i); // nuty bez kanalu tez licza sie do tego, kto jest najwyzej
        }
        for (const Note& n : preview.chord) fresh.push_back(make(n));
        addGroup(fresh, now);
        std::vector<Item> later;
        for (const Note& n : preview.later) later.push_back(make(n));
        std::sort(later.begin(), later.end(), before);
        for (size_t i = 0; i < later.size();) {
            fresh.clear();
            const double t = later[i].start;
            for (; i < later.size() && later[i].start <= t + CHORD; i++) fresh.push_back(later[i]);
            addGroup(fresh, t);
        }
    }

    // Velocity bywa losowe, wiec o waznosci nuty decyduje cala jej partia w oknie: jej srednia glosnosc i miejsce w kolejnosci.
    void rankParts(const std::vector<Note>& notes, const Preview& preview) {
        parts = {};
        for (const auto* list : {&notes, &preview.chord, &preview.later})
            for (const Note& n : *list) {
                Part& p = parts[static_cast<size_t>(n.channel)];
                p.level += n.level;
                p.pitch += n.pitch;
                p.tri |= classOf(*n.program) == Tri;
                p.count++;
            }
        std::vector<int> steps; // co 3 dB: blizsze partie sa rownie wazne
        const auto step = [](const Part& p) { return static_cast<int>(std::lround(-p.level / 3.0f)); };
        Part* deepest = nullptr;
        float depth = 0.0f;
        int active = 0;
        for (size_t c = 0; c < 16; c++) {
            Part& p = parts[c];
            if (!p.count) continue;
            p.level /= static_cast<float>(p.count);
            p.pitch /= static_cast<float>(p.count);
            steps.push_back(step(p));
            active++;
            // Bas to partia najnizsza, ale ciche echo basu nim nie jest.
            const float height = p.pitch - score.bassLoud * p.level - (p.tri ? score.bassNative : 0.0f) - (begin.last[c] > -MEMORY && begin.wave[c] == Tri ? score.bassStick : 0.0f);
            if (!deepest || height < depth) { deepest = &p; depth = height; }
        }
        if (active > 1) deepest->bass = true;
        std::sort(steps.begin(), steps.end());
        steps.erase(std::unique(steps.begin(), steps.end()), steps.end());
        for (Part& p : parts)
            if (p.count) p.rank = static_cast<float>(std::lower_bound(steps.begin(), steps.end(), step(p)) - steps.begin());
    }

    // Kolejnosc nadejscia nut nie moze miec znaczenia.
    static bool before(const Item& a, const Item& b) {
        return std::tuple(a.start, -a.pitch, a.channel) < std::tuple(b.start, -b.pitch, b.channel);
    }

    void addGroup(std::vector<Item>& fresh, double t) {
        std::vector<const Item*> around;
        for (const Item& i : items) if (i.end > t + OVERLAP) around.push_back(&i);
        for (const Item& i : fresh) around.push_back(&i);
        float loudest = 0.0f;
        for (const Item* i : around) loudest = std::max(loudest, i->weight * i->left);
        const Item *top = nullptr, *low = nullptr;
        for (const Item* i : around) {
            if (i->weight * i->left < 0.4f * loudest) continue;
            if (!top || i->pitch > top->pitch) top = i;
            if (!low || i->pitch < low->pitch) low = i;
        }
        std::vector<float> factor(fresh.size(), 1.0f);
        for (size_t k = 0; k < fresh.size(); k++) {
            Item& i = fresh[k];
            bool above = false;
            int voices = 0;
            for (const Item& o : fresh) if (o.channel == i.channel) { above |= o.pitch > i.pitch; voices++; }
            for (const Item& o : items)
                if (o.channel == i.channel && !o.mute && ((o.start > t - CHORD && o.end > t + 0.03) || std::min(o.end, o.note->keyUpAt) > t + OVERLAP)) {
                    above |= o.pitch > i.pitch; // pod trzymana nuta linia sie nie zmienia
                    voices++;
                }
            i.first = !above;
            i.share = std::pow(static_cast<float>(voices), -score.chord * (above ? 1.0f : score.solo) * score.leastChord);
            if (classOf(*i.note->program) != Tri) i.bass = bassness(i, fresh, around, t);
            if (parts[static_cast<size_t>(i.channel)].bass || i.bass > 0.0f) i.share = 0.0f;
            i.under = i.bass > 0.0f && !parts[static_cast<size_t>(i.channel)].bass;
            factor[k] *= std::pow(static_cast<float>(voices), -score.chord * (above ? 1.0f : score.solo)) * (above ? 1.0f : 1.0f + score.line);
            // Krotkie ozdobniki nad melodia nie sa melodia.
            const float lasting = std::clamp(static_cast<float>(i.end - i.start) / score.lasting, 0.0f, 1.0f);
            if (top && sameTone(i.pitch, top->pitch)) factor[k] *= 1.0f + score.top * lasting;
            else if (low && sameTone(i.pitch, low->pitch)) factor[k] *= 1.0f + score.low;
        }
        for (size_t k = 0; k < fresh.size(); k++) fresh[k].points *= factor[k];
        std::sort(fresh.begin(), fresh.end(), [](const Item& a, const Item& b) { return std::tuple(-a.points, -a.pitch, a.channel) < std::tuple(-b.points, -b.pitch, b.channel); });
        if (fresh.size() > 24) fresh.resize(24);
        groups.push_back({t, items.size(), items.size() + fresh.size(), loudest});
        items.insert(items.end(), fresh.begin(), fresh.end());
    }

    // Na NES bas gra trojkat. Basem jest najnizszy glos najnizszej partii albo najnizszy glos akordu, pod ktorym nic nie gra.
    float bassness(const Item& i, const std::vector<Item>& fresh, const std::vector<const Item*>& around, double t) const {
        const auto c = static_cast<size_t>(i.channel);
        const auto held = [](const Item& o) { return std::min(o.end, o.note->keyUpAt); };
        for (const Item& o : fresh) if (o.channel == i.channel && o.pitch <= i.pitch - 0.5f) return 0.0f;
        for (const Item& o : items) if (o.channel == i.channel && !o.mute && held(o) > t + OVERLAP && o.pitch <= i.pitch - 0.5f) return 0.0f;
        float room = 0.0f; // o ile poltonow ponizej granicy
        if (parts[c].bass) {
            const bool fresher = begin.last[c] > -MEMORY && begin.wave[c] >= 0;
            room = score.bassKey - parts[c].pitch + (!fresher ? 0.0f : begin.wave[c] == Tri ? score.bassStick : -score.bassStick);
        } else {
            if (i.first) return 0.0f;
            for (const Item* o : around) if (!o->mute && o->pitch < i.pitch - 0.5f) return 0.0f;
            for (const Item& o : items) if (o.channel != i.channel && !o.mute && held(o) > t - 0.25 && o.pitch < i.pitch - 0.5f) return 0.0f;
            room = score.bassKey - i.pitch;
        }
        return std::clamp((room + 3.0f) / 6.0f, 0.0f, 1.0f);
    }

    float fit(const Item& i, int cls) const {
        const int own = classOf(*i.note->program);
        const auto quiet = [&](float limit) { return std::clamp(1.0f - (i.note->excess - loudness::triangleTolerance(*i.note->program, i.pitch)) / limit, 0.0f, 1.0f); };
        float f = own == cls ? 1.0f : score.other;
        if (cls != Tri) return f * (1.0f + i.bass * (score.bassOther - 1.0f));
        f *= (own == Tri ? 1.0f : score.tri) * quiet(score.overload);
        return f + i.bass * (score.bassTri * quiet(score.bassOver) - f);
    }

    float cutCost(const Item& i, double t, bool sameLine) const {
        const double end = std::min(i.end, i.note->keyUpAt);
        double left = end > 1e8 ? 1.0 : std::max(0.0, end - t - (sameLine ? OVERLAP : 0.02)) / std::max(0.05, end - i.start);
        if (i.end > end + 0.02) left = std::max<double>(left, score.pedal); // dalej trzyma ja juz tylko pedal
        return 0.05f * i.points * i.left + score.cut * i.points * i.left * static_cast<float>(left);
    }

    void plan() {
        std::vector<State> beam{begin}, next;
        for (size_t g = 0; g < groups.size(); g++) {
            const Group& group = groups[g];
            const auto t = static_cast<float>(group.time - origin);
            for (State& s : beam) {
                for (int16_t& x : s.slot) if (x >= 0 && items[static_cast<size_t>(x)].end <= group.time + 0.004) x = -1;
            }
            for (size_t i = group.from; i < group.to; i++) {
                const Item& item = items[i];
                next.clear();
                for (const State& s : beam) {
                    next.push_back(s); // nie grac
                    float twin = 0.0f;
                    for (const int16_t x : s.slot) {
                        if (x < 0) continue;
                        const Item& o = items[static_cast<size_t>(x)];
                        if (sameTone(o.pitch, item.pitch)) twin = std::max(twin, o.points * o.left);
                    }
                    for (int cls = 0; cls < CLASSES; cls++) {
                        float gain = item.points * fit(item, cls) - score.least * group.loudest * item.share;
                        if (gain <= 0.0f) continue;
                        // ten sam ton liczy sie raz, z wyzsza punktacja
                        if (twin > 0.0f) gain = std::max(gain, twin) + score.twin * std::min(gain, twin) - twin;
                        const auto ch = static_cast<size_t>(item.channel);
                        if (!(item.under && cls == Tri) && s.wave[ch] >= 0 && s.wave[ch] != cls && t - s.last[ch] < MEMORY) gain -= score.shift * item.points;
                        const int first = cls == Tri ? 4 : cls == Saw ? 5 : 0, end = first + SLOTS[static_cast<size_t>(cls)];
                        bool emptyDone = false;
                        for (int v = first; v < end; v++) {
                            const int16_t x = s.slot[static_cast<size_t>(v)];
                            if (x < 0 && emptyDone) continue;
                            if (x >= static_cast<int16_t>(group.from)) continue; // nuta z tego samego akordu
                            float cost = 0.0f;
                            if (x < 0) emptyDone = true; else cost = cutCost(items[static_cast<size_t>(x)], group.time, item.first && items[static_cast<size_t>(x)].channel == item.channel && std::abs(items[static_cast<size_t>(x)].pitch - item.pitch) < 12.5f);
                            State n = s;
                            n.slot[static_cast<size_t>(v)] = static_cast<int16_t>(i);
                            n.total += gain - cost;
                            if (item.first || t - n.last[ch] >= MEMORY) n.wave[ch] = static_cast<int8_t>(cls);
                            if (g == 0) n.pick[i - group.from] = static_cast<int16_t>(x < 0 ? cls : 8 + x);
                            std::sort(n.slot.begin(), n.slot.begin() + 4); // kanaly pulse sa jednakowe
                            next.push_back(n);
                        }
                    }
                }
                prune(next);
                beam.swap(next);
            }
            for (State& s : beam)
                for (size_t i = group.from; i < group.to; i++) {
                    const Item& item = items[i];
                    const auto ch = static_cast<size_t>(item.channel);
                    if (!item.first) continue;
                    // Linia trwa, gdy gra ja ta partia albo unisono inna partia na tej samej fali.
                    bool sounds = false;
                    for (int v = 0; v < 6; v++)
                        if (const int16_t x = s.slot[static_cast<size_t>(v)]; x >= 0)
                            sounds |= static_cast<size_t>(x) == i || (sameTone(items[static_cast<size_t>(x)].pitch, item.pitch) && s.wave[ch] == (v < 4 ? Pulse : v == 4 ? Tri : Saw));
                    if (sounds) s.last[ch] = static_cast<float>(std::min(item.end, item.start + 0.5) - origin);
                    else if (t - s.last[ch] < MEMORY) s.total -= score.leave * item.points;
                }
            if (g == 0) {
                roots = beam;
                for (size_t k = 0; k < beam.size(); k++) beam[k].root = static_cast<int16_t>(k);
            }
        }
        best = *std::max_element(beam.begin(), beam.end(), [](const State& a, const State& b) { return a.total < b.total; });
    }

    static void prune(std::vector<State>& s) {
        std::stable_sort(s.begin(), s.end(), [](const State& a, const State& b) { return a.total > b.total; });
        std::vector<State> kept;
        for (const State& x : s) {
            const bool copy = std::any_of(kept.begin(), kept.end(), [&](const State& k) { return k.slot == x.slot && k.wave == x.wave; });
            if (!copy) kept.push_back(x);
            if (kept.size() == BEAM) break;
        }
        s.swap(kept);
    }

    void apply(std::vector<Note>& notes, double now) {
        const Group& g = groups[0];
        std::vector<std::pair<int, int>> order; // id, wybor
        for (size_t i = g.from; i < g.to; i++)
            if (items[i].id) { order.push_back({items[i].id, best.pick[i - g.from]}); known.push_back({items[i].id, items[i].points}); }
        for (size_t i = g.from; i < g.to; i++)
            if (items[i].id && best.pick[i - g.from] >= 8) { // ofiara
                const int victim = items[static_cast<size_t>(best.pick[i - g.from] - 8)].id;
                for (Note& n : notes) if (n.id == victim) { freed.push_back({items[i].id, n.voice}); n.voice = -1; }
            }
        for (const auto& [id, pick] : order) {
            Note& n = *std::find_if(notes.begin(), notes.end(), [id = id](const Note& x) { return x.id == id; });
            if (pick < 0) continue;
            int voice = -1;
            if (pick >= 8) { for (const auto& f : freed) if (f.first == id) voice = f.second; }
            else if (pick == Tri) voice = TRIANGLE;
            else if (pick == Saw) voice = SAW;
            else voice = freePulse(notes, n);
            if (voice < 0) continue;
            for (Note& o : notes) if (o.voice == voice) o.voice = -1; // wybrzmiewajacy ogon
            n.voice = voice;
            owner[static_cast<size_t>(voice)] = n.channel;
        }
        freed.clear();
        const State& after = roots[static_cast<size_t>(best.root)];
        for (size_t i = g.from; i < g.to; i++) {
            const auto ch = static_cast<size_t>(items[i].channel);
            if (!items[i].id || !items[i].first || after.last[ch] <= 0.0f) continue;
            recent[ch] = {now, after.wave[ch], 0};
            for (const Note& n : notes) if (n.voice >= 0 && sameTone(n.pitch, items[i].pitch) && (n.id == items[i].id || !recent[ch].id)) recent[ch].id = n.id;
        }
        for (Note& n : notes) n.decided = true;
    }

    int freePulse(const std::vector<Note>& notes, const Note& n) const {
        int found = -1;
        float least = 1e9f;
        for (const int v : {PULSE2, PULSE1, VRC_PULSE2, VRC_PULSE1}) {
            if (std::any_of(freed.begin(), freed.end(), [&](const auto& f) { return f.second == v; })) continue; // obiecany innej nucie
            float cost = owner[static_cast<size_t>(v)] == n.channel ? -0.01f : 0.0f;
            if (n.pitch < 34.0f && (v == PULSE1 || v == PULSE2)) cost += 0.5f; // ponizej zasiegu 2A03
            // Nuta przejmuje ogon wlasnej partii: wybrzmiewajac obok, zgrzytalby z nia o sekunde.
            for (const Note& o : notes)
                if (o.voice == v) cost += o.sounding && o.endsAt > origin + 0.004 ? 1e6f : o.channel == n.channel ? std::abs(o.pitch - n.pitch) / 48.0f - 1.0f : 1.0f + o.amplitude;
            if (cost < least) { least = cost; found = v; }
        }
        return least < 1e5f ? found : -1;
    }

    struct Group { double time; size_t from, to; float loudest; };
    std::vector<Item> items;
    std::array<Part, 16> parts;
    std::vector<Group> groups;
    std::vector<Known> known;
    std::vector<std::pair<int, int>> freed;
    std::array<Recent, 16> recent{};
    std::array<int, 6> owner{};
    State begin, best;
    std::vector<State> roots; // stany po pierwszej grupie
    double origin = 0.0;
};
