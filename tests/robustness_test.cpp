// Losowy strumien MIDI, bloki i czestotliwosci: plugin ma nie wyjsc poza tablice (asercje libstdc++),
// nie wyprodukowac NaN i zamilknac po All Notes Off.
#include "../src/Synth.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <span>

struct TestNote { int channel, key, velocity, at, length; }; // czas w tikach, 480 = pol sekundy

static Arrangement arrange(const std::vector<TestNote>& notes, std::span<const uint8_t> programs, const ArrangeParams& params = {}) {
    struct Event { int time; std::array<uint8_t, 3> data; };
    std::vector<Event> events;
    for (const TestNote& n : notes) {
        events.push_back({n.at, {static_cast<uint8_t>(0x90 | n.channel), static_cast<uint8_t>(n.key), static_cast<uint8_t>(n.velocity)}});
        events.push_back({n.at + n.length, {static_cast<uint8_t>(0x80 | n.channel), static_cast<uint8_t>(n.key), 0}});
    }
    std::ranges::stable_sort(events, [](const Event& a, const Event& b) { return a.time != b.time ? a.time < b.time : a.data[0] < b.data[0]; });
    std::vector<uint8_t> track;
    for (size_t ch = 0; ch < programs.size(); ch++) track.insert(track.end(), {0, static_cast<uint8_t>(0xC0 | ch), programs[ch]});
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
    std::vector<uint8_t> file{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 480 >> 8, 480 & 255, 'M', 'T', 'r', 'k',
                              static_cast<uint8_t>(size >> 24), static_cast<uint8_t>(size >> 16), static_cast<uint8_t>(size >> 8), static_cast<uint8_t>(size)};
    file.insert(file.end(), track.begin(), track.end());
    const auto path = std::filesystem::temp_directory_path() / "nesvrc6_powtorki.mid";
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    return Arrangement{MidiFile(path), params};
}

// Melodia w oktawach: dolna nuta glosna, gorna cicha. Gdy brakuje kanalow, zostaje ta glosna.
static bool loudOctaveSurvives() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 32; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        notes.push_back({0, 61 + step, 101, at, 460});
        notes.push_back({0, 73 + step, 61, at, 460});
        for (int ch = 1; ch < 6; ch++) notes.push_back({ch, 50 + 2 * ch, 90, at, 460});
    }
    const Arrangement plan = arrange(notes, std::array<uint8_t, 6>{21, 48, 48, 48, 48, 48});
    return std::ranges::all_of(plan.notes, [](const auto& n) { return n.channel != 0 || n.velocity != 101 || n.pool >= 0; });
}

// Akord zaczyna sie jako arpeggio, a pod trzymana gorna nuta zmieniaja sie dolne: musza grac dalej.
static bool arpeggioFollowsChords() {
    std::vector<TestNote> notes{{0, 81, 90, 0, 7000}};
    for (int bar = 0; bar < 4; bar++)
        for (const int key : {76, 69}) notes.push_back({0, key - bar, 90, bar * 1750, 1740});
    for (int beat = 0; beat < 14; beat++)
        for (int ch = 1; ch < 6; ch++) notes.push_back({ch, 40 + 5 * ch + beat % 3, 120, beat * 480, 470});
    const Arrangement plan = arrange(notes, std::array<uint8_t, 6>{48, 80, 80, 80, 80, 38});
    int together = 0, later = 0;
    for (const auto& n : plan.notes)
        if (n.arpOf >= 0) (n.start < 0.1 ? together : later)++;
    return together == 2 && later == 6;
}

