#pragma once
#include <array>
#include <string_view>

// Wagi routingu. Wartosci domyslne sa wynikiem strojenia (tools/py/tune.py) na korpusie MIDI.
struct RouterParams {
    // Waznosc nuty (log-liniowo)
    float loudness = 0.65f;       // wykladnik glosnosci (sony)
    float melody = 4.00f;         // kanal rozpoznany jako melodia
    float melodyInner = 0.59f;    // ile z tego dostaja nizsze dzwieki akordu w kanale melodii
    float bass = 0.88f;           // najnizszy dzwiek kanalu basowego
    float topVoice = 0.77f;       // najwyzszy dzwiek calej faktury
    float onset = 0.59f;          // swiezy atak
    float onsetTau = 0.05f;       // s
    float released = -4.48f;      // nuta juz puszczona, wybrzmiewa
    float presence = 0.67f;       // kanal, ktory dotad bylo slychac, ma byc slyszalny dalej
    // Nadmiarowosc wzgledem nut juz wybranych (mnozniki)
    float unison = 0.35f;
    float octave = 0.97f;
    float sameChannel = 0.84f;
    float masking = 0.61f;        // sila maskowania przez glosniejszego sasiada
    // Ciaglosc
    float hysteresis = 0.70f;     // premia za pozostanie na kanale NES
    float cutPenalty = 0.54f;     // dodatkowa premia tuz po ataku
    float cutTau = 0.10f;         // s
    float migrate = 0.67f;        // koszt przeniesienia grajacej nuty na inny kanal NES
    float lateEntry = 0.30f;      // mnoznik dla nuty wchodzacej juz po ataku
    float affinity = 0.27f;       // premia za kanal NES, ktory gral ostatnio te sama partie
    // Dopasowanie barwy
    float triangleFit = 0.42f;    // partia "pulse" na trojkacie
    float sawFit = 0.51f;         // partia "pulse" na pile
    float pulseBass = 0.43f;      // partia basowa na pulse
    float sawBass = 0.52f;        // partia basowa na pile
    float triangleDecay = 0.53f;// trojkat nie umie gasnac
    // Perkusja
    float drumSteal = 0.8f;       // ile nowe uderzenie musi byc warte wzgledem reszty starego

    struct Entry {
        std::string_view name;
        float RouterParams::*field;
        float min, max;
    };
    static const std::array<Entry, 25>& entries() {
        using P = RouterParams;
        static const std::array<Entry, 25> table = {{
            {"loudness", &P::loudness, 0.1f, 1.5f},     {"melody", &P::melody, 0.0f, 4.0f},
            {"melodyInner", &P::melodyInner, 0.0f, 1.0f}, {"bass", &P::bass, 0.0f, 4.0f},
            {"topVoice", &P::topVoice, 0.0f, 2.0f},     {"onset", &P::onset, 0.5f, 3.0f},
            {"onsetTau", &P::onsetTau, 0.05f, 1.5f},    {"released", &P::released, -5.0f, -0.5f},
            {"presence", &P::presence, 0.0f, 3.0f},     {"unison", &P::unison, 0.02f, 1.0f},
            {"octave", &P::octave, 0.1f, 1.0f},         {"sameChannel", &P::sameChannel, 0.3f, 1.0f},
            {"masking", &P::masking, 0.0f, 1.0f},       {"hysteresis", &P::hysteresis, 0.0f, 1.5f},
            {"cutPenalty", &P::cutPenalty, 0.0f, 4.0f}, {"cutTau", &P::cutTau, 0.03f, 0.8f},
            {"migrate", &P::migrate, 0.0f, 1.0f},       {"lateEntry", &P::lateEntry, 0.0f, 1.0f},
            {"affinity", &P::affinity, 0.0f, 0.6f},     {"triangleFit", &P::triangleFit, 0.05f, 1.0f},
            {"sawFit", &P::sawFit, 0.2f, 1.0f},         {"pulseBass", &P::pulseBass, 0.2f, 1.0f},
            {"sawBass", &P::sawBass, 0.2f, 1.0f},       {"triangleDecay", &P::triangleDecay, 0.1f, 1.0f},
            {"drumSteal", &P::drumSteal, 0.3f, 1.5f},
        }};
        return table;
    }
};
