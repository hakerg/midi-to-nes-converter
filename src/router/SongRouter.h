#pragma once
#include "Arrangement.h"
#include "Note.h"
#include <memory>

// ============================================================================
// Gra wedlug aranzacji calego utworu.
// ----------------------------------------------------------------------------
// Wtyczka nie wie, w ktorym miejscu utworu jest: odtwarzacz przewija i zapetla. Miejsce rozpoznaja same nuty: przesuniecie
// miedzy czasem silnika a czasem utworu jest dobre, dopoki nuty sa w pliku dokladnie tam, gdzie powinny.
// Host tworzy osobna wtyczke na kazdy port MIDI, a kazdy port ma swoja aranzacje; ktora jest nasza, tez mowia nuty.
// ============================================================================
class SongRouter {
public:
    using Song = std::vector<Arrangement>;
    std::shared_ptr<const Song> song;
    bool vrc6 = true;
    bool fromStart = false; // silnik gra plik od poczatku, wiec miejsce jest znane; tak dziala eksport
    int planned = 0, guessed = 0; // ile nut z planu, ile spoza pliku

    // Wzmocnienie utworu; poza znanym miejscem srednie, jakie wychodzi w utworach.
    float gain() const {
        const Arrangement* plan = fromStart && song && !song->empty() ? &song->front() : places.empty() ? nullptr : places.back().plan;
        return std::pow(10.0f, (plan ? plan->gain : 1.0f) / 20.0f);
    }

    // Wzmocnienie wszystkiego, co gra na szumie i DPCM. Nie czeka na rozpoznanie miejsca w utworze. Bez pliku gra tak glosno, jak w Sound Canvas VA.
    float drumGain() const {
        return song && !song->empty() ? std::pow(10.0f, (places.empty() ? song->front() : *places.back().plan).drumGain / 20.0f) : 1.0f;
    }

    void reset() {
        places.clear();
        planned = guessed = 0;
    }

    void route(std::vector<Note>& notes, double now) {
        const bool known = song && follow(notes, now);
        for (Note& n : notes) {
            if (n.decided) continue;
            n.decided = true;
            const auto [plan, i] = known ? lookUp(n) : Found{};
            if (!plan) {
                guessed++;
                n.voice = anyVoice(notes, n);
                for (Note& o : notes)
                    if (&o != &n && o.voice == n.voice) o.voice = -1;
                continue;
            }
            planned++;
            const Arrangement::SongNote& s = plan->notes[static_cast<size_t>(i)];
            n.lead = plan->leads(s.part);
            if (s.voice < 0) continue;
            for (Note& o : notes)
                if (&o != &n && o.voice == s.voice && !(o.decided && plan->shareChannel(lookUp(o).note, i))) o.voice = -1;
            n.voice = s.voice;
            n.arpeggio = s.arpOf >= 0;
        }
    }

private:
    struct Place { double from, offset; const Arrangement* plan; }; // od tej chwili silnika czas utworu = czas silnika + offset
    struct Found { const Arrangement* plan = nullptr; int note = -1; };
    static constexpr size_t ENOUGH = 3;
    std::vector<Place> places;

    // Nuta spoza pliku: kanal jej fali albo pierwszy wolny, a gdy wszystkie graja, ten z najstarsza nuta.
    int anyVoice(const std::vector<Note>& notes, const Note& n) const {
        std::array<double, MELODIC_VOICES> since;
        since.fill(-1.0); // wolny
        for (const Note& o : notes)
            if (o.voice >= 0) since[static_cast<size_t>(o.voice)] = o.start;
        std::vector<int> order = vrc6 ? std::vector<int>{PULSE1, PULSE2, VRC_PULSE1, VRC_PULSE2} : std::vector<int>{PULSE1, PULSE2};
        if (n.program->wave == Wave::Triangle) order.insert(order.begin(), TRIANGLE);
        if (vrc6) order.insert(n.program->wave == Wave::Saw ? order.begin() : order.end(), SAW);
        return *std::ranges::min_element(order, {}, [&](int v) { return since[static_cast<size_t>(v)]; });
    }

    Found lookUp(const Note& n) const {
        if (fromStart && song) {
            for (const Arrangement& plan : *song)
                if (const int i = plan.find(n.channel, n.key, n.start); i >= 0) return {&plan, i};
            return {};
        }
        for (size_t k = places.size(); k-- > 0;)
            if (places[k].from <= n.start + 0.013) {
                const int i = places[k].plan->find(n.channel, n.key, n.start + places[k].offset);
                return i < 0 ? Found{} : Found{places[k].plan, i};
            }
        return {};
    }

    // Upewnia sie, ze wiadomo, gdzie w utworze sa te nuty. false = nie wiadomo.
    bool follow(const std::vector<Note>& notes, double now) {
        if (fromStart) return true;
        std::vector<const Note*> fresh, lost;
        for (const Note& n : notes)
            if (!n.decided) fresh.push_back(&n);
        for (const Note* n : fresh)
            if (!lookUp(*n).plan) lost.push_back(n);
        if (lost.empty()) return true;
        // Pojedyncza obca nuta wsrod znanych to nie skok.
        if (lost.size() < ENOUGH && fresh.size() > 2 * lost.size()) return true;
        const double from = (*std::ranges::min_element(lost, {}, &Note::start))->start;
        double best = 0.0;
        Place place{};
        for (const Arrangement& plan : *song) {
            const auto count = [&](const Note* n) { const size_t c = plan.starts(n->channel, n->key).size(); return c ? c : SIZE_MAX; };
            const Note* rarest = *std::ranges::min_element(lost, {}, count);
            for (const int i : plan.starts(rarest->channel, rarest->key)) {
                const double offset = plan.notes[static_cast<size_t>(i)].start - rarest->start;
                const auto hits = std::ranges::count_if(lost, [&](const Note* n) { return plan.find(n->channel, n->key, n->start + offset) >= 0; });
                const double fit = static_cast<double>(hits) / static_cast<double>(lost.size());
                if (fit > best + 1e-9) best = fit, place = {from - 0.013, offset, &plan};
            }
        }
        if (best < 0.7) return false;
        std::erase_if(places, [&](const Place& p) { return p.from >= place.from; });
        places.push_back(place);
        while (places.size() > 1 && places[1].from < now - 2.0) places.erase(places.begin());
        return true;
    }
};