// Zmiana glosnosci kanalu dziala na wszystko, co brzmi: nuty, uderzenia na szumie i dzwieki trwajace.
static bool everythingFollowsVolume() {
    bool ok = true;
    for (const int controller : {7, 11})
        for (const auto& [channel, program, key] : {std::array{0, 80, 60}, std::array{0, 126, 60}, std::array{9, 0, 49}, std::array{9, 0, 38}}) {
            Arranger loud, soft;
            for (Arranger* a : {&loud, &soft}) {
                a->announce(static_cast<uint8_t>(0xC0 | channel), static_cast<uint8_t>(program), 0, 0.0);
                a->announce(static_cast<uint8_t>(0x90 | channel), static_cast<uint8_t>(key), 100, 0.0);
                a->midiMessage(static_cast<uint8_t>(0xC0 | channel), static_cast<uint8_t>(program), 0);
                a->midiMessage(static_cast<uint8_t>(0x90 | channel), static_cast<uint8_t>(key), 100);
                for (int i = 0; i < 24; i++) a->tick();
                if (a == &soft) a->midiMessage(static_cast<uint8_t>(0xB0 | channel), static_cast<uint8_t>(controller), 40);
                for (int i = 0; i < 4; i++) a->tick();
            }
            const auto level = [](const Arranger& a) {
                float sum = a.noise() ? a.noise()->level(a.now()) : 0.0f;
                for (const Voice& v : a.voices) sum += v.amplitude;
                return sum;
            };
            if (!(level(soft) > 0.0f && level(soft) < 0.5f * level(loud))) std::printf("program %d klawisz %d kontroler %d: %.3f -> %.3f\n", program, key, controller, static_cast<double>(level(loud)), static_cast<double>(level(soft)));
            ok &= level(soft) > 0.0f && level(soft) < 0.5f * level(loud);
        }
    return ok;
}

// Reverse Cymbal narasta do puszczenia klawisza, najwyzej 1,35 s, a werbel w tym czasie zawsze slychac.
static bool cymbalSwells() {
    Arranger a;
    const auto run = [&a](double seconds) { for (const double end = a.now() + seconds; a.now() < end;) a.tick(); };
    const auto swelling = [&a] { return a.noise() && a.noise()->sound->held(); };
    a.midiMessage(0xC0, 119, 0);
    a.midiMessage(0x90, 60, 100);
    run(0.3);
    const float early = swelling() ? a.noise()->level(a.now()) : 1.0f;
    run(0.7);
    bool ok = swelling() && a.noise()->level(a.now()) > 2.0f * early;
    a.midiMessage(0x99, 40, 100);
    a.tick();
    ok &= !swelling();
    a.midiMessage(0x80, 60, 0);
    run(1.0);
    ok &= a.idle();
    a.midiMessage(0x90, 60, 100);
    run(1.3);
    ok &= swelling();
    run(0.1);
    return ok && a.idle();
}

// Bez VRC6 graja tylko kanaly samego NES, takze po wylaczeniu go w trakcie, z planem i bez.
static bool vrc6CanBeOff() {
    const auto loud = [](const Arranger& a, int from, int to) {
        bool any = false;
        for (int v = from; v <= to; v++) any |= a.voices[static_cast<size_t>(v)].amplitude > 0.0f;
        return any;
    };
    std::mt19937 random(5);
    Arranger a;
    const auto send = [&a](int status, int d1, int d2) {
        a.announce(static_cast<uint8_t>(status), static_cast<uint8_t>(d1), static_cast<uint8_t>(d2), a.now() + a.lookahead * Arranger::DT);
        a.midiMessage(static_cast<uint8_t>(status), static_cast<uint8_t>(d1), static_cast<uint8_t>(d2));
    };
    a.lookahead = 0;
    bool ok = true;
    for (const bool vrc6 : {true, false, true, false}) {
        a.setSong(Arranger::Song(vrc6));
        ok &= vrc6 || !loud(a, VRC_PULSE1, SAW);
        for (int ch = 0; ch < 6; ch++) send(0xC0 | ch, std::array{80, 81, 48, 33, 0, 124}[static_cast<size_t>(ch)], 0); // tez pila i telefon
        bool nes = false, extra = false;
        for (int i = 0; i < 400; i++) {
            const int ch = static_cast<int>(random() % 6), key = 30 + static_cast<int>(random() % 60);
            send(0x90 | ch, key, 60 + static_cast<int>(random() % 60));
            for (int k = 0; k < 20; k++) a.tick(), nes |= loud(a, PULSE1, PULSE2), extra |= loud(a, VRC_PULSE1, SAW);
            send(0x80 | ch, key, 0);
        }
        ok &= nes && extra == vrc6;
    }
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 64; beat++)
        for (int ch = 0; ch < 5; ch++) notes.push_back({ch, 40 + ch * 11 + beat * 5 % 7, 100, beat * 480 + ch * 7, 460});
    ArrangeParams params;
    params.vrc6 = 0.0f;
    const Arrangement plan = arrange(notes, std::array<uint8_t, 5>{33, 48, 81, 80, 73}, params);
    return ok && std::ranges::none_of(plan.notes, [](const auto& n) { return n.voice >= VRC_PULSE1 && n.voice <= SAW; }) && std::ranges::any_of(plan.notes, [](const auto& n) { return n.voice == PULSE2; });
}

