#pragma once
#include "../../src/Arranger.h"
#include <filesystem>
#include <fstream>
#include <string>

// Plik tekstowy: "nazwa wartosc" w kazdym wierszu; brakujace parametry zostaja domyslne.
inline RouterParams loadParams(const std::filesystem::path& path) {
    static const ScoreParams plain = defaultScore;
    defaultScore = plain;
    RouterParams params;
    std::ifstream f(path);
    std::string name;
    for (float v; f >> name >> v;)
        for (const auto& e : RouterParams::entries())
            if (e.name == name)
                params.*e.field = v;
    f.clear(); f.seekg(0);
    for (float v; f >> name >> v;)
        defaultScore.set(name, v);
    return params;
}
