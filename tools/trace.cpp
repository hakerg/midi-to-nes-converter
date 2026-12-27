// Zapisuje, co gra kazdy kanal NES: do ogladania (tools/py/roll.py).
// Uzycie: trace <plik.mid> <wynik.csv> [params.txt]
// Wiersze: note,id,kanal,klawisz,start,koniec,velocity,program,dB  oraz  voice,glos,id,start,koniec,barwa,amplituda
#include "common/ParamsFile.h"
#include "common/Trace.h"
#include <iostream>

int wmain(int argc, wchar_t** argv) try {
    if (argc < 3) {
        std::cerr << "trace <plik.mid> <wynik.csv> [params.txt]\n";
        return 1;
    }
    const Trace trace = Trace::of(MidiFile(argv[1]), argc > 3 ? loadParams(argv[3]) : RouterParams{});
    std::ofstream out{std::filesystem::path(argv[2])};
    for (const auto& s : trace.segments)
        out << "voice," << s.voice << ',' << s.note << ',' << s.start << ',' << s.end << ',' << s.timbre << ',' << s.amplitude << '\n';
    for (const auto& n : trace.notes)
        out << "note," << n.id << ',' << n.channel << ',' << n.key << ',' << n.start << ',' << n.end << ',' << n.velocity << ',' << n.program << ',' << n.level << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