// Niskie dzwieki nie graja arpeggia: w 1/60 s nie zdaza zrobic nawet dwoch drgan.
static bool lowChordsStayWhole() {
    const auto arpeggios = [](int key) {
        std::vector<TestNote> notes;
        for (int beat = 0; beat < 64; beat++) {
            const int at = beat * 480, step = beat * 5 % 7;
            for (const int k : {0, 7, 12}) notes.push_back({1, key + k + step, 100, at, 460});
            for (const int k : {84, 79, 76}) notes.push_back({k == 84 ? 0 : k == 79 ? 3 : 4, k + step, 100, at, 460});
        }
        const Arrangement plan = arrange(notes, std::array<uint8_t, 5>{80, 48, 33, 73, 68}, ArrangeParams{});
        return std::ranges::count_if(plan.notes, [](const auto& n) { return n.arpOf >= 0; });
    };
    return arpeggios(40) == 0 && arpeggios(55) > 0;
}

// Trojkat gra dolna linie partii od poczatku do konca albo wcale: lewa reka, ktora gra na przemian bas i akord, nie daje mu co ktorejs nuty.
static bool triangleIsSteady() {
    const auto onTriangle = [](bool stride) {
        std::vector<TestNote> notes;
        for (int beat = 0; beat < 64; beat++) {
            const int at = beat * 480, step = beat / 8 * 5 % 7;
            notes.push_back({0, 76 + beat * 3 % 8, 100, at, 460});
            if (!stride || beat % 2 == 0) notes.push_back({1, 36 + step, 100, at, 460});
            if (!stride || beat % 2 == 1)
                for (const int k : {50, 57}) notes.push_back({1, k + step, 100, at, 460});
        }
        const Arrangement plan = arrange(notes, std::array<uint8_t, 2>{0, 0}, ArrangeParams{});
        return std::ranges::count_if(plan.notes, [](const auto& n) { return n.voice == TRIANGLE; });
    };
    return onTriangle(true) == 0 && onTriangle(false) == 64;
}

// Szarpane struny, ktore wybrzmiewaja jedna na druga, to jedna linia: slychac kazdy dzwiek, takze gdy inne partie zajmuja
// prawie wszystkie kanaly. Bez nich struny brzmia dalej na wolnych.
static bool stringsAreOneLine() {
    const auto pluck = [](bool crowded) {
        std::vector<TestNote> notes;
        for (int i = 0; i < 128; i++) {
            const int at = i * 120, bar = i / 16 * 5 % 7;
            notes.push_back({0, std::array{69, 48, 55, 60, 64, 60, 55, 72}[static_cast<size_t>(i % 8)] + bar, 100, at, 460});
            if (crowded && i % 16 == 0)
                for (const int ch : {1, 2, 3, 4}) notes.push_back({ch, 74 + 3 * ch + bar, 100, at, 1900});
        }
        return arrange(notes, std::array<uint8_t, 5>{24, 73, 68, 71, 80}, ArrangeParams{});
    };
    int heard = 0, ringing = 0;
    for (const auto& n : pluck(true).notes) heard += n.channel == 0 && n.voice >= 0;
    const Arrangement alone = pluck(false);
    for (size_t i = 0; i + 1 < alone.notes.size(); i++) ringing += alone.notes[i].voice >= 0 && alone.notes[i].need > alone.notes[i + 1].start + 0.05;
    return heard == 128 && ringing > 100;
}

