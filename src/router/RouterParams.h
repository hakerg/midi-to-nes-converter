#pragma once
#include <array>
#include <string_view>

// Wagi podzialu kanalow NES miedzy partie. Zakresy sluza strojeniu (tools/py/tune.py).
struct RouterParams {
    float loudness = 0.9f;   // wykladnik glosnosci partii (1 = sony)
    float melody = 0.75f;     // premia pierwszego glosu partii rozpoznanej jako melodia
    float bass = 0.5f;       // premia pierwszego glosu partii basowej
    float second = 0.55f;    // waga drugiego glosu tej samej partii (skladnik akordu)
    float further = 0.55f;   // kazdy kolejny glos wobec poprzedniego
    float doubled = 1.0f;    // ile traci partia grajaca unisono z wazniejsza
    float hold = 1.0f;       // s; tak dlugo partia trzyma kanal w pauzie
    float stick = 1.5f;      // przewaga dotychczasowego wlasciciela kanalu
    float cut = 2.7f;        // dodatkowa przewaga, gdy wlasciciel akurat gra
    float otherWave = 0.3f;  // dopasowanie partii do kanalu o innej fali
    float drumSteal = 0.8f;  // ile nowe uderzenie musi byc warte wzgledem reszty starego

    struct Entry {
        std::string_view name;
        float RouterParams::*field;
        float min, max;
    };
    static const std::array<Entry, 11>& entries() {
        using P = RouterParams;
        static const std::array<Entry, 11> table = {{
            {"loudness", &P::loudness, 0.1f, 1.2f}, {"melody", &P::melody, 0.0f, 8.0f}, {"bass", &P::bass, 0.0f, 6.0f},
            {"second", &P::second, 0.1f, 0.95f}, {"further", &P::further, 0.3f, 0.95f}, {"doubled", &P::doubled, 0.0f, 1.0f},
            {"hold", &P::hold, 0.5f, 4.0f}, {"stick", &P::stick, 1.0f, 4.0f}, {"cut", &P::cut, 1.0f, 4.0f},
            {"otherWave", &P::otherWave, 0.1f, 0.9f}, {"drumSteal", &P::drumSteal, 0.3f, 1.5f},
        }};
        return table;
    }
};
