#pragma once
#include <array>
#include <cstdint>
#include <span>

// Co w jednym takcie silnika ma byc w rejestrach ukladu. Z tego gra emulator i z tego powstaja pliki NSF i NES.
struct ChipState {
    struct Pulse {
        uint8_t duty = 0, volume = 0; // 2A03: duty 0..2 (12.5%, 25%, 50%), VRC6: 0..7
        uint16_t period = 0;
        bool operator==(const Pulse&) const = default;
    };
    struct Triangle {
        bool on = false;
        uint16_t period = 0;
        bool operator==(const Triangle&) const = default;
    };
    struct Noise {
        uint8_t volume = 0, period = 0;
        bool shortMode = false;
        bool operator==(const Noise&) const = default;
    };
    struct Saw {
        uint8_t rate = 0; // 0..42
        uint16_t period = 0;
        bool operator==(const Saw&) const = default;
    };
    // DPCM to zdarzenia, nie stan: probka gra sama, az sie skonczy.
    enum class Dpcm : uint8_t { None, Play, Stop, Level };

    std::array<Pulse, 2> pulse, vrcPulse;
    Triangle triangle;
    Noise noise;
    Saw saw;
    Dpcm dpcm = Dpcm::None;
    std::span<const uint8_t> sample; // Play
    uint8_t sampleRate = 0;          // Play
    uint8_t level = 0;               // poziom $4011; przy Level nowy, przy Play ten, od ktorego zaczyna sie probka, poza tym obecny
};
