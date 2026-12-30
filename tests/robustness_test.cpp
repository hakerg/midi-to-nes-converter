// Losowy strumien MIDI, bloki i czestotliwosci: plugin ma nie wyjsc poza tablice (asercje libstdc++),
// nie wyprodukowac NaN i zamilknac po All Notes Off.
#include "../src/Synth.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <map>
#include <random>
#include <set>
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

// Melodia akordu to zawsze jego najwyzsza nuta, chocby co druga byla cichsza od nizszej.
static bool topNoteIsMelody() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 32; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        notes.push_back({0, 61 + step, 101, at, 460});
        notes.push_back({0, 73 + step, beat % 2 ? 61 : 101, at, 460});
        for (int ch = 1; ch < 6; ch++) notes.push_back({ch, 50 + 2 * ch, 90, at, 460});
    }
    const Arrangement plan = arrange(notes, std::array<uint8_t, 6>{21, 48, 48, 48, 48, 48});
    return std::ranges::all_of(plan.notes, [](const auto& n) { return n.channel != 0 || n.key < 73 || (n.layer == 0 && n.voice >= 0); });
}

// Dlugich nut melodii nie przerywa akompaniament uderzany pod nimi na tym samym kanale.
static bool melodyOutlastsItsAccompaniment() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 64; beat += 4) {
        const int at = beat * 480, step = beat / 4 * 5 % 7;
        notes.push_back({0, 84 + step, 110, at, 4 * 480 - 20});
        for (int i = 1; i < 8; i++) notes.push_back({0, 60 + i % 3 * 4, 90, at + i * 240, 220});
        for (const int ch : {1, 2, 3})
            for (int i = 0; i < 8; i++) notes.push_back({ch, 50 + ch * 3 + i % 2, 100, at + i * 240, 220});
    }
    const Arrangement plan = arrange(notes, std::array<uint8_t, 4>{80, 81, 33, 73}, ArrangeParams{});
    int whole = 0;
    for (const auto& n : plan.notes)
        whole += n.channel == 0 && n.key >= 84 && n.voice >= 0 && n.need - n.start > 1.8;
    return whole == 16;
}

// Dol gitary, ktory gra to samo co bas, zajmuje kanal i milknie razem z jej gora. Na zwolnione miejsce ma wejsc inny glos.
static bool freedChannelIsUsed() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 64; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        notes.push_back({0, 79 + step, 110, at, 460});
        notes.push_back({1, 33 + step, 100, at, 460});
        for (const int k : {33, 37, 40}) notes.push_back({2, k + step, 100, at, 460});
        notes.push_back({3, 57 + step, 100, at, 460});
    }
    ArrangeParams params;
    params.vrc6 = false;
    const Arrangement plan = arrange(notes, std::array<uint8_t, 4>{80, 33, 30, 7}, params);
    int pulses = 0;
    for (const auto& n : plan.notes) pulses += n.voice == PULSE1 || n.voice == PULSE2;
    return pulses == 128;
}

// Glos, ktory schodzi ponizej zasiegu pulse 2A03, trzyma jedna oktawe: na VRC6 zapisana, a bez niego o jedna wyzsza.
static bool lowVoiceKeepsItsOctave() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 64; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        notes.push_back({0, 28 + step, 100, at, 460});
        for (const int k : {60, 64, 67}) notes.push_back({1, k + step, 60, at, 230});
        notes.push_back({2, 21 + step, 100, at, 460}); // zajmuje trojkat
        notes.push_back({3, 84 + step, 100, at, 460});
    }
    for (const bool vrc6 : {true, false}) {
        ArrangeParams params;
        params.vrc6 = vrc6;
        const Arrangement plan = arrange(notes, std::array<uint8_t, 4>{80, 48, 33, 73}, params);
        int played = 0;
        for (const auto& n : plan.notes)
            if (n.channel == 0 && n.voice >= 0) {
                if (n.voice == TRIANGLE || n.shift != (vrc6 ? 0 : 12) || (vrc6 && n.voice < VRC_PULSE1)) return false;
                played++;
            }
        if (played != 64) return false;
    }
    return true;
}