// W oktawach lewej reki basem jest dolna nuta: gdy brakuje kanalow, zostaje ona, a nie gorna.
static bool lowerOctaveStays() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 64; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        for (const int k : {28, 40}) notes.push_back({0, k + step, 100, at, 460});
        notes.push_back({2, 24 + (beat * 3 + 1) % 5, 100, at, 460});
        for (const int k : {84, 79, 76}) notes.push_back({k == 84 ? 1 : k == 79 ? 3 : 4, k + step, 100, at, 460});
    }
    const Arrangement plan = arrange(notes, std::array<uint8_t, 5>{0, 80, 33, 73, 68}, ArrangeParams{});
    int low = 0, high = 0;
    for (const auto& n : plan.notes)
        if (n.channel == 0) (n.key < 28 + 7 ? low : high) += n.voice >= 0;
    return low == 64 && high == 0;
}

// Partia gra akordy jako arpeggio zawsze albo nigdy, a srodkowe glosy akordow nie trafiaja na trojkat, gdy bas milczy.
static bool arpeggioIsSteady() {
    std::vector<TestNote> notes;
    const auto note = [&](int ch, int key, int at, int length) { notes.push_back({ch, key, 100, at, length}); };
    constexpr int BEAT = 480;
    for (int beat = 0; beat < 64; beat++) {
        const int at = beat * BEAT, step = beat * 5 % 7;
        for (const int k : {60, 64, 67, 71}) note(1, k + step, at, beat % 8 < 4 ? BEAT - 20 : BEAT / 2); // takze krotsze
        if (beat % 16 < 8) note(0, 84 + step, at, BEAT - 20), note(3, 79 + step, at, BEAT - 20), note(4, 76 + step, at, BEAT - 20); // raz ciasno, raz luzno
        if (beat % 16 != 15) note(2, 36 + step, at, BEAT - 20);
    }
    const Arrangement plan = arrange(notes, std::array<uint8_t, 5>{80, 48, 33, 73, 68}, ArrangeParams{});
    std::set<int> withArpeggio;
    int chords = 0, arpeggios = 0;
    for (const auto& n : plan.notes) {
        if (n.arpOf >= 0) withArpeggio.insert(n.arpOf);
        if (n.voice == TRIANGLE && n.channel != 2) return false;
    }
    for (size_t i = 0; i < plan.notes.size(); i++)
        if (plan.notes[i].channel == 1 && plan.notes[i].layer == 0) chords++, arpeggios += withArpeggio.contains(static_cast<int>(i));
    return chords == 64 && arpeggios == 64;
}

// Portamento: CC5=64 to 23 poltony na sekunde od ostatniego klawisza; CC84 wskazuje poczatek tylko jednej nucie.
static bool glides() {
    Arranger a;
    const auto send = [&a](int status, int d1, int d2) {
        a.announce(static_cast<uint8_t>(status), static_cast<uint8_t>(d1), static_cast<uint8_t>(d2), a.now());
        a.midiMessage(static_cast<uint8_t>(status), static_cast<uint8_t>(d1), static_cast<uint8_t>(d2));
    };
    const auto run = [&a](double seconds) { for (const double end = a.now() + seconds; a.now() < end;) a.tick(); };
    const auto pitch = [&a] { for (const Voice& v : a.voices) if (v.noteId > 0 && v.amplitude > 0.0f) return v.pitch; return 0.0f; };
    const auto next = [&](int from, int to) { send(0x80, from, 0), send(0x90, to, 100); };
    const auto near = [](float x, float y) { return std::abs(x - y) < 0.6f; };
    send(0xC0, 80, 0);
    send(0xB0, 5, 64);
    send(0x90, 60, 100);
    run(0.2);
    next(60, 72); // jeszcze wylaczone
    run(0.05);
    bool ok = near(pitch(), 72.0f);
    send(0xB0, 65, 127);
    next(72, 60);
    run(0.25);
    ok &= near(pitch(), 72.0f - 0.25f * 23.1f);
    run(0.4);
    ok &= pitch() == 60.0f;
    send(0xB0, 65, 0);
    send(0xB0, 84, 48);
    next(60, 72);
    run(0.25);
    ok &= near(pitch(), 48.0f + 0.25f * 23.1f);
    next(72, 74);
    run(0.05);
    return ok && near(pitch(), 74.0f);
}

