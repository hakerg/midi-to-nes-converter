// Losowy strumien MIDI, bloki i czestotliwosci: plugin ma nie wyjsc poza tablice (asercje libstdc++),
// nie wyprodukowac NaN i zamilknac po All Notes Off.
#include "../src/Synth.h"
#include <cstdio>
#include <memory>
#include <random>

int main() {
    int failures = 0;
    for (unsigned seed = 1; seed <= 24; seed++) {
        std::mt19937 rng(seed);
        const auto pick = [&rng](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
        auto synth = std::make_unique<Synth>();
        const std::array rates{8000, 22050, 44100, 48000, 96000, 192000};
        synth->init(rates[seed % rates.size()]);
        std::vector<float> out(9000);
        float peak = 0.0f;
        bool bad = false;
        for (int block = 0; block < 250; block++) {
            const int frames = 1 + pick(pick(4) ? 600 : 9000);
            synth->render(out.data(), frames, [&](int) {
                for (int k = pick(4); k > 0; k--) {
                    if (pick(60) == 0) {
                        std::vector<uint8_t> junk(static_cast<size_t>(pick(14)));
                        for (auto& b : junk) b = static_cast<uint8_t>(rng());
                        if (pick(2) && junk.size() > 5) { junk[0] = 0xF0; junk[1] = 0x41; junk[3] = 0x42; junk[4] = 0x12; }
                        synth->sysEx(junk);
                    } else {
                        const int kind = pick(10);
                        const int status = kind < 5 ? 0x90 : kind < 7 ? 0x80 : kind == 7 ? 0xB0 : kind == 8 ? 0xE0 : 0xC0;
                        synth->midiMessage(static_cast<uint8_t>(status | pick(16)), static_cast<uint8_t>(rng()), static_cast<uint8_t>(rng()));
                    }
                }
            });
            for (int i = 0; i < frames; i++) {
                bad |= !std::isfinite(out[static_cast<size_t>(i)]);
                peak = std::max(peak, std::abs(out[static_cast<size_t>(i)]));
            }
        }
        for (int ch = 0; ch < 16; ch++) {
            synth->midiMessage(static_cast<uint8_t>(0xB0 | ch), 121, 0);
            synth->midiMessage(static_cast<uint8_t>(0xB0 | ch), 123, 0);
        }
        for (int i = 0; i < 90; i++) // najdluzsza probka DPCM trwa ok. 7 s w najwolniejszym tempie
            synth->render(out.data(), rates[seed % rates.size()] / 10 > 9000 ? 9000 : rates[seed % rates.size()] / 10, [](int) {});
        for (int i = 0; i < 40; i++)
            synth->render(out.data(), 9000, [](int) {});
        const float rest = std::abs(*std::ranges::max_element(out, {}, [](float v) { return std::abs(v); })); // filtr 1 Hz: cisza to zero, nie staly poziom
        const bool quiet = synth->arranger.idle() && rest < 1e-4f;
        if (bad || !quiet || peak > 3.0f) {
            std::printf("ziarno %u: nan %d, cisza %d, szczyt %.2f\n", seed, bad, quiet, peak);
            failures++;
        }
    }
    std::printf(failures ? "NIEUDANE: %d\n" : "odpornosc: ok\n", failures);
    return failures;
}
