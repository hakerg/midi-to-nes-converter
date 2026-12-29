#pragma once
#include "../../src/Arranger.h"
#include <filesystem>
#include <fstream>
#include <string>

// Plik tekstowy: "nazwa wartosc" w kazdym wierszu; brakujace parametry zostaja domyslne.
inline void loadParams(const std::filesystem::path& path) {
    std::ifstream f(path);
    std::string name;
    defaultArrange = {};
    for (float v; f >> name >> v;)
        for (const auto& e : ArrangeParams::entries())
            if (e.name == name)
                defaultArrange.*e.field = v;
}