// Dwa razy ten sam wysoki ton: drugi jest odstrojony o 7 centow, choc jeden krok rejestru to tam 13-33 centy.
static bool detunesFinely() {
    bool ok = true;
    for (const int key : {84, 91, 96}) {
        Synth s;
        s.init(24000);
        s.midiMessage(0xC0, 80, 0);
        s.midiMessage(0xC1, 80, 0);
        s.midiMessage(0x90, static_cast<uint8_t>(key), 100);
        s.midiMessage(0x91, static_cast<uint8_t>(key), 100);
        std::vector<float> out(100);
        std::array<double, 6> sum{};
        int detuned = 0;
        for (int tick = 0; tick < 480; tick++) {
            s.render(out.data(), 100, [](int) {});
            if (tick >= 240)
                for (size_t v = 0; v < sum.size(); v++) sum[v] += s.period(v) + 1;
        }
        for (size_t v = 0; v < sum.size(); v++)
            if (const Voice& voice = s.arranger.voices[v]; voice.noteId > 0 && voice.detune != 0.0f) {
                const double clock = NesChip::CPU_CLOCK / (v == SAW ? 14.0 : v == TRIANGLE ? 32.0 : 16.0);
                const double cents = 1200.0 * std::log2(clock / (sum[v] / 240.0) / (440.0 * std::exp2((key - 69) / 12.0)));
                ok &= std::abs(std::abs(cents) - 7.0) < 1.0;
                detuned++;
            }
        ok &= detuned == 1;
    }
    return ok;
}

// Z rownych tonow najglosniejszy stroi dokladnie, takze gdy wejdzie jako ostatni.
static bool loudestIsInTune() {
    Arranger a;
    const auto send = [&a](int status, int d1, int d2) {
        a.announce(static_cast<uint8_t>(status), static_cast<uint8_t>(d1), static_cast<uint8_t>(d2), a.now());
        a.midiMessage(static_cast<uint8_t>(status), static_cast<uint8_t>(d1), static_cast<uint8_t>(d2));
    };
    const auto run = [&a](double seconds) { for (const double end = a.now() + seconds; a.now() < end;) a.tick(); };
    const auto detune = [&a](int channel) { for (const Voice& v : a.voices) if (v.noteId > 0 && v.channel == channel) return v.detune; return 99.0f; };
    for (int ch = 0; ch < 3; ch++) send(0xC0 | ch, 80, 0);
    send(0x90, 72, 60);
    run(0.3);
    bool ok = detune(0) == 0.0f;
    send(0x91, 72, 90);
    run(0.3);
    ok &= detune(1) == 0.0f && std::abs(detune(0)) > 6.0f;
    send(0x92, 84, 120);
    run(0.02);
    ok &= std::abs(detune(1)) > 0.0f && std::abs(detune(1)) < 3.0f; // plynnie
    run(0.3);
    return ok && detune(2) == 0.0f && std::abs(detune(1)) > 6.0f && std::abs(detune(0)) > 6.0f && detune(0) != detune(1);
}

// Ptaki i telefon graja na wolnym pulse, nie na szumie, i nie wchodza na nuty. Obcy bank to nie efekt.
static bool effectsUseFreePulse() {
    bool ok = true;
    for (const int program : {123, 124}) {
        const auto effects = [](const Arranger& a) { return std::ranges::count_if(a.voices, [](const Voice& v) { return v.noteId < 0 && v.amplitude > 0.0f; }); };
        const auto play = [program](Arranger& a, int bank, int notes) {
            for (int ch = 1; ch <= notes; ch++) {
                a.announce(static_cast<uint8_t>(0xC0 | ch), 80, 0, 0.0);
                a.announce(static_cast<uint8_t>(0x90 | ch), static_cast<uint8_t>(56 + 7 * ch), 110, 0.0);
            }
            for (int ch = 1; ch <= notes; ch++) {
                a.midiMessage(static_cast<uint8_t>(0xC0 | ch), 80, 0);
                a.midiMessage(static_cast<uint8_t>(0x90 | ch), static_cast<uint8_t>(56 + 7 * ch), 110);
            }
            a.midiMessage(0xB0, 0, static_cast<uint8_t>(bank));
            a.midiMessage(0xC0, static_cast<uint8_t>(program), 0);
            a.midiMessage(0x90, 60, 100);
            for (int i = 0; i < 12; i++) a.tick();
        };
        Arranger alone, other, busy, notes;
        play(alone, 0, 0);
        play(other, 99, 0);
        play(busy, 0, 6);
        play(notes, 99, 6);
        ok &= effects(alone) == 1 && !alone.noise() && effects(other) == 0;
        for (size_t v = 0; v < notes.voices.size(); v++) // to, co gralo bez efektu, gra dalej
            ok &= notes.voices[v].amplitude <= 0.0f || busy.voices[v].noteId == notes.voices[v].noteId;
        alone.midiMessage(0x80, 60, 0);
        for (int i = 0; i < 120; i++) alone.tick();
        ok &= alone.idle();
    }
    return ok;
}

