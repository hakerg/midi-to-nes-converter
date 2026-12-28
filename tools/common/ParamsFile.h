#pragma once
#include "../../src/Arranger.h"
#include <filesystem>
#include <fstream>
#include <string>

// Plik tekstowy: "nazwa wartosc" w kazdym wierszu; brakujace parametry zostaja domyslne.
inline RouterParams loadParams(const std::filesystem::path& path) {
    RouterParams params;
    std::ifstream f(path);
    std::string name;
    for (float v; f >> name >> v;)
        for (const auto& e : RouterParams::entries())
            if (e.name == name)
                params.*e.field = v;
    f.clear(); f.seekg(0);
    for (float v; f >> name >> v;)
        for (const auto& e : ScoreParams::entries())
            if (e.name == name)
                defaultScore.*e.field = v;
    f.clear(); f.seekg(0);
    defaultArrange = {};
    for (float v; f >> name >> v;)
        for (const auto& e : ArrangeParams::entries())
            if (e.name == name)
                defaultArrange.*e.field = v;
    return params;
}