// Linia, dla ktorej nie starcza kanalow, gra cale odcinki albo wcale, a melodii nie przerywa zadna inna partia.
static bool linesStayWhole() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 96; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        notes.push_back({0, 84 + step, 100, at, 470}); // melodia
        for (int ch = 1; ch < 8; ch++) // siedem linii w coraz innym rytmie, wiec kanaly raz sa wolne, a raz nie
            for (int k = 0; k < 480; k += 60 + 60 * ch) notes.push_back({ch, 45 + 4 * ch + step, 90 - 2 * ch, at + k, 50 + 60 * ch});
    }
    const Arrangement plan = arrange(notes, std::array<uint8_t, 8>{80, 80, 81, 80, 48, 73, 68, 71}, ArrangeParams{});
    std::map<int, std::pair<int, int>> played;
    for (const auto& n : plan.notes) {
        if (n.layer == 0) played[n.channel].first += n.voice >= 0, played[n.channel].second++; // nizsze glosy to juz akordy
        if (n.channel == 0 && (n.voice < 0 || n.need - n.start < 0.8 * (n.end - n.start))) return false;
    }
    int whole = 0;
    for (const auto& [ch, x] : played) {
        if (x.first && x.first < 0.85 * x.second) return false;
        whole += x.first > 0;
    }
    return whole >= 4;
}

// Basy GM graja o oktawe wyzej na kazdym kanale, a obcy instrument tam, gdzie zapisano.
static bool bassSoundsAnOctaveUp() {
    const auto octave = [](int program) {
        Arranger a;
        for (const int ch : {0, 1}) a.midiMessage(static_cast<uint8_t>(0xC0 | ch), static_cast<uint8_t>(program), 0), a.midiMessage(static_cast<uint8_t>(0x90 | ch), 36, 100);
        for (int i = 0; i < 12; i++) a.tick();
        int sounding = 0;
        float pitch = 0.0f;
        for (const Voice& v : a.voices)
            if (v.amplitude > 0.0f) pitch = sounding++ && v.pitch != pitch ? 0.0f : v.pitch;
        return sounding == 2 ? pitch : 0.0f;
    };
    return octave(33) == 48.0f && octave(38) == 48.0f && octave(80) == 36.0f;
}