// Dwa razy ten sam fragment, za drugim razem z dodatkowa partia: tlo ma grac tak samo, a melodia zawsze.
// Zwraca liczbe nut zagranych za drugim razem inaczej, a przy braku melodii -1.
static int repeatedDifferently(float same) {
    std::vector<TestNote> notes;
    const auto note = [&](int ch, int key, int at, int length) { notes.push_back({ch, key, 100, at, length}); };
    constexpr int BEAT = 480, SECTION = 40 * BEAT;
    for (int part = 0; part < 2; part++)
        for (int beat = 0; beat < 32; beat++) {
            const int at = part * SECTION + beat * BEAT, step = beat * 5 % 7;
            note(0, 84 + step, at, BEAT - 20);                                         // melodia
            for (const int k : {60, 64, 67}) note(1, k + step, at, BEAT - 20);         // akordy
            note(2, 36 + step, at, BEAT - 20);                                         // bas
            if (part == 1 && beat >= 8 && beat < 24) note(3, 76 + step, at, BEAT - 20), note(4, 79 + step, at, BEAT - 20);
        }
    ArrangeParams params;
    params.same = same;
    params.arp = 0.0f; // akordy maja walczyc o kanaly
    const Arrangement plan = arrange(notes, std::array<uint8_t, 5>{80, 48, 33, 73, 68}, params);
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
    if (!loudOctaveSurvives()) {
        std::printf("cicha oktawa wyparla glosna melodie\n");
        failures++;
    }
    if (!arpeggioFollowsChords()) {
        std::printf("arpeggio urywa sie pod trzymana nuta\n");
        failures++;
    }
    if (!everythingFollowsVolume()) {
        std::printf("cos nie slucha glosnosci kanalu\n");
        failures++;
    }
    if (!cymbalSwells()) {
        std::printf("reverse cymbal nie narasta do konca nuty\n");
        failures++;
    }
    if (!vrc6CanBeOff()) {
        std::printf("kanaly VRC6 graja mimo wylaczenia albo milcza mimo wlaczenia\n");
        failures++;
    }
    if (!lowChordsStayWhole()) {
        std::printf("niskie akordy graja jako arpeggio\n");
        failures++;
    }
    if (!triangleIsSteady()) {
        std::printf("trojkat gra przypadkowe nuty albo gubi bas\n");
        failures++;
    }
    if (!stringsAreOneLine()) {
        std::printf("szarpana linia gubi dzwieki albo nie wybrzmiewa\n");
        failures++;
    }
    if (!lowerOctaveStays()) {
        std::printf("z oktawy w basie nie zostaje dolna nuta\n");
        failures++;
    }
    if (!arpeggioIsSteady()) {
        std::printf("arpeggio przelacza sie albo akord wchodzi na trojkat\n");
        failures++;
    }
    if (!loudestIsInTune()) {
        std::printf("najglosniejszy z rownych tonow jest odstrojony\n");
        failures++;
    }
    if (!detunesFinely()) {
        std::printf("wysokie tony sa odstrojone inaczej niz o 7 centow\n");
        failures++;
    }
    if (!glides()) {
        std::printf("portamento nie dziala\n");
        failures++;
    }
    if (!effectsUseFreePulse()) {
        std::printf("ptaki lub telefon graja nie tam, gdzie powinny\n");
        failures++;
    }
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
