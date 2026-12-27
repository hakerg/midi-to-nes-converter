// Zapisuje, co gra kazdy kanal NES: do ogladania i mierzenia spojnosci linii (tools/py/lines.py).
// Uzycie: trace <plik.mid> <wynik.csv> [params.txt]
// Wiersze: note,id,kanal,klawisz,start,koniec,velocity,program  oraz  voice,glos,id,start,koniec
#include "../src/Arranger.h"
#include "common/MidiFile.h"
#include "common/ParamsFile.h"
#include <iostream>
#include <map>
#include <memory>

int wmain(int argc, wchar_t** argv) try {
    if (argc < 3) {
        std::cerr << "trace <plik.mid> <wynik.csv>\n";
        return 1;
    }
    const MidiFile file(argv[1]);
    std::ofstream out{std::filesystem::path(argv[2])};
    auto arranger = std::make_unique<Arranger>();
    if (argc > 3) arranger->router.params = loadParams(argv[3]);
    constexpr double DT = Arranger::DT;
    struct Seen { int channel, key, velocity, program; double start, end; };
    std::map<int, Seen> notes;
    std::array<int, MELODIC_VOICES> current{};
    std::array<double, MELODIC_VOICES> since{};
    size_t next = 0, announced = 0;
    for (long tick = 0; tick * DT < file.duration + 1.0; tick++) {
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
        for (const Note& n : arranger->activeNotes())
            if (n.sounding || n.voice >= 0) {
                auto [it, isNew] = notes.try_emplace(n.id, n.channel, n.key, n.velocity, arranger->midi.channels[static_cast<size_t>(n.channel)].program, now, now);
                if (n.sounding) it->second.end = now + DT;
            }
        for (size_t v = 0; v < current.size(); v++) {
            const int id = arranger->voices[v].noteId;
            if (id == current[v]) continue;
            if (current[v]) out << "voice," << v << ',' << current[v] << ',' << since[v] << ',' << now << '\n';
            current[v] = id;
            since[v] = now;
        }
    }
    for (const auto& [id, n] : notes)
        out << "note," << id << ',' << n.channel << ',' << n.key << ',' << n.start << ',' << n.end << ',' << n.velocity << ',' << n.program << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
