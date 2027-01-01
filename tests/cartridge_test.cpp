// Gra pliki NSF i .nes w emulatorze NitroNES i porownuje rejestry ukladu z tymi, ktore wyliczyl silnik, takt po takcie.
// Uzycie: cartridge_test [plik.mid] [takty na sekunde] [sekundy] [obraz.ppm]; bez argumentow sprawdza krotki utwor z pamieci, --loops petle.
#include "../src/export/Cartridge.h"
#include "test/NESHeadlessNSF.h"
#include "test/NESHeadlessSystem.h"
#include <cstdio>
#include <iostream>
#include <process.h>
#include <type_traits>

namespace {

std::filesystem::path save(const std::vector<uint8_t>& data, const char* extension);

struct Write { uint64_t cycle; uint16_t address; uint8_t value; };

bool isSound(uint16_t a) { return (a >= 0x4000 && a <= 0x4015 && a != 0x4014) || (a >= 0x9000 && a <= 0xB002 && (a & 0x0FFF) < 3); }

struct Tape : NESHeadlessNSF {
    std::vector<Write> writes;
    using NESHeadlessNSF::NESHeadlessNSF;
    int triangle() { return a2a03.getAPU().triangle.output(); }
    void writeMemoryMapped(uint16_t a, uint8_t v) override {
        if (isSound(a)) writes.push_back({cycleNo(), a, v});
        NESHeadlessNSF::writeMemoryMapped(a, v);
    }
};
struct Deck : NESHeadlessSystem {
    std::vector<Write> writes;
    using NESHeadlessSystem::NESHeadlessSystem;
    void writeMemoryMapped(uint16_t a, uint8_t v) override {
        if (isSound(a)) writes.push_back({cycleNo(), a, v});
        NESHeadlessSystem::writeMemoryMapped(a, v);
    }
};

struct Registers {
    std::map<uint16_t, uint8_t> r;
    int at(uint16_t a) const { const auto i = r.find(a); return i == r.end() ? 0 : i->second; }
    // Zwraca nazwe kanalu, ktory gra co innego niz `s`; cichy kanal moze miec dowolna wysokosc.
    const char* differs(const ChipState& s) const {
        for (size_t i = 0; i < 2; i++) {
            const auto a = static_cast<uint16_t>(0x4000 + 4 * i), b = static_cast<uint16_t>(0x9000 + 0x1000 * i);
            const auto &p = s.pulse[i], &v = s.vrcPulse[i];
            if ((at(a) & 15) != p.volume || (p.volume && (at(a) >> 6 != p.duty || (at(a + 2) | (at(a + 3) & 7) << 8) != p.period))) return i ? "pulse 2" : "pulse 1";
            if ((at(b) & 15) != v.volume || (v.volume && ((at(b) >> 4 & 7) != v.duty || (at(b + 1) | (at(b + 2) & 15) << 8) != v.period))) return i ? "vrc 2" : "vrc 1";
        }
        const bool on = at(0x4008) == 0xFF;
        if (on != s.triangle.on || (on && (at(0x400A) | (at(0x400B) & 7) << 8) != s.triangle.period)) return "trojkat";
        if ((at(0x400C) & 15) != s.noise.volume || (s.noise.volume && (at(0x400E) != (s.noise.period | (s.noise.shortMode ? 0x80 : 0))))) return "szum";
        if ((at(0xB000) & 63) != s.saw.rate || (s.saw.rate && (at(0xB001) | (at(0xB002) & 15) << 8) != s.saw.period)) return "pila";
        return nullptr;
    }
};

// Po kazdym takcie rejestry maja byc takie, jak w nagraniu.
bool compare(const char* name, const std::vector<Write>& writes, const Take& take, double seconds) {
    size_t first = 0; // pierwszy takt wpisuje VRC6, inicjalizacja nie; ma najwiecej pracy, wiec nastepne zaczynaja sie troche przed pelnym okresem
    while (first < writes.size() && writes[first].address != 0x9001) first++;
    if (first == writes.size()) { std::cout << name << ": odtwarzacz milczy\n"; return false; }
    const double period = NesChip::CPU_CLOCK / take.tickRate, start = static_cast<double>(writes[first].cycle);
    const size_t ticks = std::min(take.chip.size(), static_cast<size_t>(seconds * take.tickRate));
    Registers now;
    size_t next = 0, wrong = 0, samples = 0, expectedSamples = 0;
    std::map<std::string, int> where;
    for (size_t k = 0; k < ticks; k++) {
        const double until = start + (static_cast<double>(k) + 0.4) * period;
        for (; next < writes.size() && static_cast<double>(writes[next].cycle) < until; next++) {
            now.r[writes[next].address] = writes[next].value;
            samples += writes[next].address == 0x4015 && writes[next].value == 0x1F;
        }
        expectedSamples += take.chip[k].dpcm == ChipState::Dpcm::Play;
        if (take.chip[k].dpcm == ChipState::Dpcm::Play && now.at(0x4011) != take.chip[k].level) wrong++, where["poziom probki"]++;
        if (const char* channel = now.differs(take.chip[k])) wrong++, where[channel]++;
    }
    // Rozrzut zapisow wewnatrz taktu: sprawdza, czy odtwarzacz nadaza.
    double earliest = 0.0, latest = 0.0;
    for (const Write& w : writes) {
        const double t = (static_cast<double>(w.cycle) - start) / period;
        if (t < 0.5 || t >= static_cast<double>(ticks)) continue;
        earliest = std::min(earliest, t - std::floor(t + 0.5)), latest = std::max(latest, t - std::floor(t + 0.5));
    }
    std::cout << name << ": zapisy zajmuja " << std::lround((latest - earliest) * 100) << "% taktu, " << ticks << " taktow, zlych " << wrong << ", probki " << samples << "/" << expectedSamples;
    for (const auto& [c, n] : where) std::cout << " | " << c << " " << n;
    std::cout << "\n";
    return wrong * 1000 <= ticks && samples == expectedSamples;
}

// Ile z `count` kolejnych taktow od cyklu `from` zgadza sie z nagraniem od taktu `tick` (z dokladnoscia do kilku taktow).
size_t matching(const std::vector<Write>& writes, const Take& take, uint64_t from, int tick, size_t count) {
    const double period = NesChip::CPU_CLOCK / take.tickRate;
    size_t best = 0;
    for (int shift = -8; shift <= 8; shift++) {
        Registers now;
        size_t next = 0, good = 0;
        for (size_t k = 0; k < count; k++) {
            for (; next < writes.size() && static_cast<double>(writes[next].cycle) < static_cast<double>(from) + static_cast<double>(k) * period; next++) now.r[writes[next].address] = writes[next].value;
            const long long at = tick + shift + static_cast<long long>(k);
            good += at >= 0 && at < static_cast<long long>(take.chip.size()) && !now.differs(take.chip[static_cast<size_t>(at)]);
        }
        best = std::max(best, good);
    }
    return best;
}

// Pad: pauza, wznowienie, skok w prawo i wyciszenie kanalu.
bool pad(const MidiFile& file, cartridge::Options options) {
    TakeOptions o;
    o.tickRate = cartridge::nesTickRate(240);
    const Take take(file, o);
    const cartridge::Builder builder(take, options, false);
    const auto path = save(builder.nesFile(), ".nes");
    auto console = std::make_unique<Deck>(path.string());
    const auto second = static_cast<uint64_t>(NesChip::CPU_CLOCK);
    const auto press = [&](int button) {
        console->setController1(static_cast<uint8_t>(button));
        console->tickCycles(second / 10);
        console->setController1(0);
        console->tickCycles(second / 10);
    };
    const auto quiet = [&] {
        Registers r;
        for (const Write& w : console->writes) r.r[w.address] = w.value;
        return !r.differs(ChipState{});
    };
    bool good = true;
    const auto check = [&](const char* what, bool ok) { std::cout << "pad: " << what << (ok ? " OK\n" : " BLAD\n"), good &= ok; };
    console->tickCycles(3 * second);
    press(0x10);
    const bool silent = quiet();
    const size_t before = console->writes.size();
    console->tickCycles(second / 2);
    check("pauza", silent && console->writes.size() == before);
    press(0x10);
    console->tickCycles(second);
    check("wznowienie", console->writes.size() > before);
    if (builder.info.chapters > 1) {
        const uint64_t from = console->cycleNo();
        press(0x01);
        const int start = builder.chapterTicks();
        const uint64_t later = from + second;
        console->tickCycles(2 * second);
        // Skok wypada w klatce po nacisnieciu; do niej nalezy dolozyc czas gry od poczatku rozdzialu.
        size_t best = 0;
        for (int late = 200; late <= 250; late += 8) best = std::max(best, matching(console->writes, take, later, start + late, 200));
        check("skok do rozdzialu", best >= 199);
    }
    press(0x80); // wycisza pierwszy kanal
    const size_t muted = console->writes.size();
    console->tickCycles(2 * second);
    bool pulse = false;
    for (size_t i = muted; i < console->writes.size(); i++) pulse |= console->writes[i].address == 0x4000 && (console->writes[i].value & 15);
    check("wyciszenie", !pulse);
    std::filesystem::remove(path);
    return good;
}

std::filesystem::path save(const std::vector<uint8_t>& data, const char* extension) {
    const auto path = std::filesystem::temp_directory_path() / ("NesVrc6_cartridge_test_" + std::to_string(_getpid()) + "_" + std::to_string(std::rand()) + extension);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return path;
}

std::filesystem::path demo(bool loop = false) { // akord, melodia, bas i perkusja przez 8 s; petla od 2,25 s do 5,5 s
    std::vector<uint8_t> t = {0, 0xC0, 73, 0, 0xC1, 0, 0, 0xC2, 33, 0, 0xC3, 81};
    const auto at = [&](int delta, std::initializer_list<int> message) {
        if (delta >= 128) t.push_back(static_cast<uint8_t>(0x80 | delta >> 7));
        t.push_back(static_cast<uint8_t>(delta & 127));
        for (const int b : message) t.push_back(static_cast<uint8_t>(b));
    };
    for (int i = 0; i < 32; i++) {
        if (loop && i == 9) t.insert(t.end(), {0, 0xFF, 6, 9, 'l', 'o', 'o', 'p', 'S', 't', 'a', 'r', 't'});
        if (loop && i == 22) t.insert(t.end(), {0, 0xFF, 6, 7, 'l', 'o', 'o', 'p', 'E', 'n', 'd'});
        const std::array<int, 4> chord = {48 + i % 4 * 5, 52 + i % 4 * 5, 55 + i % 4 * 5, 24 + i % 4 * 5};
        at(0, {0x90, 72 + i * 7 % 12, 100}), at(0, {0x93, 60 + i % 5, 80}), at(0, {0x92, chord[3], 100}), at(0, {0x99, i % 2 ? 38 : 36, 110}), at(0, {0x99, 42, 90});
        for (int k = 0; k < 3; k++) at(0, {0x91, chord[static_cast<size_t>(k)], 80});
        at(200, {0x80, 72 + i * 7 % 12, 0}), at(0, {0x83, 60 + i % 5, 0}), at(0, {0x82, chord[3], 0});
        for (int k = 0; k < 3; k++) at(k ? 0 : 40, {0x81, chord[static_cast<size_t>(k)], 0});
    }
    t.insert(t.end(), {0, 0xFF, 0x2F, 0});
    std::vector<uint8_t> f = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 1, 0xE0, 'M', 'T', 'r', 'k', 0, 0, static_cast<uint8_t>(t.size() >> 8), static_cast<uint8_t>(t.size())};
    f.insert(f.end(), t.begin(), t.end());
    return save(f, ".mid");
}

