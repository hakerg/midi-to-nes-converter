#pragma once
#include <array>
#include <cstdint>
#include <span>

// Roland MT-32 i pokrewne (CM-32L, CM-64, LAPC-I): starsze od GM, z wlasna kolejnoscia 128 brzmien.
namespace mt32 {

// Program GM o podobnym brzmieniu; wedlug tablicy _mt32ToGm ze ScummVM (audio/mididrv.cpp).
inline constexpr std::array<uint8_t, 128> GM_PROGRAM = {
    0, 1, 0, 2, 4, 4, 5, 3, 16, 17, 18, 16, 16, 19, 20, 21,                 // fortepiany, organy
    6, 6, 6, 7, 7, 7, 8, 112, 62, 62, 63, 63, 38, 38, 39, 39,               // klawesyny, czelesty, blacha i basy syntetyczne
    88, 95, 52, 98, 97, 99, 14, 54, 102, 96, 53, 102, 81, 100, 14, 80,      // syntezatory
    48, 48, 49, 45, 41, 40, 42, 42, 43, 46, 45, 24, 25, 28, 27, 104,        // smyczki, harfy, gitary
    32, 32, 34, 33, 36, 37, 35, 35, 79, 73, 72, 72, 74, 75, 64, 65,         // basy, flety
    66, 67, 71, 71, 68, 69, 70, 22, 56, 59, 57, 57, 60, 60, 58, 61,         // stroikowe, blacha
    61, 11, 11, 98, 14, 9, 14, 13, 12, 107, 107, 77, 78, 78, 76, 76,        // sztabkowe, instrumenty swiata
    47, 117, 127, 118, 118, 116, 115, 119, 115, 112, 55, 124, 123, 0, 14, 117}; // perkusyjne i efekty

// Po wlaczeniu kanaly 2..9 maja juz wybrane instrumenty, a pitch bend siega oktawy.
inline constexpr std::array<uint8_t, 8> START_PROGRAMS = {68, 48, 95, 78, 41, 3, 110, 122};
inline constexpr float BEND_RANGE = 12.0f;

// Zapis brzmien, rytmu, patchy albo napisu na wyswietlaczu. Sam reset (7Fh) i ustawienia systemu (10h) wysylaja tez sekwencery w utworach GM.
inline constexpr bool isOwnData(std::span<const uint8_t> d) {
    return d.size() >= 9 && d[1] == 0x41 && d[3] == 0x16 && d[4] == 0x12 && (d[5] == 3 || d[5] == 4 || d[5] == 5 || d[5] == 8 || d[5] == 0x20);
}

} // namespace mt32
