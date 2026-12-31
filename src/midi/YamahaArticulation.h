#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>

// Bank 8 keyboardow Yamahy (Tyros, PSR, Genos): brzmienia z technikami gry. Programy maja wlasna numeracje, a w MegaVoice (LSB
// ponizej 32) sila uderzenia wybiera technike, a nie glosnosc. Zakresy i numery: Tyros2 Data List, strony 4 i 11-14.
namespace yamaha {

inline constexpr int NOISES = 96; // MegaVoice: od C6 (u Yamahy C3 = 60) w gore sa szumy strun, progow, klap i oddechu

// Program GM o tym samym brzmieniu.
inline constexpr std::optional<uint8_t> gmProgram(uint8_t program, uint8_t bankLsb) {
    switch (program) {
    case 0: return 24;                                  // gitara nylonowa
    case 1: case 2: return 25;                          // stalowa, 12-strunowa i w wysokim stroju
    case 3: return 27;                                  // czysta elektryczna
    case 4: return 29;
    case 5: return 30;
    case 16: return 32;                                 // kontrabas i basy
    case 17: return 33;
    case 18: return 34;
    case 19: return 35;
    case 48: case 49: case 56: return program;          // smyczki i blacha jak w GM
    case 64: return 56;                                 // trabka
    case 82: return 66;                                 // saksofon tenorowy
    case 112: return bankLsb >= 32 ? std::optional<uint8_t>(6) : std::nullopt;  // klawesyn
    case 113: return bankLsb >= 32 ? std::optional<uint8_t>(18) : std::nullopt; // organy z glosnikiem obrotowym
    case 120: return bankLsb >= 32 ? std::optional<uint8_t>(88) : std::nullopt; // Magic Bell, wsrod padow
    default: return {};
    }
}

// Technika do velocity `last`, grana jak zwykla nuta o sile od `soft` do `loud`. Yamaha podaje tylko zakresy, glosnosci sa dobrane.
struct Technique { int last, soft, loud; };
inline constexpr std::array GUITAR{Technique{60, 45, 108}, Technique{75, 45, 55}, Technique{90, 60, 85}, Technique{120, 75, 100}, Technique{127, 60, 75}}; // zwykla, martwa, tlumiona, hammer i slide, flazolet
inline constexpr std::array DRIVEN{Technique{55, 60, 110}, Technique{120, 60, 90}, Technique{127, 70, 85}};                       // zwykla, tlumiona, flazolet
inline constexpr std::array BASS{Technique{80, 60, 112}, Technique{120, 45, 60}, Technique{127, 90, 110}};                       // zwykla, martwa, slap albo flazolet
inline constexpr std::array PICK_BASS{Technique{40, 60, 105}, Technique{80, 60, 90}, Technique{120, 45, 60}, Technique{127, 65, 80}}; // zwykla, tlumiona, martwa, flazolet
inline constexpr std::array ORCHESTRA{Technique{60, 45, 108}, Technique{127, 90, 105}};                                          // zwykla; legato, spiccato, shake, falls
inline constexpr std::array PLAIN{Technique{127, 1, 127}};                                                                       // wysoki stroj i 12 strun: sila to glosnosc

inline constexpr std::span<const Technique> techniques(uint8_t program) {
    switch (program) {
    case 2: return PLAIN;
    case 4: case 5: return DRIVEN;
    case 16: case 17: case 19: return BASS;
    case 18: return PICK_BASS;
    case 48: case 49: case 56: case 64: case 82: return ORCHESTRA;
    default: return GUITAR;
    }
}

// Zwykle velocity dla nuty MegaVoice; 0 = szum, ktorego nie gramy.
inline constexpr int velocityOf(uint8_t program, int key, int velocity) {
    if (key >= NOISES) return 0;
    int first = 1;
    for (const Technique& t : techniques(program)) {
        if (velocity <= t.last) return t.soft + (t.loud - t.soft) * (velocity - first) / (t.last - first);
        first = t.last + 1;
    }
    return velocity;
}

} // namespace yamaha
