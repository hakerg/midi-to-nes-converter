// Slyszalne usterki na minute (common/Faults.h) dla listy plikow MIDI: sciezki UTF-8, po jednej w wierszu,
// po tabulatorze opcjonalnie numer kanalu melodii.
//   faults <lista> [--params plik]... [--router perceptual|oldest|converter] [--each] [--where] [--seconds N]
//       --where wypisuje miejsca usterek melodii prowadzacej
//   faults <lista> --serve [--seconds N]    wektory parametrow ze stdin, usterki kazdego utworu na stdout (tune.py)
#include "common/BaselineRouters.h"
#include "common/Faults.h"
#include "common/Parallel.h"
#include "common/ParamsFile.h"
#include <iomanip>
#include <iostream>
#include <sstream>

struct Song {
    std::filesystem::path path;
    int melody = -1;
    std::unique_ptr<MidiFile> file;
};

int wmain(int argc, wchar_t** argv) try {
    if (argc < 2) {
        std::cerr << "faults <lista> [opcje], patrz naglowek pliku\n";
        return 1;
    }
    std::vector<std::filesystem::path> paramFiles;
    bool serve = false, each = false, where = false;
    std::wstring router = L"perceptual";
    double seconds = 1e9;
    for (int i = 2; i < argc; i++) {
        const std::wstring a = argv[i];
        if (a == L"--serve") serve = true;
        else if (a == L"--each") each = true;
        else if (a == L"--where") each = where = true;
        else if (a == L"--params" && i + 1 < argc) paramFiles.emplace_back(argv[++i]);
        else if (a == L"--router" && i + 1 < argc) router = argv[++i];
        else if (a == L"--seconds" && i + 1 < argc) seconds = std::stod(argv[++i]);
        else throw std::runtime_error("nieznana opcja");
    }
    std::vector<Song> songs;
    std::ifstream list{std::filesystem::path(argv[1])};
    for (std::string line; std::getline(list, line);) {
        if (line.empty()) continue;
        Song s;
        const size_t tab = line.find('\t');
        if (tab != std::string::npos) s.melody = std::stoi(line.substr(tab + 1));
        const std::string p = line.substr(0, tab);
        s.path = std::filesystem::path(std::u8string(p.begin(), p.end()));
        songs.push_back(std::move(s));
    }
    parallel(songs.size(), [&](size_t i) {
        try { songs[i].file = std::make_unique<MidiFile>(songs[i].path); } catch (const std::exception&) {}
    });
    const auto count = [&](const RouterParams& params) {
        std::vector<Faults> r(songs.size());
        parallel(songs.size(), [&](size_t i) {
            if (!songs[i].file) return;
            const MidiFile& file = *songs[i].file;
            r[i] = Faults(router == L"oldest"      ? Trace::of<baseline::StealOldest>(file, params, seconds)
                          : router == L"converter" ? Trace::of<baseline::ConverterRules>(file, params, seconds)
                                                   : Trace::of(file, params, seconds), songs[i].melody);
        });
        return r;
    };
    if (serve) {
        RouterParams params;
        for (const auto& e : RouterParams::entries()) std::cout << e.name << ' ' << params.*e.field << ' ' << e.min << ' ' << e.max << '\n';
        std::cout << "end " << songs.size() << std::endl;
        for (std::string line; std::getline(std::cin, line);) {
            std::istringstream in(line);
            for (const auto& e : RouterParams::entries()) in >> params.*e.field;
            for (const Faults& f : count(params)) {
                for (const double x : f.perMinute) std::cout << x << ' ';
                std::cout << f.voices << ' ';
            }
            std::cout << std::endl;
        }
        return 0;
    }
    std::cout << std::fixed << std::setprecision(1) << std::setw(14) << "";
    for (const auto name : Faults::NAMES) std::cout << std::setw(10) << name;
    std::cout << std::setw(10) << "RAZEM" << std::setw(10) << "kanalow" << "  | melodia prowadzaca: ucieta, brak, barwa, razem\n";
    const auto row = [](const Faults& f) {
        for (const double x : f.perMinute) std::cout << std::setw(10) << x;
        std::cout << std::setw(10) << f.total() << std::setw(10) << f.voices << "  | " << std::setw(6) << f.lead.cut << std::setw(6) << f.lead.missing << std::setw(6) << f.lead.wave << std::setw(6) << f.lead.total();
    };
    if (paramFiles.empty()) paramFiles.emplace_back();
    for (const auto& file : paramFiles) {
        const auto r = count(file.empty() ? RouterParams{} : loadParams(file));
        Faults mean;
        double right = 0.0, labelled = 0.0;
        std::vector<size_t> order;
        for (size_t i = 0; i < r.size(); i++) {
            if (!songs[i].file) continue;
            order.push_back(i);
            for (size_t k = 0; k < Faults::KINDS; k++) mean.perMinute[k] += r[i].perMinute[k];
            mean.voices += r[i].voices;
            mean.lead.cut += r[i].lead.cut; mean.lead.missing += r[i].lead.missing; mean.lead.wave += r[i].lead.wave;
            right += r[i].leadRight; labelled += songs[i].melody >= 0;
        }
        for (double& x : mean.perMinute) x /= static_cast<double>(order.size());
        mean.voices /= static_cast<double>(order.size());
        for (double* x : {&mean.lead.cut, &mean.lead.missing, &mean.lead.wave}) *x /= static_cast<double>(order.size());
        std::ranges::sort(order, std::greater{}, [&](size_t i) { return r[i].total(); });
        std::cout << std::left << std::setw(14) << (file.empty() ? "domyslne" : file.stem().string().substr(0, 13)) << std::right;
        row(mean);
        std::cout << "  mediana " << r[order[order.size() / 2]].total() << "  n " << order.size();
        if (labelled > 0.0) std::cout << "  rozpoznana " << 100.0 * right / labelled << '%';
        std::cout << '\n';
        if (each)
            for (const size_t i : order) {
                std::cout << std::setw(14) << "";
                row(r[i]);
                const auto name = songs[i].path.filename().u8string();
                std::cout << "  " << std::string(name.begin(), name.end()).substr(0, 70) << '\n';
                if (where)
                    for (const auto& s : r[i].spots) std::cout << "      " << s.kind << std::setprecision(2) << ' ' << s.time << std::setprecision(1) << " s, kanal " << s.channel << ", klawisz " << s.key << '\n';
            }
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
