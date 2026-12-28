#pragma once
#include "ScoreRouter.h"
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>

// Plany utworow ulozone z gory (tools/py/plan_songs.py): przy jakich ustawieniach routera i wypelnieniach dany utwor brzmi
// najlepiej wedlug modelu AI. Wiersz pliku: skrot zawartosci pliku MIDI i pary "nazwa wartosc" (ScoreParams::set).
namespace songplans {

inline uint64_t hashOf(const std::filesystem::path& song) { // FNV-1a
    std::ifstream in(song, std::ios::binary);
    uint64_t h = 14695981039346656037ull;
    for (std::istreambuf_iterator<char> i(in), end; i != end; ++i)
        h = (h ^ static_cast<uint8_t>(*i)) * 1099511628211ull;
    return h;
}

inline std::optional<ScoreParams> find(const std::filesystem::path& plans, const std::filesystem::path& song) {
    std::ifstream in(plans);
    if (!in || !std::filesystem::is_regular_file(song))
        return std::nullopt;
    char key[17];
    std::snprintf(key, sizeof key, "%016llx", static_cast<unsigned long long>(hashOf(song)));
    for (std::string line; std::getline(in, line);) {
        if (!line.starts_with(key))
            continue;
        ScoreParams score = defaultScore;
        std::istringstream values(line.substr(16));
        std::string name;
        for (float v; values >> name >> v;)
            score.set(name, v);
        return score;
    }
    return std::nullopt;
}

} // namespace songplans
