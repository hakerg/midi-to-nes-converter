#pragma once
#include <cstddef>
#include <vector>

enum VoiceId { PULSE1, PULSE2, VRC_PULSE1, VRC_PULSE2, SAW, TRIANGLE, MELODIC_VOICES };
inline constexpr std::size_t PULSES = 4;

// Szerokosci pulse w skali VRC6: (n + 1) / 16.
inline constexpr int NARROW = 1, QUARTER = 3, HALF = 7;
// 5/16 i 7/16 ma tylko VRC6. Maja wszystkie harmoniczne, ktorych brakuje w 1/4 i 1/2, i wedlug oceny AI brzmia lepiej.
inline constexpr int FULL_QUARTER = 4, FULL_HALF = 6;

// Jak zagrac kazda nute utworu: Planner.h. Nuta gra do swojego konca albo do wejscia nastepnej na ten sam kanal.
struct Planned {
    int voice = -1;      // -1 = milczy
    int width = QUARTER; // szerokosc pulse
    int shift = 0;       // o ile poltonow wyzej, niz zapisano
};
struct Plan {
    bool isMt32 = false;
    std::vector<Planned> notes; // wedlug Note::id, od 1
    Planned of(int id) const { return static_cast<std::size_t>(id) <= notes.size() ? notes[static_cast<std::size_t>(id) - 1] : Planned{}; }
};
