// Renderuje MIDI do WAV tym samym kodem, ktorego uzywa plugin.
// Uzycie: render <plik.mid> <wynik.wav> [sekundy] [czestotliwosc] [perceptual|oldest|converter] [params.txt|-] [opoznienie w s]
#include "../src/Synth.h"
#include "common/BaselineRouters.h"
#include "../src/midi/MidiFile.h"
#include "common/ParamsFile.h"
#include <chrono>
#include <cstring>
#include <iostream>
#include <memory>

static void writeWav(const std::filesystem::path& path, const std::vector<float>& x, uint32_t rate) {
    std::ofstream f(path, std::ios::binary);
    const auto put = [&f](auto v) { f.write(reinterpret_cast<const char*>(&v), sizeof v); };
    const auto bytes = static_cast<uint32_t>(x.size() * 4);
    f.write("RIFF", 4); put(36 + bytes); f.write("WAVEfmt ", 8); put(uint32_t{16}); put(uint16_t{3}); put(uint16_t{1});
    put(rate); put(rate * 4); put(uint16_t{4}); put(uint16_t{32}); f.write("data", 4); put(bytes);
    f.write(reinterpret_cast<const char*>(x.data()), bytes);
}

template <class SynthType> static int run(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::cerr << "render <plik.mid> <wynik.wav> [sekundy] [czestotliwosc] [perceptual|oldest|converter]\n";
        return 1;
    }
    const MidiFile file(argv[1]);
    const double limit = argc > 3 ? std::stod(argv[3]) : 1e9;
    const int rate = argc > 4 ? std::stoi(argv[4]) : 44100;
    const double seconds = std::min(limit, file.duration + 1.0);
    std::vector<float> out(static_cast<size_t>(seconds * rate));
    auto synth = std::make_unique<SynthType>();
    if (argc > 7) synth->setLatency(std::stod(argv[7]));
    if (argc > 6 && std::wstring(argv[6]) != L"-") {
        synth->arranger.router.params = loadParams(argv[6]);
        if constexpr (requires { synth->arranger.router.score; }) synth->arranger.router.score = defaultScore;
    }
    if (defaultArrange.plan >= 0.0f) // ujemny: jak wtyczka, ktora nie zna sciezki utworu
        synth->arranger.setSong(file);
    synth->init(rate);
    size_t next = 0;
    const auto begin = std::chrono::steady_clock::now();
    synth->render(out.data(), static_cast<int>(out.size()), [&](int frame) {
        while (next < file.events.size() && static_cast<int>(file.events[next].seconds * rate) <= frame) {
            const MidiFileEvent& e = file.events[next++];
            e.status == 0xF0 ? synth->sysEx(e.sysex) : synth->midiMessage(e.status, e.d1, e.d2);
        }
    });
    const std::chrono::duration<double> spent = std::chrono::steady_clock::now() - begin;
    float low = 0, high = 0;
    for (const float v : out) { low = std::min(low, v); high = std::max(high, v); }
    writeWav(argv[2], out, static_cast<uint32_t>(rate));
    std::cout << seconds << " s, " << seconds / spent.count() << "x szybciej niz czas rzeczywisty, zakres " << low << ".." << high << "\n";
    return 0;
}

int wmain(int argc, wchar_t** argv) try {
    const std::wstring router = argc > 5 ? argv[5] : L"perceptual";
    if (router == L"oldest")
        return run<BasicSynth<BasicArranger<baseline::StealOldest>>>(argc, argv);
    if (router == L"converter")
        return run<BasicSynth<BasicArranger<baseline::ConverterRules>>>(argc, argv);
    return run<Synth>(argc, argv);
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