// Trzy obiegi petli: po ostatnim takcie ma grac dokladnie to, co od jej poczatku.
bool loops() {
    const auto path = demo(true);
    const MidiFile file = MidiFile(path).looped();
    std::filesystem::remove(path);
    if (!file.repeat || std::abs(file.repeat->fromSeconds - 2.25) > 1e-3 || std::abs(file.repeat->toSeconds - 5.5) > 1e-3) { std::cout << "zle znaczniki petli\n"; return false; }
    constexpr double SECONDS = 14.0;
    cartridge::Options options;
    options.loop = true;
    bool good = true;
    const auto play = [&]<class Machine>(std::type_identity<Machine>, int hz, bool nsf) {
        TakeOptions o;
        o.tickRate = nsf ? cartridge::nsfTickRate(hz) : cartridge::nesTickRate(hz);
        Take take(file, o);
        const cartridge::Builder builder(take, options, nsf);
        const auto song = save(nsf ? builder.nsfFile() : builder.nesFile(), nsf ? ".nsf" : ".nes");
        auto machine = std::make_unique<Machine>(song.string());
        machine->tickCycles(static_cast<uint64_t>((SECONDS + 0.5) * NesChip::CPU_CLOCK));
        std::filesystem::remove(song);
        const std::vector<ChipState> once(take.chip.begin() + take.loopTick, take.chip.end());
        while (take.seconds() < SECONDS) take.chip.insert(take.chip.end(), once.begin(), once.end());
        good &= compare(((nsf ? "petla NSF " : "petla NES ") + std::to_string(hz)).c_str(), machine->writes, take, SECONDS);
    };
    play(std::type_identity<Tape>{}, 60, true), play(std::type_identity<Tape>{}, 240, true), play(std::type_identity<Deck>{}, 240, false);
    return good;
}

} // namespace

