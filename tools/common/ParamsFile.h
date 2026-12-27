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
    return params;
}

inline MixParams loadMix(const std::filesystem::path& path) {
    MixParams mix;
    std::ifstream f(path);
    std::string name;
    for (float v; f >> name >> v;) {
        if (name == "volumeCurve") mix.volumeCurve = v;
        if (name == "melodicGain") mix.melodicGain = v;
        if (name == "envelopeDepth") mix.envelopeDepth = v;
        if (name == "lateFade") mix.lateFade = v;
        if (name == "drumCurve") mix.drumCurve = v;
        if (name == "highCut") mix.highCut = v;
    }
    return mix;
}