// Zmiana glosnosci kanalu dziala na wszystko, co brzmi: nuty, uderzenia na szumie i dzwieki trwajace.
static bool everythingFollowsVolume() {
    bool ok = true;
    for (const int controller : {7, 11})
        for (const auto [channel, program, key] : {std::array{0, 80, 60}, std::array{0, 126, 60}, std::array{9, 0, 49}, std::array{9, 0, 38}}) {
            Arranger loud, soft;
            for (Arranger* a : {&loud, &soft}) {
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

// Klawisze i glosnosci perkusji wedlug GS i XG, hi-hat, kontrolery ataku i release.
static bool followsGsAndXg() {
    const std::vector<uint8_t> xg{0xF0, 0x43, 0x10, 0x4C, 0, 0, 0x7E, 0, 0xF7};
    const auto hit = [](Arranger& a, int ch, int key) { a.midiMessage(static_cast<uint8_t>(0x90 | ch), static_cast<uint8_t>(key), 100), a.tick(); };
    const auto level = [](const Arranger& a) { return a.noise() ? a.noise()->level(a.now()) : 0.0f; };
    Arranger gs, yamaha;
    yamaha.sysEx(xg);
    hit(gs, 9, 33), hit(yamaha, 9, 33);
    bool ok = !gs.sampleHit.sound && gs.noise() && yamaha.sampleHit.sound; // metronom, a w XG stopa
    yamaha.sysEx(std::vector<uint8_t>{0xF0, 0x43, 0x10, 0x4C, 8, 2, 7, 2, 0xF7}); // PART MODE: kanal 3 to perkusja, takze po zmianie programu
    yamaha.midiMessage(0xC2, 0, 0);
    hit(yamaha, 2, 31);
    ok &= yamaha.noise() != nullptr;

    Arranger soft, normal, mute;
    for (auto [a, value] : {std::pair{&soft, 40}, std::pair{&mute, 0}})
        for (const auto& [number, v] : {std::pair{99, 0x1A}, std::pair{98, 38}, std::pair{6, value}}) a->midiMessage(0xB9, static_cast<uint8_t>(number), static_cast<uint8_t>(v));
    for (Arranger* a : {&soft, &normal, &mute}) hit(*a, 9, 38);
    ok &= level(normal) > 0.0f && level(soft) > 0.0f && level(soft) < 0.5f * level(normal) && level(mute) == 0.0f;

    Arranger hat;
    hit(hat, 9, 46);
    hat.midiMessage(0x99, 42, 30); // cichy zamkniety hi-hat i tak ucina otwarty
    hat.tick();
    ok &= hat.noise() && hat.noise()->key == 42;

    Arranger dry, wet;
    wet.midiMessage(0xB0, 72, 96);
    for (Arranger* a : {&dry, &wet}) {
        a->midiMessage(0xC0, 48, 0), hit(*a, 0, 60);
        for (int i = 0; i < 60; i++) a->tick();
        a->midiMessage(0x80, 60, 0);
        for (int i = 0; i < 48; i++) a->tick();
    }
    const auto sum = [](const Arranger& a) { float x = 0.0f; for (const Voice& v : a.voices) x += v.amplitude; return x; };
    return ok && sum(wet) > 1.5f * sum(dry);
}

// DPCM miksuje uderzenia, ma glosnosc i strojenie, a kazdy zestaw ma swoje brzmienia.
static bool samplesMix() {
    const auto hit = [](Arranger& a, int key, int velocity) { a.midiMessage(0x99, static_cast<uint8_t>(key), static_cast<uint8_t>(velocity)); };
    const auto size = [](const Arranger& a) { return a.sampleMix().size(); };
    Arranger a;
    hit(a, 36, 100), hit(a, 45, 100), a.tick();
    bool ok = size(a) == 2; // razem
    for (int i = 0; i < 5; i++) a.tick();
    hit(a, 62, 100), a.tick();
    ok &= size(a) == 3; // konga i ogony obu
    ok &= std::ranges::count(a.sampleMix(), 0, &dpcm::Layer::milliseconds) == 1; // konga od poczatku, a ogony od miejsca, w ktorym sa
    Arranger one, octaves; // orchestra hit w oktawach to ta sama probka: jedna, o 3 dB glosniejsza
    for (Arranger* x : {&one, &octaves}) x->midiMessage(0xC0, 55, 0), x->midiMessage(0x90, 65, 80);
    octaves.midiMessage(0x90, 77, 80);
    one.tick(), octaves.tick();
    ok &= size(one) == 1 && size(octaves) == 1 && std::abs(octaves.sampleMix()[0].decibels - one.sampleMix()[0].decibels - 3) <= 2;
    Arranger simple; // najprostszy miks w eksporcie: bez ogonow, ale nie bez uderzen
    simple.detail = dpcm::DETAILS.back();
    hit(simple, 36, 100), simple.tick(), hit(simple, 45, 100), simple.tick();
    ok &= size(simple) == 1;
    hit(a, 62, 100), a.tick();
    ok &= size(a) == 3; // ten sam beben zastepuje siebie
    for (int i = 0; i < 480; i++) a.tick();
    ok &= size(a) == 0 && !a.sampleHit.sound;

    Arranger loud, soft, low;
    for (const auto& [number, v] : {std::pair{99, 0x18}, std::pair{98, 45}, std::pair{6, 44}}) low.midiMessage(0xB9, static_cast<uint8_t>(number), static_cast<uint8_t>(v));
    hit(loud, 45, 100), hit(soft, 45, 50), hit(low, 45, 100);
    for (Arranger* x : {&loud, &soft, &low}) x->tick();
    const dpcm::Layer l = loud.sampleMix()[0], s = soft.sampleMix()[0], w = low.sampleMix()[0];
    ok &= std::abs(s.decibels - std::max(l.decibels - 12, s.sound->quietest)) <= 1 && w.cents == l.cents - 900 && l.milliseconds == 0;
    const auto bytes = dpcm::encode({l});
    ok &= bytes.size() % 16 == 1 && bytes.size() <= dpcm::MOST_BYTES && bytes.data() == dpcm::encode({l}).data() && bytes.data() != dpcm::encode({s}).data();

    Arranger faint, silent;
    silent.midiMessage(0xB9, 7, 0);
    for (Arranger* x : {&faint, &silent}) x->midiMessage(0xC9, 25, 0), hit(*x, 36, 50), x->tick();
    ok &= faint.sampleMix().size() == 1 && faint.sampleMix()[0].decibels == faint.sampleMix()[0].sound->quietest && size(silent) == 0;

    std::set<const RawSound*> kicks;
    for (const int program : {0, 8, 9, 11, 16, 24, 25, 30, 48}) {
        Arranger k;
        k.midiMessage(0xC9, static_cast<uint8_t>(program), 0), hit(k, 36, 100), k.tick();
        kicks.insert(k.sampleHit.sound ? k.sampleHit.sound->sample : nullptr);
    }
    return ok && kicks.size() >= 5 && !kicks.contains(nullptr);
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
        a.midiMessage(static_cast<uint8_t>(status), static_cast<uint8_t>(d1), static_cast<uint8_t>(d2));
    };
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

// Srodkowe glosy akordow nie trafiaja na trojkat, gdy bas milczy.
static bool chordsStayOffTriangle() {
    std::vector<TestNote> notes;
    const auto note = [&](int ch, int key, int at, int length) { notes.push_back({ch, key, 100, at, length}); };
    for (int beat = 0; beat < 64; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        for (const int k : {60, 64, 67, 71}) note(1, k + step, at, beat % 8 < 4 ? 460 : 240);
        if (beat % 16 < 8) note(0, 84 + step, at, 460), note(3, 79 + step, at, 460), note(4, 76 + step, at, 460); // raz ciasno, raz luzno
        if (beat % 16 != 15) note(2, 36 + step, at, 460);
    }
    const Arrangement plan = arrange(notes, std::array<uint8_t, 5>{80, 48, 33, 73, 68}, ArrangeParams{});
    return std::ranges::none_of(plan.notes, [](const auto& n) { return n.voice == TRIANGLE && n.channel != 2; });
}

// Portamento: CC5=64 to 23 poltony na sekunde od ostatniego klawisza; CC84 wskazuje poczatek tylko jednej nucie.
static bool glides() {
    Arranger a;
    const auto send = [&a](int status, int d1, int d2) {
        a.midiMessage(static_cast<uint8_t>(status), static_cast<uint8_t>(d1), static_cast<uint8_t>(d2));
    };
    const auto run = [&a](double seconds) { for (const double end = a.now() + seconds; a.now() < end;) a.tick(); };
    const auto pitch = [&a] { return std::ranges::max_element(a.voices, {}, &Voice::noteId)->pitch; }; // ostatnia nuta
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

// Trzymany ton nie zmienia okresu rejestru, takze odstrojony i bardzo wysoki: przelaczanie sasiednich slychac jako chrupanie.
static bool tonesAreSteady() {
    bool ok = true;
    for (const int key : {60, 84, 96, 105}) {
        Synth s;
        s.init(24000);
        for (const int ch : {0, 1}) s.midiMessage(static_cast<uint8_t>(0xC0 | ch), 80, 0), s.midiMessage(static_cast<uint8_t>(0x90 | ch), static_cast<uint8_t>(key), 100);
        std::vector<float> out(100);
        std::array<std::set<int>, MELODIC_VOICES> periods;
        for (int tick = 0; tick < 240; tick++) {
            s.render(out.data(), 100, [](int) {});
            for (size_t v = 0; v < periods.size(); v++) periods[v].insert(s.period(v));
        }
        ok &= std::ranges::all_of(periods, [](const auto& p) { return p.size() <= 2; }); // 0 przed pierwsza nuta
    }
    return ok;
}

// Z rownych tonow najglosniejszy stroi dokladnie, takze gdy wejdzie jako ostatni.
static bool loudestIsInTune() {
    Arranger a;
    const auto send = [&a](int status, int d1, int d2) {
        a.midiMessage(static_cast<uint8_t>(status), static_cast<uint8_t>(d1), static_cast<uint8_t>(d2));
    };
    const auto run = [&a](double seconds) { for (const double end = a.now() + seconds; a.now() < end;) a.tick(); };
    const auto detune = [&a](int channel) { for (const Voice& v : a.voices) if (v.noteId > 0 && v.channel == channel) return v.detune; return 99.0f; };
    for (int ch = 0; ch < 3; ch++) send(0xC0 | ch, 80, 0);
    send(0x90, 48, 60);
    run(0.3);
    bool ok = detune(0) == 0.0f;
    send(0x91, 48, 90);
    run(0.3);
    ok &= detune(1) == 0.0f && std::abs(detune(0)) > 4.9f;
    send(0x92, 60, 120);
    run(0.02);
    ok &= std::abs(detune(1)) > 0.0f && std::abs(detune(1)) < 3.0f; // plynnie
    run(0.3);
    return ok && detune(2) == 0.0f && std::abs(detune(1)) > 4.9f && std::abs(detune(0)) > 4.9f && detune(0) != detune(1);
}

// Odstrojenie to cale kroki timera w granicach 5 centow; wyzej, gdzie krok jest wiekszy, oba kanaly stroja. Reaguje tez na pitch bend.
static bool detuneIsSmall() {
    bool ok = true;
    for (const int key : {36, 48, 60, 66, 72, 84}) {
        Synth s;
        s.init(24000);
        std::vector<float> out(100);
        const auto apart = [&] { // centy miedzy dwoma kanalami pulse
            for (int tick = 0; tick < 120; tick++) s.render(out.data(), 100, [](int) {});
            std::vector<double> periods;
            for (size_t v = 0; v < SAW; v++)
                if (s.arranger.voices[v].noteId) periods.push_back(s.period(v) + 1.0);
            return periods.size() == 2 ? std::abs(1200.0 * std::log2(periods[0] / periods[1])) : -1.0;
        };
        for (const int ch : {0, 1}) s.midiMessage(static_cast<uint8_t>(0xC0 | ch), 80, 0);
        s.midiMessage(0x90, static_cast<uint8_t>(key), 100), s.midiMessage(0x91, static_cast<uint8_t>(key + 2), 90);
        ok &= std::abs(apart() - 200.0) < 8.0;
        s.midiMessage(0xE1, 0, 0); // dwa poltony w dol: teraz ten sam dzwiek
        const double same = apart();
        ok &= key <= 60 ? same > 1.0 && same <= 5.1 : same == 0.0;
    }
    return ok;
}

// Ptaki i telefon to nuty na pulse, a nie szum. Obcy bank to nie efekt.
static bool effectsAreNotes() {
    bool ok = true;
    for (const int program : {123, 124}) {
        const auto effects = [](const Arranger& a) { return std::ranges::count_if(a.voices, [](const Voice& v) { return v.noteId && !v.program && v.amplitude > 0.0f; }); };
        const auto play = [program](Arranger& a, int bank) {
            a.midiMessage(0xB0, 0, static_cast<uint8_t>(bank));
            a.midiMessage(0xC0, static_cast<uint8_t>(program), 0);
            a.midiMessage(0x90, 60, 100);
            for (int i = 0; i < 12; i++) a.tick();
        };
        Arranger effect, other;
        play(effect, 0), play(other, 99);
        ok &= effects(effect) == 1 && !effect.noise() && effects(other) == 0;
        effect.midiMessage(0x80, 60, 0);
        for (int i = 0; i < 120; i++) effect.tick();
        ok &= effect.idle();
    }
    return ok;
}

// Szum ma jedna regule dla wszystkiego: morza nie przerywa cichy trojkat, a wazniejszy werbel tak, i na dobre.
static bool seaIsAnInstrument() {
    Arranger a;
    const auto run = [&a](double seconds) { for (const double end = a.now() + seconds; a.now() < end;) a.tick(); };
    const auto sea = [&a] { return a.noise() && a.noise()->sound->held(); };
    a.midiMessage(0xC0, 122, 0), a.midiMessage(0x90, 60, 100);
    run(1.2);
    a.midiMessage(0x99, 84, 63);
    run(0.01);
    bool ok = sea();
    a.midiMessage(0x99, 38, 100);
    run(0.01);
    ok &= !sea();
    run(1.0);
    return ok && !a.noise();
}

// Sekcja zaczyna sie tam, gdzie zmienia sie sklad, a nie co stala liczbe taktow. Tu w takcie 10, choc jeden instrument wchodzi pol
// taktu pozniej, i w takcie 20, gdy melodia przechodzi z pojedynczych nut na akordy.
static bool sectionsFollowInstruments() {
    std::vector<TestNote> notes;
    constexpr int BEAT = 480;
    for (int beat = 0; beat < 120; beat++) {
        const int at = beat * BEAT, step = beat * 5 % 7;
        notes.push_back({0, 76 + step, 100, at, BEAT - 20});
        notes.push_back({2, 36 + step, 100, at, BEAT - 20});
        if (beat >= 40) notes.push_back({1, 64 + step, 90, at, BEAT - 20});
        if (beat >= 42) notes.push_back({3, 57 + step, 90, at, BEAT - 20});
        if (beat >= 80) notes.push_back({0, 72 + step, 100, at, BEAT - 20});
    }
    const Arrangement plan = arrange(notes, std::array<uint8_t, 4>{80, 48, 33, 73}, ArrangeParams{});
    const auto section = [&](double time) { return static_cast<int>(std::lround(time / 0.5)) / 40; }; // 120 uderzen na minute
    std::map<int, int> kind;
    for (const auto& n : plan.notes)
        if (kind.try_emplace(section(n.start), n.section).first->second != n.section) return false;
    return kind[0] != kind[1] && kind[1] != kind[2] && kind[0] != kind[2];
}

// Trzy razy ten sam fragment, w srodku z dodatkowymi partiami: pierwszy i ostatni to ten sam rodzaj sekcji, wiec graja tak samo,
// a melodia gra zawsze. Zwraca liczbe nut zagranych inaczej, a przy braku melodii -1.
static int repeatedDifferently() {
    std::vector<TestNote> notes;
    const auto note = [&](int ch, int key, int at, int length) { notes.push_back({ch, key, 100, at, length}); };
    constexpr int BEAT = 480, SECTION = 32 * BEAT;
    for (int part = 0; part < 3; part++)
        for (int beat = 0; beat < 32; beat++) {
            const int at = part * SECTION + beat * BEAT, step = beat * 5 % 7;
            note(0, 84 + step, at, BEAT - 20);                                         // melodia
            for (const int k : {60, 64, 67}) note(1, k + step, at, BEAT - 20);         // akordy
            note(2, 36 + step, at, BEAT - 20);                                         // bas
            if (part == 1) note(3, 76 + step, at, BEAT - 20), note(4, 79 + step, at, BEAT - 20);
        }
    const Arrangement plan = arrange(notes, std::array<uint8_t, 5>{80, 48, 33, 73, 68}, ArrangeParams{});
    int different = 0;
    for (const auto& n : plan.notes) {
        if (n.channel == 0 && n.pool < 0) return -1;
        if (n.start > 15.9) continue; // 120 uderzen na minute
        const int again = plan.find(n.channel, n.key, n.start + 32.0);
        different += again < 0 || plan.notes[static_cast<size_t>(again)].pool != n.pool || plan.notes[static_cast<size_t>(again)].section != n.section;
    }
    return different;
}

int main() {
    int failures = 0;
    if (!topNoteIsMelody()) {
        std::printf("melodia nie jest najwyzsza nuta akordu\n");
        failures++;
    }
    if (!lowVoiceKeepsItsOctave()) {
        std::printf("niski glos skacze o oktawe\n");
        failures++;
    }
    if (!detuneIsSmall()) {
        std::printf("odstrojenie wieksze niz 5 centow, brak go albo nie reaguje na pitch bend\n");
        failures++;
    }
    if (!seaIsAnInstrument()) {
        std::printf("dzwieki trwajace na szumie maja osobne reguly\n");
        failures++;
    }
    if (!sectionsFollowInstruments()) {
        std::printf("sekcje nie ida za instrumentami\n");
        failures++;
    }
    if (!melodyOutlastsItsAccompaniment()) {
        std::printf("akompaniament przerywa melodie\n");
        failures++;
    }
    if (!freedChannelIsUsed()) {
        std::printf("zwolniony kanal stoi pusty\n");
        failures++;
    }
    if (!linesStayWhole()) {
        std::printf("linia ma dziury albo ktos przerywa melodie\n");
        failures++;
    }
    if (!everythingFollowsVolume()) {
        std::printf("cos nie slucha glosnosci kanalu\n");
        failures++;
    }
    if (!followsGsAndXg()) {
        std::printf("perkusja albo kontrolery niezgodne z GS lub XG\n");
        failures++;
    }
    if (!cymbalSwells()) {
        std::printf("reverse cymbal nie narasta do konca nuty\n");
        failures++;
    }
    if (!samplesMix()) {
        std::printf("perkusja na DPCM: BLAD\n");
        failures++;
    }
    if (!vrc6CanBeOff()) {
        std::printf("kanaly VRC6 graja mimo wylaczenia albo milcza mimo wlaczenia\n");
        failures++;
    }
    if (!bassSoundsAnOctaveUp()) {
        std::printf("bas nie gra o oktawe wyzej\n");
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
    if (!chordsStayOffTriangle()) {
        std::printf("akord wchodzi na trojkat\n");
        failures++;
    }
    if (!loudestIsInTune()) {
        std::printf("najglosniejszy z rownych tonow jest odstrojony\n");
        failures++;
    }
    if (!tonesAreSteady()) {
        std::printf("trzymany ton zmienia wysokosc\n");
        failures++;
    }
    if (!glides()) {
        std::printf("portamento nie dziala\n");
        failures++;
    }
    if (!effectsAreNotes()) {
        std::printf("ptaki lub telefon graja nie tam, gdzie powinny\n");
        failures++;
    }
    if (const int different = repeatedDifferently(); different != 0) {
        std::printf("powtorki: %d nut inaczej\n", different);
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
