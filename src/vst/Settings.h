#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// Ustawienia wtyczki jako parametry VST 0..1. Host zapisuje je w calosci (chunk), wiec mozna dodawac nowe na koncu listy.
class Settings {
public:
    enum Id { Volume, Detune, Vrc6, COUNT };

    struct Info {
        const char* name;  // do 7 znakow, tyle pokazuja hosty
        const char* unit;
        float initial, scale; // wartosc w jednostkach = parametr * scale
        bool toggle;
    };
    static constexpr std::array<Info, COUNT> INFO = {{
        {"Volume", "%", 0.5f, 100.0f, false},
        {"Detune", "", 1.0f, 1.0f, true},
        {"VRC6", "", 1.0f, 1.0f, true},
    }};

    Settings() {
        for (size_t i = 0; i < COUNT; i++) values[i] = INFO[i].initial;
    }

    static bool valid(int32_t id) { return id >= 0 && id < COUNT; }
    float get(int32_t id) const { return values[static_cast<size_t>(id)]; }
    void set(int32_t id, float v) {
        if (std::isfinite(v)) values[static_cast<size_t>(id)] = std::clamp(v, 0.0f, 1.0f);
    }
    float amount(int32_t id) const { return get(id) * INFO[static_cast<size_t>(id)].scale; }
    bool on(int32_t id) const { return get(id) >= 0.5f; }

    std::string text(int32_t id) const {
        if (INFO[static_cast<size_t>(id)].toggle) return on(id) ? "On" : "Off";
        return std::to_string(std::lround(amount(id)));
    }

    // "NVR8", liczba parametrow, parametry (little endian). Dawniejsze zapisy mialy tez opoznienie i analize utworu, a w "NVR6"
    // Detune byl liczba centow (0..30), a nie wlacznikiem.
    const std::vector<uint8_t>& save() {
        chunk.resize(8 + 4 * COUNT);
        const uint32_t count = COUNT;
        std::memcpy(chunk.data(), "NVR8", 4);
        std::memcpy(chunk.data() + 4, &count, 4);
        for (size_t i = 0; i < COUNT; i++) {
            const float v = values[i];
            std::memcpy(chunk.data() + 8 + 4 * i, &v, 4);
        }
        return chunk;
    }
    bool load(const void* data, size_t size) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        uint32_t count = 0;
        if (!bytes || size < 8) return false;
        const auto is = [bytes](const char* name) { return std::memcmp(bytes, name, 4) == 0; };
        if (!is("NVR6") && !is("NVR7") && !is("NVR8")) return false;
        static constexpr std::array<int32_t, 6> OLD = {Volume, -1, -1, -1, Detune, Vrc6};
        std::memcpy(&count, bytes + 4, 4);
        for (size_t i = 0; i < std::min<size_t>({count, is("NVR8") ? size_t{COUNT} : OLD.size(), (size - 8) / 4}); i++) {
            float v;
            std::memcpy(&v, bytes + 8 + 4 * i, 4);
            const int32_t id = is("NVR8") ? static_cast<int32_t>(i) : OLD[i];
            if (is("NVR6") && id == Detune) v = v * 30.0f >= 0.5f ? 1.0f : 0.0f;
            if (valid(id)) set(id, v);
        }
        return true;
    }

private:
    std::array<std::atomic<float>, COUNT> values; // okno i dzwiek moga dzialac w roznych watkach
    std::vector<uint8_t> chunk;
};
