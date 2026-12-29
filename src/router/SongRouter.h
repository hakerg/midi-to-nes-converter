#pragma once
#include "Arrangement.h"
#include "ScoreRouter.h"
#include <memory>

// ============================================================================
// Gra wedlug aranzacji calego utworu, jesli jest znana; bez niej uklada ja na biezaco z tego, co juz uslyszal.
// ----------------------------------------------------------------------------
// Wtyczka nie wie, w ktorym miejscu utworu jest: odtwarzacz przewija i zapetla. Miejsce rozpoznaja same nuty: przesuniecie
// miedzy czasem silnika a czasem utworu jest dobre, gdy zapowiedziane nuty sa w pliku dokladnie tam, gdzie powinny.
// ============================================================================
class SongRouter {
public:
    static constexpr int LOOKAHEAD_TICKS = ScoreRouter::LOOKAHEAD_TICKS;
    RouterParams params;
    ScoreParams score = defaultScore;
    std::shared_ptr<const Arrangement> song;
    bool vrc6 = defaultArrange.vrc6 >= 0.5f; // przed reset()

    void reset() {
        live.reset();
        ArrangeParams plan = defaultArrange;
        plan.vrc6 = vrc6;
        heard = Arrangement(plan);
        places.clear();
        planned = 0;
        guessed = 0;
    }

    void route(std::vector<Note>& notes, const Preview& preview, const ChannelAnalyzer& analyzer, double now) {
        const bool fresh = std::any_of(notes.begin(), notes.end(), [](const Note& n) { return !n.decided; });
        if (song && !song->notes.empty() && fresh && follow(notes, preview, now)) {
            for (Note& n : notes) {
                if (n.decided) continue;
                n.decided = true;
                planned++;
                const int i = lookUp(n);
                if (i < 0) continue; // nie ma jej w pliku
                const Arrangement::SongNote& s = song->notes[static_cast<size_t>(i)];
                if (s.voice < 0) continue;
                for (Note& o : notes)
                    if (&o != &n && o.voice == s.voice && !(o.decided && song->shareChannel(lookUp(o), i))) o.voice = -1;
                n.voice = s.voice;
                n.arpeggio = s.arpOf >= 0;
            }
            return;
        }
        if (fresh) guessed++;
        if (defaultArrange.live >= 0.5f) {
            if (fresh) improvise(notes, now, preview.horizon);
            return;
        }
        live.params = params;
        live.score = score;
        live.route(notes, preview, analyzer, now);
    }

    // Kazde zdarzenie zaraz po zapowiedzi: z tego powstaje plan, gdy utwor nie jest znany.
    void hear(uint8_t status, uint8_t d1, uint8_t d2, double time) {
        heard.trim();
        heard.hear(status, d1, d2, time);
    }
    void hear(std::span<const uint8_t> sysex, double time) { heard.hear(0xF0, 0, 0, time, sysex); }

    int planned = 0, guessed = 0, repeated = 0; // ile nut z planu, ile bez

private:
    struct Place { double from, offset; }; // od tej chwili silnika czas utworu = czas silnika + offset
    static constexpr size_t ENOUGH = 3;
    ScoreRouter live;
    Arrangement heard;
    std::vector<Place> places;

    void improvise(std::vector<Note>& notes, double now, double horizon) {
        const size_t guess = heard.foresee(horizon);
        heard.replan(now - 0.003);
        heard.unsee(guess);
        repeated += guess > 0;
        for (Note& n : notes) {
            if (n.decided) continue;
            n.decided = true;
            const int i = heard.start(n.channel, n.key, n.start);
            if (i < 0) continue;
            const Arrangement::SongNote& s = heard.notes[static_cast<size_t>(i)];
            if (heard.leads(s.part) && n.program->wave == Wave::Pulse) n.duty = 1;
            if (s.voice < 0) continue;
            for (Note& o : notes)
                if (&o != &n && o.voice == s.voice && !(o.decided && heard.shareChannel(heard.started(o.channel, o.key, o.start), i))) o.voice = -1;
            n.voice = s.voice;
            n.arpeggio = s.arpOf >= 0;
        }
    }

    int lookUp(const Note& n) const {
        for (size_t k = places.size(); k-- > 0;)
            if (places[k].from <= n.start + 0.013) return song->find(n.channel, n.key, n.start + places[k].offset);
        return -1;
    }

    // Upewnia sie, ze wiadomo, gdzie w utworze sa te nuty. false = nie wiadomo.
    bool follow(const std::vector<Note>& notes, const Preview& preview, double now) {
        std::vector<const Note*> heard;
        for (const Note& n : notes)
            if (!n.decided) heard.push_back(&n);
        const size_t due = heard.size();
        for (const auto* list : {&preview.chord, &preview.later})
            for (const Note& n : *list) heard.push_back(&n);
        std::vector<const Note*> lost;
        bool dueLost = false;
        for (size_t i = 0; i < heard.size(); i++)
            if (lookUp(*heard[i]) < 0) lost.push_back(heard[i]), dueLost |= i < due;
        if (!dueLost) return true;
        // Pojedyncza obca nuta wsrod znanych to nie skok.
        if (lost.size() < ENOUGH && heard.size() > 2 * lost.size()) return true;
        std::sort(lost.begin(), lost.end(), [](const Note* a, const Note* b) { return a->start < b->start; });
        const auto rarest = *std::min_element(lost.begin(), lost.end(), [&](const Note* a, const Note* b) { return candidates(*a) < candidates(*b); });
        double best = 0.0, offset = 0.0;
        const double last = preview.horizon - lost.front()->start;
        for (const int i : song->starts(rarest->channel, rarest->key)) {
            const double o = song->notes[static_cast<size_t>(i)].start - rarest->start;
            size_t hits = 0;
            for (const Note* n : lost) hits += song->find(n->channel, n->key, n->start + o) >= 0;
            // Nuty, ktore w tym miejscu pliku sa, a nie nadeszly, przecza temu miejscu.
            size_t expected = 0;
            const double from = lost.front()->start + o;
            for (auto k = std::lower_bound(song->notes.begin(), song->notes.end(), from - 0.013, [](const Arrangement::SongNote& n, double t) { return n.start < t; });
                 k != song->notes.end() && k->start < from + last - 0.013; ++k)
                expected++;
            const double fit = static_cast<double>(hits) / static_cast<double>(std::max(expected, lost.size()));
            if (fit > best + 1e-9) best = fit, offset = o;
        }
        if (best < 0.7) return false;
        std::erase_if(places, [&](const Place& p) { return p.from >= lost.front()->start - 0.013; });
        places.push_back({lost.front()->start - 0.013, offset});
        while (places.size() > 1 && places[1].from < now - 2.0) places.erase(places.begin());
        return true;
    }

    size_t candidates(const Note& n) const {
        const size_t count = song->starts(n.channel, n.key).size();
        return count ? count : 1000000;
    }
};
