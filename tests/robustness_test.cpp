// Losowy strumien MIDI, bloki i czestotliwosci: plugin ma nie wyjsc poza tablice (asercje libstdc++),
// nie wyprodukowac NaN i zamilknac po All Notes Off.
#include "../src/Synth.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>

// Dwa razy ten sam fragment, za drugim razem z dodatkowa partia: tlo ma grac tak samo, a melodia zawsze.
// Zwraca liczbe nut zagranych za drugim razem inaczej, a przy braku melodii -1.
static int repeatedDifferently(float same) {
    struct Event { int time; std::array<uint8_t, 3> data; };
    std::vector<Event> events;
    const auto note = [&](int ch, int key, int at, int length) {
        events.push_back({at, {static_cast<uint8_t>(0x90 | ch), static_cast<uint8_t>(key), 100}});
        events.push_back({at + length, {static_cast<uint8_t>(0x80 | ch), static_cast<uint8_t>(key), 0}});
    };
    constexpr int BEAT = 480, SECTION = 40 * BEAT;
    for (int part = 0; part < 2; part++)
        for (int beat = 0; beat < 32; beat++) {
            const int at = part * SECTION + beat * BEAT, step = beat * 5 % 7;
            note(0, 84 + step, at, BEAT - 20);                                         // melodia
            for (const int k : {60, 64, 67}) note(1, k + step, at, BEAT - 20);         // akordy
            note(2, 36 + step, at, BEAT - 20);                                         // bas
            if (part == 1 && beat >= 8 && beat < 24) note(3, 76 + step, at, BEAT - 20), note(4, 79 + step, at, BEAT - 20);
        }
    std::ranges::stable_sort(events, [](const Event& a, const Event& b) { return a.time != b.time ? a.time < b.time : a.data[0] < b.data[0]; });
    std::vector<uint8_t> track{0, 0xC0, 80, 0, 0xC1, 48, 0, 0xC2, 33, 0, 0xC3, 73, 0, 0xC4, 68};
    int now = 0;
    for (const Event& e : events) {
        const int wait = e.time - now;
        now = e.time;
        for (int shift = 14; shift > 0; shift -= 7)
            if (wait >> shift) track.push_back(static_cast<uint8_t>(0x80 | (wait >> shift & 127)));
        track.push_back(static_cast<uint8_t>(wait & 127));
        track.insert(track.end(), e.data.begin(), e.data.end());
    }
    track.insert(track.end(), {0, 0xFF, 0x2F, 0});
    const auto size = static_cast<uint32_t>(track.size());
    std::vector<uint8_t> file{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, BEAT >> 8, BEAT & 255, 'M', 'T', 'r', 'k',
                              static_cast<uint8_t>(size >> 24), static_cast<uint8_t>(size >> 16), static_cast<uint8_t>(size >> 8), static_cast<uint8_t>(size)};
    file.insert(file.end(), track.begin(), track.end());
    const auto path = std::filesystem::temp_directory_path() / "nesvrc6_powtorki.mid";
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    ArrangeParams params;
    params.same = same;
    const Arrangement plan{MidiFile(path), params};
    std::filesystem::remove(path);
    int different = 0;
    for (const auto& n : plan.notes) {
        if (n.channel == 0 && n.pool < 0) return -1;
        const int again = n.start < 19.0 ? plan.find(n.channel, n.key, n.start + 20.0) : -1; // 120 uderzen na minute
        if (again >= 0) different += plan.notes[static_cast<size_t>(again)].pool != n.pool;
    }
    return different;
}

int main() {
    int failures = 0;
    if (const int together = repeatedDifferently(1.0f), apart = repeatedDifferently(0.0f); together != 0 || apart <= 0) { // bez wspolnej decyzji test ma cos wykryc
        std::printf("powtorki: %d nut inaczej, a bez wspolnej decyzji %d\n", together, apart);
        failures++;
    }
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
