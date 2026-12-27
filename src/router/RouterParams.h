#pragma once
#include <array>
#include <string_view>

// Wagi podzialu kanalow NES miedzy partie. Zakresy sluza strojeniu (tools/py/tune.py).
struct RouterParams {
    float loudness = 0.9f;   // wykladnik glosnosci partii (1 = sony)
    float melody = 3.0f;     // premia pierwszego glosu partii rozpoznanej jako melodia
    float bass = 0.3f;       // premia pierwszego glosu partii basowej
    float second = 0.5f;     // waga drugiego glosu tej samej partii (skladnik akordu)
    float further = 0.6f;    // kazdy kolejny glos wobec poprzedniego
    float doubled = 1.0f;    // ile traci partia grajaca unisono z wazniejsza
    float hold = 1.0f;       // s; tak dlugo partia trzyma kanal w pauzie
    float stick = 1.6f;      // przewaga dotychczasowego wlasciciela kanalu
    float chordGrip = 0.6f;  // jaka czesc tej przewagi maja dalsze glosy
    float quiet = 0.25f;     // na dB; cichsze nuty partii odpadaja pierwsze
    float mixed = 0.0f;      // dalszy glos partii na kanale o innej fali niz jej pierwszy glos
    float otherWave = 0.7f;  // dopasowanie partii do kanalu o innej fali
    float keepHeld = 2.0f;   // opor nuty, ktora nie dograla jeszcze polowy, przed nowa z tej samej partii
    float doomed = 1.5f;     // kara dla nuty, ktora przed polowa ustapi lepszej nucie swojej partii
    float drumSteal = 0.8f;  // ile nowe uderzenie musi byc warte wzgledem reszty starego

    struct Entry {
        std::string_view name;
        float RouterParams::*field;
        float min, max;
    };
    static const std::array<Entry, 15>& entries() {
        using P = RouterParams;
        static const std::array<Entry, 15> table = {{
            {"loudness", &P::loudness, 0.1f, 1.2f}, {"melody", &P::melody, 0.0f, 8.0f}, {"bass", &P::bass, 0.0f, 6.0f},
            {"second", &P::second, 0.1f, 0.95f}, {"further", &P::further, 0.3f, 0.95f}, {"doubled", &P::doubled, 0.0f, 1.0f},
            {"hold", &P::hold, 0.5f, 4.0f}, {"stick", &P::stick, 1.0f, 6.0f}, {"chordGrip", &P::chordGrip, 0.0f, 1.0f},
            {"quiet", &P::quiet, 0.0f, 0.5f}, {"mixed", &P::mixed, 0.0f, 1.0f},
            {"otherWave", &P::otherWave, 0.1f, 0.9f}, {"keepHeld", &P::keepHeld, 0.0f, 4.0f}, {"doomed", &P::doomed, 0.0f, 3.0f},
            {"drumSteal", &P::drumSteal, 0.3f, 1.5f},
        }};
        return table;
    }
};
