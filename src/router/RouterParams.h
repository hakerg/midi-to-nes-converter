#pragma once
#include <array>
#include <string_view>

// Wagi podzialu kanalow NES miedzy partie, dobrane przez tools/py/tune.py na 1047 utworach. Zakresy sluza strojeniu.
struct RouterParams {
    float loudness = 1.2f;   // wykladnik glosnosci partii (1 = sony)
    float melody = 0.23f;    // premia pierwszego glosu partii rozpoznanej jako melodia
    float bass = 0.016f;     // premia pierwszego glosu partii basowej
    float second = 0.95f;    // waga drugiego glosu tej samej partii (skladnik akordu)
    float further = 0.63f;   // kazdy kolejny glos wobec poprzedniego
    float doubled = 1.0f;    // ile traci partia grajaca unisono z wazniejsza
    float hold = 0.78f;      // s; tak dlugo partia trzyma kanal w pauzie
    float stick = 2.6f;      // przewaga dotychczasowego wlasciciela kanalu
    float chordGrip = 0.056f; // jaka czesc tej przewagi maja dalsze glosy
    float quiet = 0.0f;      // na dB; cichsze nuty partii odpadaja pierwsze
    float otherWave = 0.6f;  // dopasowanie partii do kanalu o innej fali
    float keepHeld = 6.0f;   // opor nuty, ktora nie dograla jeszcze polowy, przed nowa z tej samej partii
    float doomed = 1.2f;     // kara dla nuty, ktora przed polowa ustapi lepszej nucie swojej partii
    float unison = 6.7f;     // kara dla nuty akordu, ktora gra juz wazniejsza partia
    float reserve = 0.24f;   // ile warta jest rezerwacja kanalu dla partii, ktora milczy i zaraz nie wroci
    float legato = 0.081f;   // s; tak krotkie nakladanie sie nut to legato, a nie dwuglos
    float leave = 2.1f;      // kara: partia, ktora przed chwila grala, milknie
    float enter = 1.1f;      // kara: partia, ktora przed chwila pominieto, wchodzi w srodku linii
    float shift = 0.98f;     // kara za przejscie linii na inna fale
    float thin = 2.5f;       // kara: akord ma mniej glosow niz poprzedni rownie liczny
    float thick = 0.21f;     // kara: ma ich wiecej
    float cut = 7.1f;        // kara za przerwanie nuty przed polowa
    float cutLate = 0.88f;   // ... i po polowie
    float top = 1.8f;        // kara za brak najwyzszej z glosnych nut calego utworu
    float bottom = 0.84f;    // ... i najnizszej
    float drumSteal = 0.8f;  // ile nowe uderzenie musi byc warte wzgledem reszty starego

    struct Entry {
        std::string_view name;
        float RouterParams::*field;
        float min, max;
    };
    static const std::array<Entry, 26>& entries() {
        using P = RouterParams;
        static const std::array<Entry, 26> table = {{
            {"loudness", &P::loudness, 0.1f, 1.2f}, {"melody", &P::melody, 0.0f, 8.0f}, {"bass", &P::bass, 0.0f, 6.0f},
            {"second", &P::second, 0.1f, 0.95f}, {"further", &P::further, 0.3f, 0.95f}, {"doubled", &P::doubled, 0.0f, 1.0f},
            {"hold", &P::hold, 0.25f, 3.0f}, {"stick", &P::stick, 1.0f, 6.0f}, {"chordGrip", &P::chordGrip, 0.0f, 1.0f},
            {"quiet", &P::quiet, 0.0f, 0.5f}, {"otherWave", &P::otherWave, 0.1f, 0.9f}, {"keepHeld", &P::keepHeld, 0.0f, 8.0f}, {"doomed", &P::doomed, 0.0f, 3.0f},
            {"unison", &P::unison, 0.0f, 8.0f}, {"reserve", &P::reserve, 0.0f, 1.0f}, {"legato", &P::legato, 0.0f, 0.2f}, {"leave", &P::leave, 0.0f, 4.0f}, {"enter", &P::enter, 0.0f, 3.0f},
            {"shift", &P::shift, 0.0f, 4.0f}, {"thin", &P::thin, 0.0f, 6.0f}, {"thick", &P::thick, 0.0f, 3.0f}, {"cut", &P::cut, 0.0f, 8.0f}, {"cutLate", &P::cutLate, 0.0f, 2.0f},
            {"top", &P::top, 0.0f, 4.0f}, {"bottom", &P::bottom, 0.0f, 4.0f},
            {"drumSteal", &P::drumSteal, 0.3f, 1.5f},
        }};
        return table;
    }
};
