// Dane dla tools/py/plan_songs.py: partie utworu, a potem dla kazdego pliku parametrow miary, ktorych plan nie moze pogorszyc.
//   plan <plik.mid> <sekundy> [params]...
//   plan <plik.mid> <sekundy> --length      dlugosc utworu
// Najpierw liczba partii i wiersze: kanal, instrument, czas grania, fala, wypelnienie. Potem na kazdy plik parametrow wiersz:
// zagrana czesc melodii, basu, gornych glosow partii i wszystkich nut (czas razy glosnosc), usterki melodii prowadzacej na
// minute: uciete i razem.
#include "common/Faults.h"
#include "common/ParamsFile.h"
#include <iostream>

namespace {

struct Heard {
    double start, end;
    float pitch, level;
    int part;
    const Program* program;
    double played = 0.0;
    bool top = false, low = false, line = false;
};

// Gra utwor bez dzwieku i mierzy, jak dlugo bylo slychac kazda nute.
std::vector<Heard> listen(const MidiFile& file, const RouterParams& params, double limit) {
    auto arranger = std::make_unique<Arranger>();
    arranger->router.params = params;
    arranger->router.score = defaultScore;
    std::map<int, Heard> notes;
    size_t announced = 0, next = 0;
    constexpr double DT = Arranger::DT;
    for (long tick = 0; tick * DT < limit; tick++) {
        const double now = tick * DT;
        for (; announced < file.events.size() && file.events[announced].seconds <= now + Arranger::LOOKAHEAD_TICKS * DT; announced++) {
            const MidiFileEvent& e = file.events[announced];
            e.status == 0xF0 ? arranger->announce(e.sysex) : arranger->announce(e.status, e.d1, e.d2, std::ceil(e.seconds / DT) * DT);
        }
        for (; next < file.events.size() && file.events[next].seconds <= now; next++) {
            const MidiFileEvent& e = file.events[next];
            e.status == 0xF0 ? arranger->sysEx(e.sysex) : arranger->midiMessage(e.status, e.d1, e.d2);
        }
        arranger->tick();
        for (const Note& n : arranger->activeNotes()) {
            const auto [it, isNew] = notes.try_emplace(n.id, Heard{now, now, n.pitch, n.level, ScoreParams::partOf(n), n.program});
            if (n.keyDown) it->second.end = now + DT;
            if (n.voice >= 0 && n.keyDown) it->second.played += DT;
        }
    }
    std::vector<Heard> list;
    for (const auto& [id, n] : notes) list.push_back(n);
    return list;
}

// Role nut: najwyzsza i najnizsza z glosnych oraz gorny glos kazdej partii.
void findRoles(std::vector<Heard>& notes) {
    for (size_t i = 0; i < notes.size(); i++) {
        Heard& n = notes[i];
        float loudest = n.level;
        bool above = false, below = false, over = false;
        const auto look = [&](const Heard& o) {
            if (&o == &n || o.start > n.start + Arranger::CHORD || o.end < n.start + 0.05) return;
            loudest = std::max(loudest, o.level);
            over |= o.part == n.part && o.pitch > n.pitch + 0.5f;
        };
        const size_t from = i > 200 ? i - 200 : 0, to = std::min(notes.size(), i + 40);
        for (size_t k = from; k < to; k++) look(notes[k]);
        for (size_t k = from; k < to; k++) {
            const Heard& o = notes[k];
            if (o.start > n.start + Arranger::CHORD || o.end < n.start + 0.05 || o.level < loudest - 13.0f) continue;
            above |= o.pitch > n.pitch + 0.5f;
            below |= o.pitch < n.pitch - 0.5f;
        }
        n.top = !above && n.level > loudest - 13.0f;
        n.low = !below && n.level > loudest - 13.0f;
        n.line = !over;
    }
}

} // namespace

int wmain(int argc, wchar_t** argv) try {
    if (argc < 3) {
        std::cerr << "plan <plik.mid> <sekundy> [params]...\n";
        return 1;
    }
    const MidiFile file(argv[1]);
    if (argc > 3 && std::wstring_view(argv[3]) == L"--length") {
        std::cout << file.duration << '\n';
        return 0;
    }
    const double limit = std::min(std::stod(argv[2]), file.duration + 0.5);
    const ScoreParams plain = defaultScore;
    std::map<int, std::pair<double, const Program*>> parts;
    for (const Heard& n : listen(file, {}, limit)) {
        auto& [time, program] = parts[n.part];
        time += std::min(n.end - n.start, 4.0);
        program = n.program;
    }
    std::cout << parts.size() << '\n';
    for (const auto& [part, p] : parts)
        std::cout << part / 128 << ' ' << part % 128 << ' ' << p.first << ' ' << static_cast<int>(p.second->wave) << ' ' << static_cast<int>(p.second->duty) << '\n';
    for (int f = 3; f < argc; f++) {
        defaultScore = plain;
        const RouterParams params = loadParams(argv[f]);
        auto notes = listen(file, params, limit);
        findRoles(notes);
        std::array<double, 4> played{}, all{};
        for (const Heard& n : notes) {
            const double weight = std::exp2(n.level / 10.0f);
            const std::array in = {n.top, n.low, n.line, true};
            for (size_t k = 0; k < 4; k++)
                if (in[k]) played[k] += n.played * weight, all[k] += (n.end - n.start) * weight;
        }
        for (size_t k = 0; k < 4; k++) std::cout << (all[k] > 0.0 ? played[k] / all[k] : 1.0) << ' ';
        const Faults faults(Trace::of(file, params, limit), -1);
        std::cout << faults.lead.cut << ' ' << faults.lead.total() << '\n';
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
