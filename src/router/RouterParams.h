#pragma once
#include <array>
#include <string_view>

// Wagi podzialu kanalow NES miedzy partie, dostrojone do modelu GroovaScore (instrumental) na 112 utworach.
// second i further sa wyzsze, niz chce model: bez nich znikaja akordy. Zakresy sluza strojeniu.
struct RouterParams {
    float loudness = 0.571f;  // wykladnik glosnosci partii (1 = sony)
    float melody = 6.27f;     // premia pierwszego glosu partii rozpoznanej jako melodia
    float second = 0.87f;     // waga drugiego glosu tej samej partii (skladnik akordu)
    float further = 0.67f;    // kazdy kolejny glos wobec poprzedniego
    float doubled = 0.596f;   // ile traci partia grajaca unisono z wazniejsza
    float hold = 2.59f;       // s; tak dlugo partia trzyma kanal w pauzie
    float stick = 5.4f;       // przewaga dotychczasowego wlasciciela kanalu
    float chordGrip = 0.82f;  // jaka czesc tej przewagi maja dalsze glosy
    float otherWave = 0.239f; // dopasowanie partii do kanalu o innej fali
    float leave = 2.69f;      // kara: partia, ktora przed chwila grala, milknie
    float shift = 3.32f;      // kara za przejscie linii na inna fale
    float cut = 4.7f;         // kara za przerwanie nuty przed polowa
    float cutLate = 0.359f;   // ... i po polowie
    float top = 3.56f;        // kara za brak najwyzszej z glosnych nut calego utworu
    float unisonBass = 4.0f;  // przewaga partii trojkatnej, gdy inna gra z nia unisono
    float overload = 8.0f;    // kara za partie, ktora trojkat zagralby glosniej, niz ma brzmiec
    float drumSteal = 1.24f;  // ile nowe uderzenie musi byc warte wzgledem reszty starego

    struct Entry {
        std::string_view name;
        float RouterParams::*field;
        float min, max;
    };
    static const std::array<Entry, 17>& entries() {
        using P = RouterParams;
        static const std::array<Entry, 17> table = {{
            {"loudness", &P::loudness, 0.1f, 1.2f}, {"melody", &P::melody, 1.0f, 8.0f},
            {"second", &P::second, 0.1f, 0.95f}, {"further", &P::further, 0.3f, 0.95f}, {"doubled", &P::doubled, 0.0f, 1.0f},
            {"hold", &P::hold, 0.25f, 3.0f}, {"stick", &P::stick, 1.0f, 6.0f}, {"chordGrip", &P::chordGrip, 0.0f, 1.0f},
            {"otherWave", &P::otherWave, 0.1f, 0.9f},
            {"leave", &P::leave, 0.0f, 4.0f},
            {"shift", &P::shift, 0.0f, 4.0f}, {"cut", &P::cut, 0.0f, 8.0f}, {"cutLate", &P::cutLate, 0.0f, 2.0f},
            {"top", &P::top, 0.0f, 4.0f},
            {"unisonBass", &P::unisonBass, 1.0f, 8.0f}, {"overload", &P::overload, 0.0f, 16.0f}, {"drumSteal", &P::drumSteal, 0.3f, 1.5f},
        }};
        return table;
    }
};
