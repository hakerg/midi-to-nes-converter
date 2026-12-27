#pragma once
#include <array>
#include <string_view>

// Wagi podzialu kanalow NES miedzy partie, dobrane przez tools/py/tune.py na 1047 utworach. Zakresy sluza strojeniu.
struct RouterParams {
    float loudness = 1.2f;   // wykladnik glosnosci partii (1 = sony)
    float melody = 1.3f;     // premia pierwszego glosu partii rozpoznanej jako melodia
    float bass = 0.48f;      // premia pierwszego glosu partii basowej
    float second = 0.87f;    // waga drugiego glosu tej samej partii (skladnik akordu)
    float further = 0.67f;   // kazdy kolejny glos wobec poprzedniego
    float doubled = 1.0f;    // ile traci partia grajaca unisono z wazniejsza
    float hold = 0.63f;      // s; tak dlugo partia trzyma kanal w pauzie
    float stick = 4.0f;      // przewaga dotychczasowego wlasciciela kanalu
    float chordGrip = 0.19f; // jaka czesc tej przewagi maja dalsze glosy
    float quiet = 0.12f;     // na dB; cichsze nuty partii odpadaja pierwsze
    float otherWave = 0.6f;  // dopasowanie partii do kanalu o innej fali
    float keepHeld = 3.6f;   // opor nuty, ktora nie dograla jeszcze polowy, przed nowa z tej samej partii
    float doomed = 1.1f;     // kara dla nuty, ktora przed polowa ustapi lepszej nucie swojej partii
    float unison = 4.4f;     // kara dla nuty akordu, ktora gra juz wazniejsza partia
    float reserve = 0.2f;    // ile warta jest rezerwacja kanalu dla partii, ktora milczy i zaraz nie wroci
    float legato = 0.091f;   // s; tak krotkie nakladanie sie nut to legato, a nie dwuglos
    float leave = 1.4f;      // kara: partia, ktora przed chwila grala, milknie
    float enter = 0.87f;     // kara: partia, ktora przed chwila pominieto, wchodzi w srodku linii
    float shift = 0.7f;      // kara za przejscie linii na inna fale
    float thin = 1.9f;       // kara: akord ma mniej glosow niz poprzedni rownie liczny
    float thick = 0.25f;     // kara: ma ich wiecej
    float cut = 5.6f;        // kara za przerwanie nuty przed polowa
    float cutLate = 0.62f;   // ... i po polowie
    float top = 1.6f;        // kara za brak najwyzszej z glosnych nut calego utworu
    float bottom = 0.52f;    // ... i najnizszej
    float unisonBass = 4.0f; // przewaga partii trojkatnej, gdy inna gra z nia unisono
    float overload = 2.0f;   // kara za partie, ktora trojkat zagralby glosniej, niz ma brzmiec
    float drumSteal = 0.8f;  // ile nowe uderzenie musi byc warte wzgledem reszty starego

    struct Entry {
        std::string_view name;
        float RouterParams::*field;
        float min, max;
    };
    static const std::array<Entry, 28>& entries() {
        using P = RouterParams;
        static const std::array<Entry, 28> table = {{
            {"loudness", &P::loudness, 0.1f, 1.2f}, {"melody", &P::melody, 1.0f, 8.0f}, {"bass", &P::bass, 0.4f, 6.0f},
            {"second", &P::second, 0.1f, 0.95f}, {"further", &P::further, 0.3f, 0.95f}, {"doubled", &P::doubled, 0.0f, 1.0f},
            {"hold", &P::hold, 0.25f, 3.0f}, {"stick", &P::stick, 1.0f, 6.0f}, {"chordGrip", &P::chordGrip, 0.0f, 1.0f},
            {"quiet", &P::quiet, 0.0f, 0.5f}, {"otherWave", &P::otherWave, 0.1f, 0.9f}, {"keepHeld", &P::keepHeld, 0.0f, 8.0f}, {"doomed", &P::doomed, 0.0f, 3.0f},
            {"unison", &P::unison, 0.0f, 8.0f}, {"reserve", &P::reserve, 0.0f, 1.0f}, {"legato", &P::legato, 0.0f, 0.2f}, {"leave", &P::leave, 0.0f, 4.0f}, {"enter", &P::enter, 0.0f, 3.0f},
            {"shift", &P::shift, 0.0f, 4.0f}, {"thin", &P::thin, 0.0f, 6.0f}, {"thick", &P::thick, 0.0f, 3.0f}, {"cut", &P::cut, 0.0f, 8.0f}, {"cutLate", &P::cutLate, 0.0f, 2.0f},
            {"top", &P::top, 0.0f, 4.0f}, {"bottom", &P::bottom, 0.0f, 4.0f},
            {"unisonBass", &P::unisonBass, 1.0f, 8.0f}, {"overload", &P::overload, 0.0f, 8.0f}, {"drumSteal", &P::drumSteal, 0.3f, 1.5f},
        }};
        return table;
    }
};
