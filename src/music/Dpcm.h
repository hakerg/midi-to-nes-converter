#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

// ============================================================================
// Dzwieki perkusji leza w programie jako zwykle nagrania. Bajty dla kanalu DPCM powstaja z nich dopiero przed zagraniem,
// dzieki czemu ten sam dzwiek moze byc cichszy, wyzszy albo zmiksowany z tymi, ktore wlasnie brzmia.
// ============================================================================
struct RawSound {
    const uint8_t* data = nullptr; // 8 bitow, 128 = cisza
    int size = 0, rate = 0;
    int quietest = 0; // dB; ciszej szum DPCM, zawsze tak samo glosny, bylby glosniejszy od dzwieku
    bool low = false; // sam dol, bez niczego, co zakryloby szum DPCM

    constexpr RawSound() = default;
    // Plik WAV mono, 8 bitow, naglowek 44 bajty (tools/py/gen_samples.py)
    template <size_t N> constexpr RawSound(const uint8_t (&wav)[N], int quietest)
        : data(wav + 44), size(static_cast<int>(N) - 44), rate(wav[24] | wav[25] << 8 | wav[26] << 16), quietest(quietest) {
        int crossings = 0;
        const int part = std::min(size, rate / 10);
        for (int i = 1; i < part; i++) crossings += (data[i] > 128) != (data[i - 1] > 128);
        low = crossings * rate < 800 * part; // ponizej 400 Hz
    }

    float seconds(float semitones = 0.0f) const { return static_cast<float>(size) / static_cast<float>(rate) * std::exp2f(-semitones / 12.0f); }
    float at(double i) const { // -1..1
        const auto k = static_cast<int>(i);
        if (k + 1 >= size) return 0.0f;
        const auto a = static_cast<float>(data[k]), b = static_cast<float>(data[k + 1]);
        return (a + (b - a) * static_cast<float>(i - k) - 128.0f) / 127.0f;
    }
    float loudestAfter(double i) const {
        int most = 0;
        for (int k = static_cast<int>(i); k < size; k++) most = std::max(most, std::abs(data[k] - 128));
        return static_cast<float>(most) / 127.0f;
    }
};

namespace dpcm {

inline constexpr double RATE = 1789773.0 / 54; // bitow na sekunde przy najwyzszej predkosci (indeks 15); innej nie uzywamy
inline constexpr int REST = 64, SWING = 62;    // srodek i wychylenie licznika $4011
inline constexpr float CRACKLE = 4.0f;        // ogon niskiego dzwieku cichszy niz tyle krokow licznika to juz same trzaski
inline constexpr int MOST_BYTES = 4081;     // najdluzsza probka, 0,98 s

struct Layer {
    const RawSound* sound = nullptr;
    int cents = 0;       // przestrojenie
    int decibels = 0;    // 0 = nagranie na pelnym wychyleniu
    int milliseconds = 0; // ile juz zagrano: ogon uderzenia, ktore przerwalo nowe
    auto operator<=>(const Layer&) const = default;

    float gain() const { return std::pow(10.0f, static_cast<float>(decibels) / 20.0f); }
    double step() const { return sound->rate / RATE * std::exp2(cents / 1200.0); } // probek nagrania na bit
    double start() const { return milliseconds / 1000.0 * RATE * step(); }
    double end() const { // probka nagrania, na ktorej dzwiek sie konczy
        if (!sound->low) return sound->size;
        const float loudest = gain() * SWING, quiet = std::min(CRACKLE, 0.4f * loudest) / loudest * 127.0f;
        int last = sound->size;
        while (last > 0 && static_cast<float>(std::abs(sound->data[last - 1] - 128)) < quiet) last--;
        return last;
    }
    float peak() const { return start() < end() ? gain() * sound->loudestAfter(start()) : 0.0f; } // tego, co zostalo, 0..1
};

// Jak dokladnie miksowac. Wtyczka robi to najdokladniej; w pliku miesci sie tylko tyle roznych probek, wiec eksport bierze
// pierwszy stopien, przy ktorym jest ich dosc malo.
struct Detail {
    int decibels = 1, milliseconds = 1; // zaokraglenie glosnosci i polozenia ogona
    float quietestTail = 1.0f / 31.0f;  // cichszych ogonow nie ma w miksie; 1/31 to jeden krok licznika
    bool single = false;                // z uderzen w jednej chwili tylko najglosniejsze
};
inline constexpr std::array DETAILS = {Detail{}, Detail{2, 8, 0.06f}, Detail{3, 16, 0.12f}, Detail{4, 33, 0.25f}, Detail{4, 1, 9.0f}, Detail{8, 1, 9.0f}, Detail{8, 1, 9.0f, true}, Detail{16, 1, 9.0f, true}};

struct Bits {
    std::vector<uint8_t> data;
    uint8_t start = REST; // poziom licznika, od ktorego probka sie zaczyna
    size_t size() const { return data.size(); }
};

inline Bits convert(const std::vector<Layer>& layers) {
    struct Voice { const RawSound* sound; double at, step, end; float gain; };
    std::vector<Voice> voices;
    double bits = 0.0;
    for (const Layer& l : layers) {
        voices.push_back({l.sound, l.start(), l.step(), l.end(), l.gain() * SWING});
        bits = std::max(bits, (voices.back().end - voices.back().at) / voices.back().step);
    }
    const int bytes = std::clamp(static_cast<int>(bits / 128.0) + 1, 1, MOST_BYTES / 16) * 16 + 1; // sprzet gra 16n + 1 bajtow
    const auto total = static_cast<double>(bytes * 8), fade = 0.03 * RATE; // za dlugie nagranie konczy sie lagodnie
    const auto wave = [&](double bit) {
        float sum = 0.0f;
        for (const Voice& v : voices) {
            const double at = v.at + bit * v.step;
            if (at < v.end) sum += v.gain * v.sound->at(at) * static_cast<float>(std::min(1.0, (v.end - at) / (0.012 * v.sound->rate)));
        }
        return sum * static_cast<float>(std::min(1.0, (total - bit) / fade));
    };
    // Ogon przerwanej probki zaczyna sie mniej wiecej tam, gdzie stanal licznik; poza tym na srodku.
    int level = REST + 2 * static_cast<int>(std::lround(std::clamp(wave(0.0), -62.0f, 62.0f) / 2.0f));
    Bits made{{}, static_cast<uint8_t>(level)};
    std::vector<uint8_t>& out = made.data;
    out.reserve(static_cast<size_t>(bytes));
    for (int i = 0; i < bytes * 8; i++) {
        if (i % 8 == 0) out.push_back(0);
        const bool up = REST + wave(static_cast<double>(i + 1)) > static_cast<float>(level);
        if (up ? level < 126 : level > 1) level += up ? 2 : -2;
        out.back() = static_cast<uint8_t>(out.back() | up << (i & 7));
    }
    return made;
}

// Raz zrobiona probka zostaje w pamieci: eksport rozpoznaje ja po adresie.
inline const Bits& encode(std::vector<Layer> layers) {
    static std::mutex guard;
    static std::map<std::vector<Layer>, std::unique_ptr<const Bits>> ready;
    std::ranges::sort(layers);
    const std::scoped_lock lock(guard);
    auto& bits = ready[layers];
    if (!bits) bits = std::make_unique<const Bits>(convert(layers));
    return *bits;
}

} // namespace dpcm
