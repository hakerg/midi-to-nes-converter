// Porownuje uproszczony uklad z oryginalem: te same ustawienia trafiaja do NesChip i do prawdziwych
// klas APU/VRC6Audio z NitroNES taktowanych cykl po cyklu. Buduje sie, gdy obok lezy repo NitroNES.
#include "../src/chip/NesChip.h"
#include "../src/music/SampleData.h"
#include "core/APU.h"
#include "core/NESBus.h"
#include "core/audio_extensions/VRC6Audio.h"
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

constexpr int RATE = 48000, SECONDS = 1;

// Wzorzec: APU taktowane co cykl.
static std::vector<double> reference(const std::function<void(APU&, VRC6Audio&)>& setup, std::span<const uint8_t> sample = {}) {
    static AudioSettings settings;
    NESBus::instance().audio = &settings;
    APU apu;
    VRC6Audio vrc;
    vrc.setSettings(settings);
    apu.triangle.seqPos = 15; // NesChip zaczyna od ciszy, a emulator od szczytu trojkata
    apu.writeData(0x4015, 0x0F, false);
    apu.writeData(0x4011, 64, false); // NesChip::DMC_REST: poziom DPCM przycisza trojkat i szum
    setup(apu, vrc);
    BlipBuffer blip; // ten sam resampler co w NesChip, wiec porownujemy sama logike kanalow
    blip.prepare(RATE * SECONDS);
    float level = apu.getOutputSample();
    size_t byte = 0;
    const long cycles = static_cast<long>(NesChip::CPU_CLOCK * SECONDS) - 1;
    for (long c = 0; c < cycles; c++) {
        if (!sample.empty() && apu.dmcReadyForFetch() && apu.dmcHasBytesRemaining() && byte < sample.size())
            apu.loadDMCSample(sample[byte++]);
        apu.clock(c & 1);
        vrc.clock();
        const float now = apu.getOutputSample() + vrc.output();
        if (now != level)
            blip.addDelta(static_cast<double>(c) * RATE / NesChip::CPU_CLOCK, now - level);
        level = now;
    }
    std::vector<float> buffer(RATE * SECONDS);
    blip.read(buffer.data(), RATE * SECONDS, 1.0f);
    return {buffer.begin(), buffer.end()};
}

static std::vector<double> ours(const std::function<void(NesChip&)>& setup) {
    NesChip chip;
    chip.init(RATE, 512);
    setup(chip);
    std::vector<float> buffer(RATE * SECONDS);
    for (int i = 0; i < RATE * SECONDS; i += 200)
        chip.render(buffer.data() + i, 200, 1.0f);
    return {buffer.begin(), buffer.end()};
}

struct Stats { double mean, rms, crossings; };
static Stats stats(const std::vector<double>& x) {
    Stats s{};
    const size_t from = RATE / 10;
    const auto n = static_cast<double>(x.size() - from);
    for (size_t i = from; i < x.size(); i++) s.mean += x[i] / n;
    for (size_t i = from; i < x.size(); i++) s.rms += (x[i] - s.mean) * (x[i] - s.mean) / n;
    s.rms = std::sqrt(s.rms);
    bool high = false; // przejscia przez srednia z histereza = wysokosc
    for (size_t i = from; i < x.size(); i++) {
        if (!high && x[i] > s.mean + 0.2 * s.rms) { high = true; s.crossings++; }
        if (high && x[i] < s.mean - 0.2 * s.rms) high = false;
    }
    return s;
}

static int failures = 0;
static void compare(const char* name, const std::vector<double>& a, const std::vector<double>& b, double tolerance) {
    const Stats x = stats(a), y = stats(b);
    const bool ok = std::abs(x.mean - y.mean) < 0.02 * std::max(0.05, x.mean) + 0.002 && std::abs(x.rms / y.rms - 1) < tolerance &&
                    std::abs(x.crossings - y.crossings) <= std::max(2.0, tolerance * x.crossings);
    std::printf("%-12s srednia %.4f/%.4f  rms %.4f/%.4f  okresy %.0f/%.0f  %s\n", name, x.mean, y.mean, x.rms, y.rms, x.crossings, y.crossings, ok ? "ok" : "BLAD");
    failures += !ok;
}

int main() {
    const auto w = [](APU& a, std::initializer_list<std::pair<int, int>> r) {
        for (const auto [reg, v] : r) a.writeData(static_cast<uint16_t>(reg), static_cast<uint8_t>(v), false);
    };
    for (int duty = 0; duty < 3; duty++)
        compare("pulse", reference([&](APU& a, VRC6Audio&) { w(a, {{0x4000, duty << 6 | 0x3C}, {0x4002, 0xFD}, {0x4003, 0}}); }),
                ours([&](NesChip& c) { c.setPulse(0, duty, 12, 0xFD); }), 0.03);
    compare("dwa pulse", reference([&](APU& a, VRC6Audio&) { w(a, {{0x4000, 0xBF}, {0x4002, 0xFD}, {0x4003, 0}, {0x4004, 0x7A}, {0x4006, 0x50}, {0x4007, 1}}); }),
            ours([&](NesChip& c) { c.setPulse(0, 2, 15, 0xFD); c.setPulse(1, 1, 10, 0x150); }), 0.03);
    compare("trojkat", reference([&](APU& a, VRC6Audio&) { w(a, {{0x4008, 0xFF}, {0x400A, 0xFD}, {0x400B, 0}}); }),
            ours([&](NesChip& c) { c.setTriangle(true, 0xFD); }), 0.03);
    for (const int period : {3, 8, 13})
        for (const int mode : {0, 1})
            compare(mode ? "szum krotki" : "szum", reference([&](APU& a, VRC6Audio&) { w(a, {{0x400C, 0x3C}, {0x400E, mode << 7 | period}, {0x400F, 0}}); }),
                    ours([&](NesChip& c) { c.setNoise(12, period, mode); }), 0.08);
    for (const int duty : {0, 3, 7})
        compare("pulse VRC6", reference([&](APU&, VRC6Audio& v) { v.writeReg(0x9000, static_cast<uint8_t>(duty << 4 | 12)); v.writeReg(0x9001, 0xFD); v.writeReg(0x9002, 0x80); }),
                ours([&](NesChip& c) { c.setVrcPulse(0, duty, 12, 0xFD); }), 0.03);
    compare("pila VRC6", reference([&](APU&, VRC6Audio& v) { v.writeReg(0xB000, 30); v.writeReg(0xB001, 0x21); v.writeReg(0xB002, 0x81); }),
            ours([&](NesChip& c) { c.setSaw(30, 0x121); }), 0.03);
    // Probka DPCM: dluga, zeby wypelniala okno pomiaru
    std::vector<uint8_t> loop;
    while (loop.size() < 4000) loop.insert(loop.end(), std::begin(samples::TOM), std::end(samples::TOM));
    loop.resize(4081);
    compare("dpcm", reference([&](APU& a, VRC6Audio&) { w(a, {{0x4010, 8}, {0x4012, 0}, {0x4013, 0xFF}, {0x4015, 0x1F}}); }, loop),
            ours([&](NesChip& c) { c.playSample(loop, 8); }), 0.05);
    std::printf(failures ? "NIEUDANE: %d\n" : "wszystko zgodne\n", failures);
    return failures;
}