int wmain(int argc, wchar_t** argv) try {
    if (argc == 2 && std::wstring(argv[1]) == L"--loops") {
        const bool good = loops();
        std::cout << (good ? "OK\n" : "BLAD\n");
        return good ? 0 : 1;
    }
    const auto song = argc > 1 ? std::filesystem::path(argv[1]) : demo();
    const double seconds = argc > 3 ? std::stod(argv[3]) : 20.0;
    std::vector<int> rates = {60, 120, 240, 360};
    if (argc > 2) rates = {std::stoi(argv[2])};
    const MidiFile file(song);
    if (argc < 2) std::filesystem::remove(song);
    bool good = true;
    cartridge::Options options;
    options.title = song.stem().string();
    for (const int hz : rates) {
        const auto cycles = static_cast<uint64_t>((seconds + 1.0) * NesChip::CPU_CLOCK);
        options.screen = true;
        {
            TakeOptions o;
            o.tickRate = cartridge::nsfTickRate(hz);
            const Take take(file, o);
            const auto path = save(cartridge::Builder(take, options, true).nsfFile(), ".nsf");
            auto player = std::make_unique<Tape>(path.string());
            if (player->triangle()) std::cout << "trojkat nie spoczywa na zerze\n", good = false;
            player->tickCycles(cycles);
            good &= compare(("NSF " + std::to_string(hz)).c_str(), player->writes, take, seconds);
            std::filesystem::remove(path);
        }
        for (const bool screen : {true, false}) {
            TakeOptions o;
            o.tickRate = cartridge::nesTickRate(hz);
            const Take take(file, o);
            options.screen = screen;
            const auto path = save(cartridge::Builder(take, options, false).nesFile(), ".nes");
            auto console = std::make_unique<Deck>(path.string());
            console->tickCycles(cycles);
            good &= compare(((screen ? "NES " : "NES bez obrazu ") + std::to_string(hz)).c_str(), console->writes, take, seconds);
            if (screen && argc > 4) {
                std::ofstream f(argv[4], std::ios::binary);
                f << "P6 256 240 255\n";
                for (int i = 0; i < 256 * 240; i++) {
                    const uint32_t c = console->framebuffer()[i];
                    f.put(static_cast<char>(c >> 16)).put(static_cast<char>(c >> 8)).put(static_cast<char>(c));
                }
            }
            std::filesystem::remove(path);
        }
    }
    options.screen = true;
    if (argc < 5) good &= pad(file, options);
    std::cout << (good ? "OK\n" : "BLAD\n");
    return good ? 0 : 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
