// Losowy strumien MIDI, bloki i czestotliwosci: plugin ma nie wyjsc poza tablice (asercje libstdc++),
// nie wyprodukowac NaN i zamilknac po All Notes Off.
#include "../src/SongFacts.h"
#include "../src/Synth.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <map>
#include <set>
#include <random>
#include <span>

struct TestNote { int channel, key, velocity, at, length; }; // czas w tikach, 480 = pol sekundy

struct Played { // nuta, ktora dostala kanal
    int channel, key, voice; // key: to, co slychac
    double start, seconds;   // seconds: jak dlugo miala kanal, zanim puszczono klawisz
};

static std::vector<Played> play(const std::vector<TestNote>& notes, std::span<const uint8_t> programs, bool vrc6 = true, std::span<const uint8_t> volumes = {}) {
    struct Event { int time; std::array<uint8_t, 3> data; };
    std::vector<Event> events;
    for (const TestNote& n : notes) {
        events.push_back({n.at, {static_cast<uint8_t>(0x90 | n.channel), static_cast<uint8_t>(n.key), static_cast<uint8_t>(n.velocity)}});
        events.push_back({n.at + n.length, {static_cast<uint8_t>(0x80 | n.channel), static_cast<uint8_t>(n.key), 0}});
    }
    std::ranges::stable_sort(events, [](const Event& a, const Event& b) { return a.time != b.time ? a.time < b.time : a.data[0] < b.data[0]; });
    Arranger a;
    a.setVrc6(vrc6);
    for (size_t ch = 0; ch < programs.size(); ch++) a.midiMessage(static_cast<uint8_t>(0xC0 | ch), programs[ch], 0);
    for (size_t ch = 0; ch < volumes.size(); ch++) a.midiMessage(static_cast<uint8_t>(0xB0 | ch), 7, volumes[ch]);
    std::map<int, Played> played;
    for (size_t next = 0; next < events.size();) {
        const double now = a.now();
        for (; next < events.size() && events[next].time < now * 960.0 + 2.0; next++) a.midiMessage(events[next].data[0], events[next].data[1], events[next].data[2]);
        a.tick();
        for (int v = 0; v < MELODIC_VOICES; v++)
            if (const Voice& x = a.voices[static_cast<size_t>(v)]; x.noteId && x.sounding)
                played.try_emplace(x.noteId, Played{x.channel, x.key, v, now, 0.0}).first->second.seconds += 1.0 / Arranger::TICK_RATE;
    }
    std::vector<Played> list;
    for (const auto& [id, n] : played) list.push_back(n);
    return list;
}
static int count(const std::vector<Played>& list, const auto& what) { return static_cast<int>(std::ranges::count_if(list, what)); }

// Melodia akordu to zawsze jego najwyzsza nuta, chocby co druga byla cichsza od nizszej.
static bool topNoteIsMelody() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 32; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        notes.push_back({0, 61 + step, 101, at, 460});
        notes.push_back({0, 73 + step, beat % 2 ? 61 : 101, at, 460});
        for (int ch = 1; ch < 6; ch++) notes.push_back({ch, 50 + 2 * ch, 90, at, 460});
    }
    return count(play(notes, std::array<uint8_t, 6>{21, 48, 48, 48, 48, 48}), [](const Played& n) { return n.channel == 0 && n.key >= 73 && n.seconds > 0.45; }) == 32;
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
    return count(play(notes, std::array<uint8_t, 4>{80, 81, 33, 73}), [](const Played& n) { return n.channel == 0 && n.key >= 84 && n.seconds > 1.9; }) == 16;
}

// Glos, ktory schodzi ponizej zasiegu pulse 2A03, trzyma na VRC6 zapisana oktawe.
static bool lowVoiceKeepsItsOctave() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 64; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        notes.push_back({0, 28 + step, 100, at, 460});
        for (const int k : {60, 64, 67}) notes.push_back({1, k + step, 60, at, 230});
        notes.push_back({2, 21 + step, 100, at, 460}); // zajmuje trojkat
        notes.push_back({3, 84 + step, 100, at, 460});
    }
    int beat = 0;
    for (const Played& n : play(notes, std::array<uint8_t, 4>{80, 48, 33, 73}))
        if (n.channel == 0 && ((n.voice != VRC_PULSE1 && n.voice != VRC_PULSE2) || n.key != 28 + beat++ * 5 % 7)) return false;
    return beat == 64;
}

// Bas z cichszym echem na drugim kanale (motyw z lobby Kahoot) gra tylko na trojkacie, takze gdy nic nad nim nie brzmi.
static bool bassKeepsItsWave() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 64; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        notes.push_back({0, 36 + step, 100, at, 230});
        notes.push_back({1, 36 + step, 70, at + 120, 230});
        if (beat % 8 < 5) notes.push_back({2, 67 + step, 100, at + 240, 200});
    }
    const auto played = play(notes, std::array<uint8_t, 3>{87, 87, 80});
    return count(played, [](const Played& n) { return n.channel == 0 && n.voice == TRIANGLE && n.seconds > 0.2; }) == 64 && count(played, [](const Played& n) { return n.channel < 2 && n.voice != TRIANGLE; }) == 0;
}

// Numer kanalu MIDI i to, co gralo wczesniej, nie zmienia rozdzialu nut.
static bool onlyTheStateCounts() {
    const auto passage = [](int shift, int at, std::vector<TestNote>& notes) {
        for (int i = 0; i < 32; i++)
            for (int part = 0; part < 6; part++)
                if (i % (part + 1) == 0) notes.push_back({(part + shift) % 6, 40 + 8 * part + i * 5 % 7, 100 - 5 * part, at + i * 240, 200 * (part + 1)});
    };
    const auto voices = [](const std::vector<Played>& list, double from) {
        std::vector<std::array<int, 2>> v;
        for (const Played& n : list)
            if (n.start >= from) v.push_back({n.key, n.voice == SAW || n.voice == TRIANGLE ? n.voice : 0});
        std::ranges::sort(v);
        return v;
    };
    std::vector<TestNote> plain, moved;
    passage(0, 0, plain);
    for (int i = 0; i < 16; i++) moved.push_back({i % 6, 30 + i * 11 % 50, 120, i * 120, 100});
    passage(2, 4800, moved);
    const std::array<uint8_t, 6> programs{38, 81, 48, 0, 80, 73};
    std::array<uint8_t, 6> turned{};
    for (size_t i = 0; i < 6; i++) turned[(i + 2) % 6] = programs[i];
    return voices(play(plain, programs), 0.0) == voices(play(moved, turned), 4.9);
}

// Melodii nie przerywa zadna inna partia.
static bool melodyIsWhole() {
    std::vector<TestNote> notes;
    for (int beat = 0; beat < 96; beat++) {
        const int at = beat * 480, step = beat * 5 % 7;
        notes.push_back({0, 77 + step, 100, at, 470});
        for (int ch = 1; ch < 8; ch++) // siedem linii w coraz innym rytmie, wiec kanaly raz sa wolne, a raz nie
            for (int k = 0; k < 480; k += 60 + 60 * ch) notes.push_back({ch, 40 + 4 * ch + step, 100, at + k, 50 + 60 * ch});
    }
    return count(play(notes, std::array<uint8_t, 8>{80, 80, 81, 80, 48, 73, 68, 71}, true, std::array<uint8_t, 8>{100, 88, 86, 84, 82, 80, 78, 76}), [](const Played& n) { return n.channel == 0 && n.seconds > 0.45; }) == 96;
}

// Basy GM graja o oktawe wyzej na kazdym kanale, a obcy instrument tam, gdzie zapisano.
static bool bassSoundsAnOctaveUp() {
    const auto octave = [](int program, int other) { // jeden na trojkacie, drugi na pulse
        Arranger a;
        for (const int ch : {0, 1}) a.midiMessage(static_cast<uint8_t>(0xC0 | ch), static_cast<uint8_t>(ch ? other : program), 0), a.midiMessage(static_cast<uint8_t>(0x90 | ch), 36, 100);
        for (int i = 0; i < 12; i++) a.tick();
        int sounding = 0;
        float pitch = 0.0f;
        for (const Voice& v : a.voices)
            if (v.amplitude > 0.0f) pitch = sounding++ && v.pitch != pitch ? 0.0f : v.pitch;
        return sounding == 2 ? pitch : 0.0f;
    };
    return octave(33, 34) == 48.0f && octave(38, 39) == 48.0f && octave(80, 80) == 36.0f;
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

// Bank 8 Yamahy: wlasne numery programow, szumy od C6 w gore i velocity, ktore wybiera technike. W GS to zwykla odmiana.
static bool playsMegaVoice() {
    const auto start = [](Arranger& a, bool xg, uint8_t lsb, uint8_t program) {
        if (xg) a.sysEx(std::vector<uint8_t>{0xF0, 0x43, 0x10, 0x4C, 0, 0, 0x7E, 0, 0xF7});
        a.midiMessage(0xB0, 0, 8), a.midiMessage(0xB0, 32, lsb), a.midiMessage(0xC0, program, 0);
    };
    const auto loudness = [](Arranger& a, int key, int velocity) {
        a.midiMessage(0x90, static_cast<uint8_t>(key), static_cast<uint8_t>(velocity)), a.tick();
        float x = 0.0f;
        for (const Voice& v : a.voices) x += v.amplitude;
        return x;
    };
    Arranger open, dead, noise, gs, live, plain;
    start(open, true, 0, 1), start(dead, true, 0, 1), start(noise, true, 0, 1), start(gs, false, 0, 1), start(live, true, 32, 64), start(plain, true, 0, 1);
    bool ok = open.midi.channels[0].program == 25 && gs.midi.channels[0].program == 1 && live.midi.channels[0].program == 56;
    ok &= loudness(noise, 98, 100) == 0.0f && loudness(gs, 98, 100) > 0.0f && loudness(live, 98, 100) > 0.0f;
    ok &= loudness(open, 60, 55) > loudness(dead, 60, 65);
    plain.midiMessage(0xB0, 0, 0), plain.midiMessage(0xB0, 32, 0), plain.midiMessage(0xC0, 1, 0); // powrot do zwyklego banku
    // Utwor bez resetu XG: zdradza go ustawienie XG albo zestaw perkusyjny, takze po wybraniu instrumentu.
    Arranger setting, kit;
    start(setting, false, 1, 2), start(kit, false, 1, 2);
    setting.sysEx(std::vector<uint8_t>{0xF0, 0x7E, 0x7F, 9, 1, 0xF7}), start(setting, false, 1, 2);
    setting.sysEx(std::vector<uint8_t>{0xF0, 0x43, 0x10, 0x4C, 2, 1, 0x5A, 1, 0xF7});
    kit.midiMessage(0xB9, 0, 127), kit.midiMessage(0xC9, 0, 0);
    ok &= loudness(setting, 98, 100) == 0.0f && loudness(kit, 98, 100) == 0.0f;
    return ok && plain.midi.channels[0].program == 1 && plain.midi.channels[0].megaVoice < 0;
}

// MT-32: wlasne numery brzmien od chwili, gdy utwor wysle dane tylko dla niego; reset GM albo GS wraca do numerow GM.
static bool playsMt32() {
    const std::vector<uint8_t> display{0xF0, 0x41, 0x10, 0x16, 0x12, 0x20, 0, 0, 0x41, 0x1F, 0xF7}, volume{0xF0, 0x41, 0x10, 0x16, 0x12, 0x10, 0, 0x16, 0x64, 0x76, 0xF7};
    const std::vector<uint8_t> gm{0xF0, 0x7E, 0x7F, 9, 1, 0xF7};
    const auto program = [](Arranger& a) { return a.midiMessage(0xC1, 64, 0), a.midi.channels[1].program; };
    Arranger mt, plain, back;
    mt.sysEx(display), plain.sysEx(volume), back.sysEx(display), back.sysEx(gm), back.sysEx(display);
    return mt.midi.channels[1].program == 36 && mt.midi.channels[1].bendRange == 12.0f && program(mt) == 32 && program(plain) == 64 && program(back) == 64;
}

// Bank 127 to w GS brzmienia MT-32, a bez resetu GS zestaw perkusyjny XG. Z odmian efektow graja tylko dzwonki wietrzne i telefon.
static bool knowsBanks() {
    const std::vector<uint8_t> gs{0xF0, 0x41, 0x10, 0x42, 0x12, 0x40, 0, 0x7F, 0, 0x41, 0xF7};
    const auto play = [](Arranger& a, uint8_t bank, uint8_t program) {
        a.midiMessage(0xB0, 0, bank), a.midiMessage(0xC0, program, 0), a.midiMessage(0x90, 60, 100);
        for (int i = 0; i < 24; i++) a.tick(); // efekty narastaja
        return std::ranges::any_of(a.voices, [](const Voice& v) { return v.amplitude > 0.0f; }) || a.noiseHit.sound;
    };
    Arranger roland, yamaha, chimes, laugh, rain, sea;
    for (Arranger* a : {&roland, &chimes, &laugh, &rain, &sea}) a->sysEx(gs);
    play(roland, 127, 64), play(yamaha, 127, 25);
    return roland.midi.channels[0].program == 32 && !roland.midi.channels[0].drums && yamaha.midi.channels[0].drums && yamaha.midi.channels[0].xg &&
           play(chimes, 5, 124) && !play(laugh, 1, 126) && !play(rain, 1, 122) && play(sea, 0, 122);
}

// Zestawy latynoskie i orientalne Yamahy maja wlasny uklad klawiszy; zwykly zestaw z banku 127 zostaje bez zmian.
static bool knowsYamahaKits() {
    const auto key = [](uint8_t bank, uint8_t program, uint8_t played) {
        Arranger a;
        a.sysEx(std::vector<uint8_t>{0xF0, 0x43, 0x10, 0x4C, 0, 0, 0x7E, 0, 0xF7});
        a.midiMessage(0xB9, 0, bank), a.midiMessage(0xC9, program, 0);
        const auto sound = drums::soundOf(a.midi.channels[9], played);
        return sound ? sound->key : 0;
    };
    return key(126, 43, 36) == 60 && key(126, 36, 62) == 86 && key(126, 64, 32) == 46 && key(126, 36, 25) == 0 && key(126, 43, 49) == 49 && key(127, 0, 36) == 36;
}

static MidiFile fileOf(std::vector<uint8_t> track, bool riff = false);

// Utwor na MT-32 bez zadnego podpisu poznaje sie po basie na numerze saksofonu, tylko gdy caly gra na kanalach 2..10.
static bool recognisesMt32Song() {
    const auto song = [](uint8_t channel, uint8_t key) {
        std::vector<uint8_t> t{0, static_cast<uint8_t>(0xC0 | channel), 68};
        for (int i = 0; i < 12; i++) t.insert(t.end(), {0, static_cast<uint8_t>(0x90 | channel), key, 100, 48, static_cast<uint8_t>(0x80 | channel), key, 0});
        t.insert(t.end(), {0, 0xFF, 0x2F, 0});
        return listen(fileOf(t), true).isMt32;
    };
    return song(1, 33) && !song(0, 33) && !song(1, 65);
}

// Niski riff przechodzacy przez granice trojkata (D3) gra jedna fala: trojkatem, gdy gra sam, a pulse, gdy w przerwach miedzy jego nutami gra bas.
static bool lowRiffKeepsItsWave() {
    const auto waves = [](bool bass) {
        std::vector<uint8_t> t{0, 0xC0, 2, 0, 0xC1, 38};
        for (int i = 0; i < 24; i++) {
            const uint8_t key = i % 2 ? 56 : 44;
            t.insert(t.end(), {0, 0x90, key, 100, 24, 0x80, key, 0});
            if (bass) t.insert(t.end(), {0, 0x91, 32, 100, 24, 0x81, 32, 0});
        }
        t.insert(t.end(), {0, 0xFF, 0x2F, 0});
        const MidiFile file = fileOf(t);
        Arranger a;
        a.know(listen(file, true));
        std::set<bool> triangle;
        size_t next = 0;
        for (long tick = 0; tick < static_cast<long>(file.duration * Arranger::TICK_RATE); tick++) {
            for (; next < file.events.size() && file.events[next].seconds * Arranger::TICK_RATE < static_cast<double>(tick) + 0.5; next++)
                a.midiMessage(file.events[next].status, file.events[next].d1, file.events[next].d2);
            a.tick();
            for (const Note& n : a.playing())
                if (n.channel == 0 && n.sounding) triangle.insert(n.voice == TRIANGLE);
        }
        return triangle;
    };
    return waves(false) == std::set{true} && waves(true) == std::set{false};
}

// Niska partia pily zostaje na pile takze wtedy, gdy bas milknie; bez VRC6 pily nie ma i nuta idzie na trojkat.
static bool sawKeepsItsLine() {
    const auto voiceOf = [](bool vrc6) {
        Arranger a;
        a.setVrc6(vrc6);
        a.midiMessage(0xC0, 81, 0), a.midiMessage(0x90, 41, 100), a.tick();
        return a.playing().front().voice;
    };
    return voiceOf(true) == SAW && voiceOf(false) == TRIANGLE;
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
    const int fresh = dpcm::encode(one.sampleMix()).start, tail = dpcm::encode({{one.sampleMix()[0].sound, 0, 0, 40}}).start;
    ok &= fresh == dpcm::REST && tail != dpcm::REST; // ogon zaczyna sie w srodku fali
    hit(a, 62, 100), a.tick();
    ok &= size(a) == 3; // ten sam beben zastepuje siebie
    for (int i = 0; i < 480; i++) a.tick();
    ok &= size(a) == 0 && !a.sampleHit.sound;

    Arranger loud, soft, low;
    for (const auto& [number, v] : {std::pair{99, 0x18}, std::pair{98, 45}, std::pair{6, 44}}) low.midiMessage(0xB9, static_cast<uint8_t>(number), static_cast<uint8_t>(v));
    hit(loud, 45, 60), hit(soft, 45, 30), hit(low, 45, 60);
    for (Arranger* x : {&loud, &soft, &low}) x->tick();
    const dpcm::Layer l = loud.sampleMix()[0], s = soft.sampleMix()[0], w = low.sampleMix()[0];
    ok &= std::abs(s.decibels - std::max(l.decibels - 12, s.sound->quietest)) <= 1 && w.cents == l.cents - 900 && l.milliseconds == 0;
    const auto& bytes = dpcm::encode({l}).data;
    ok &= bytes.size() % 16 == 1 && bytes.size() <= dpcm::MOST_BYTES && bytes.data() == dpcm::encode({l}).data.data() && bytes.data() != dpcm::encode({s}).data.data();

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
        a.setVrc6(vrc6);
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
    return ok;
}

// Trojkat bez instrumentu basowego gra niska linie, a nie akordy, ktore lewa reka gra na przemian z basem.
static bool triangleIsSteady() {
    const auto onTriangle = [](bool stride) {
        std::vector<TestNote> notes;
        for (int beat = 0; beat < 64; beat++) {
            const int at = beat * 480, step = beat / 8 * 5 % 7;
            notes.push_back({0, 76 + beat * 3 % 8, 100, at, 460});
            if (!stride || beat % 2 == 0) notes.push_back({1, 36 + step, 100, at, 460});
            if (!stride || beat % 2 == 1)
                for (const int k : {52, 57}) notes.push_back({1, k + step, 100, at, 460});
        }
        const auto played = play(notes, std::array<uint8_t, 2>{0, 0});
        return std::pair{count(played, [](const Played& n) { return n.voice == TRIANGLE; }), count(played, [](const Played& n) { return n.voice == TRIANGLE && n.key < 48; })};
    };
    std::vector<TestNote> riff; // niska gitara w pauzach basu nie wskakuje na trojkat
    for (int beat = 0; beat < 64; beat++) riff.push_back({beat % 2, 40 + beat * 5 % 7, 100, beat * 480, 400});
    const auto played = play(riff, std::array<uint8_t, 2>{33, 30});
    if (count(played, [](const Played& n) { return n.voice == TRIANGLE; }) != 32 || count(played, [](const Played& n) { return n.channel == 1 && n.voice != TRIANGLE; }) != 32) return false;
    return onTriangle(true) == std::pair{32, 32} && onTriangle(false) == std::pair{64, 64};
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
                for (const int ch : {1, 2, 3}) notes.push_back({ch, 74 + 3 * ch + bar, 100, at, 1900});
        }
        return play(notes, std::array<uint8_t, 4>{24, 73, 68, 71});
    };
    const auto ownNote = [](const Played& n) { return n.channel == 0; };
    return count(pluck(true), ownNote) == 128 && count(pluck(false), [](const Played& n) { return n.seconds > 0.4; }) > 80; // reszte przerywa ten sam dzwiek uderzony znowu albo nastepny bas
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
    return count(play(notes, std::array<uint8_t, 5>{80, 48, 33, 73, 68}), [](const Played& n) { return n.voice == TRIANGLE && n.channel != 2; }) == 0;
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
    send(0x90, 53, 60);
    run(0.3);
    bool ok = detune(0) == 0.0f;
    send(0x91, 53, 90);
    run(0.3);
    ok &= detune(1) == 0.0f && std::abs(detune(0)) > 4.9f;
    send(0x92, 65, 120);
    run(0.02);
    ok &= std::abs(detune(1)) > 0.0f && std::abs(detune(1)) < 3.0f; // plynnie
    run(0.3);
    return ok && detune(2) == 0.0f && std::abs(detune(1)) > 4.9f && std::abs(detune(0)) > 4.9f && detune(0) != detune(1);
}

// Odstrojenie to cale kroki timera w granicach 5 centow, a wyzej jeden krok. Dopiero tam, gdzie i on jest za duzy, oba kanaly stroja.
// Oba leza blisko wlasciwej wysokosci. Reaguje tez na pitch bend.
static bool detuneIsSmall() {
    bool ok = true;
    for (const int key : {36, 48, 60, 66, 71, 72, 84}) {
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
        s.midiMessage(0xC2, 33, 0), s.midiMessage(0x92, 23, 100); // zajmuje trojkat, inaczej gralby na nim nizszy z dwoch
        s.midiMessage(0x90, static_cast<uint8_t>(key), 100), s.midiMessage(0x91, static_cast<uint8_t>(key + 2), 90);
        ok &= std::abs(apart() - 200.0) < 8.0;
        s.midiMessage(0xE1, 0, 0); // dwa poltony w dol: teraz ten sam dzwiek
        const double same = apart();
        ok &= key <= 60 ? same > 1.0 && same <= 7.0 : key <= 72 ? same > 5.0 && same < 10.0 : same == 0.0;
        for (size_t v = 0; v < SAW; v++)
            if (s.arranger.voices[v].noteId) ok &= std::abs(1200.0 * std::log2((s.period(v) + 1.0) / (timer::exactPeriod(v, static_cast<float>(key)) + 1.0))) <= timer::COARSE;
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

// Trzy razy ten sam fragment, w srodku z dodatkowymi partiami: pierwszy i ostatni graja tak samo, a melodia gra zawsze i tak samo
// takze tam. Zwraca liczbe nut zagranych inaczej, a przy braku melodii -1.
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
    // Pierwsze nuty utworu maja mniej za soba, wiec porownanie zaczyna sie od drugiej cwiercnuty.
    std::array<std::set<std::array<int, 4>>, 3> parts; // kiedy, kanal, klawisz i fala; kanaly pulse brzmia tak samo
    int melody = 0;
    for (const Played& n : play(notes, std::array<uint8_t, 5>{80, 48, 33, 73, 68})) {
        const int beat = static_cast<int>(std::lround(n.start * 2.0));
        melody += n.channel == 0 && n.seconds > 0.45;
        if (beat % 32) parts[static_cast<size_t>(beat / 32)].insert({beat % 32, n.channel, n.key, std::max<int>(n.voice, VRC_PULSE2)});
    }
    if (melody != 96) return -1;
    std::vector<std::array<int, 4>> different;
    std::ranges::set_symmetric_difference(parts[0], parts[2], std::back_inserter(different));
    return static_cast<int>(different.size());
}

// Zapisuje jedna sciezke (bez naglowka i konca) jako plik i go czyta. `riff`: w opakowaniu .rmi
static MidiFile fileOf(std::vector<uint8_t> track, bool riff) {
    track.insert(track.end(), {0, 0xFF, 0x2F, 0});
    std::vector<uint8_t> data{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96, 'M', 'T', 'r', 'k', 0, 0, static_cast<uint8_t>(track.size() >> 8), static_cast<uint8_t>(track.size())};
    data.insert(data.end(), track.begin(), track.end());
    if (riff) {
        const auto size = static_cast<uint8_t>(data.size());
        data.insert(data.begin(), {'R', 'I', 'F', 'F', static_cast<uint8_t>(size + 12), 0, 0, 0, 'R', 'M', 'I', 'D', 'd', 'a', 't', 'a', size, 0, 0, 0});
    }
    const auto path = std::filesystem::temp_directory_path() / "nesvrc6_robustness_test.mid";
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    MidiFile file(path);
    std::filesystem::remove(path);
    return file;
}

// Partia gra przez caly utwor jedna szerokoscia, takze akordy, dzwieki wspolne z innym kanalem i nuty, ktore raz graja na 2A03, a raz na VRC6.
static bool partKeepsWidth() {
    std::vector<uint8_t> track{0, 0xC0, 45, 0, 0xC1, 45, 0, 0xC2, 48, 0, 0xC3, 68};
    for (int step = 0; step < 200; step++)
        for (uint8_t ch = 0; ch < 4; ch++) {
            const auto key = static_cast<uint8_t>(56 + ch * 4 + step * (5 + ch) % 11);
            const bool chord = (step / 3 + ch) % 4 == 0;
            const uint8_t wait = ch == 3 ? 24 : 0;
            track.insert(track.end(), {0, static_cast<uint8_t>(0x90 | ch), key, 90});
            if (chord) track.insert(track.end(), {0, static_cast<uint8_t>(0x90 | ch), static_cast<uint8_t>(key - 5), 90});
            track.insert(track.end(), {wait, static_cast<uint8_t>(0xB0 | ch), 123, 0});
        }
    const MidiFile file = fileOf(track);
    Arranger a;
    a.song = listen(file, true);
    std::map<int, int> widths;
    std::set<int> chips;
    size_t next = 0;
    for (long t = 0; t < static_cast<long>(file.duration * Arranger::TICK_RATE); t++) {
        for (; next < file.events.size() && file.events[next].seconds * Arranger::TICK_RATE < static_cast<double>(t) + 0.5; next++) a.midiMessage(file.events[next].status, file.events[next].d1, file.events[next].d2);
        a.tick();
        for (size_t i = 0; i < 4; i++) {
            const Voice& v = a.voices[i];
            if (v.amplitude <= 0.0f) continue;
            const int width = i >= VRC_PULSE1 ? v.duty : v.duty >= 6 ? HALF : v.duty >= 3 ? QUARTER : NARROW; // jak Synth
            if (widths.try_emplace(v.channel, width).first->second != width) return false;
            chips.insert(i >= VRC_PULSE1);
        }
    }
    return widths.size() >= 3 && chips.size() == 2;
}

// Gdy pulse brakuje, partia, ktorej nuty przepadaja, dostaje wolna pile. Gdy pila ma juz wlasciciela, nie dostaje jej nikt inny.
// Kazda partia gra jedna fala przez caly utwor: takze bas i pila z akordami. Tylko dalsze nuty akordow z pulse moga zejsc na trojkat.
static bool partsKeepOneWave() {
    for (const bool owner : {false, true}) {
        constexpr std::array<uint8_t, 7> KEYS{76, 72, 67, 64, 60, 55, 36};
        const std::array<uint8_t, 7> programs{static_cast<uint8_t>(owner ? 81 : 73), 72, 71, 70, 69, 68, 33};
        std::vector<uint8_t> track;
        for (uint8_t c = 0; c < 7; c++) track.insert(track.end(), {0, static_cast<uint8_t>(0xC0 | c), programs[c]});
        const auto strike = [&track](uint8_t status, uint8_t c, int key, uint8_t wait) {
            track.insert(track.end(), {wait, static_cast<uint8_t>(status | c), static_cast<uint8_t>(key), static_cast<uint8_t>(status == 0x90 ? 100 - 4 * c : 0)});
        };
        for (int beat = 0; beat < 32; beat++)
            for (const uint8_t status : {uint8_t{0x90}, uint8_t{0x80}})
                for (uint8_t c = 0; c < 7; c++) {
                    if (c == 6 && beat % 8 > 5) continue; // przerwy basu
                    const int key = KEYS[c] + beat % 3 - (c == 5 && beat % 2 ? 12 : 0);
                    strike(status, c, key, static_cast<uint8_t>(c ? 0 : 60));
                    if (c == 6 || c == 0) strike(status, c, key - 5, 0);
                }
        const MidiFile file = fileOf(track);
        const SongFacts song = listen(file, true);
        int onSaw = 0;
        for (const auto& [part, fact] : song) onSaw += fact.wave == Wave::Saw && part.second->wave != Wave::Saw;
        if (onSaw != (owner ? 0 : 1)) return false;
        Arranger a;
        a.know(song);
        size_t next = 0;
        std::array<bool, 3> used{};
        for (int t = 0; t < static_cast<int>(file.duration * Arranger::TICK_RATE); t++) {
            for (; next < file.events.size() && file.events[next].seconds * Arranger::TICK_RATE < t + 0.5; next++)
                a.midiMessage(file.events[next].status, file.events[next].d1, file.events[next].d2);
            a.tick();
            for (const Note& n : a.playing()) {
                if (n.voice < 0 || !n.sounding) continue;
                const Wave wave = n.voice == TRIANGLE ? Wave::Triangle : n.voice == SAW ? Wave::Saw : Wave::Pulse;
                if (!n.part || (n.part->wave != wave && !(n.layer && n.part->wave == Wave::Pulse && wave == Wave::Triangle))) return false;
                used[wave == Wave::Pulse ? 0 : wave == Wave::Saw ? 1 : 2] = true;
            }
        }
        if (!used[0] || !used[1] || !used[2]) return false;
    }
    return true;
}

// Dlugi bas fortepianu, bez instrumentu basowego, gra do konca, choc nad nim biegnie ciche, szybkie tlo na wielu kanalach.
static bool longBassIsWhole() {
    std::vector<TestNote> notes;
    for (int bar = 0; bar < 8; bar++) {
        const int at = bar * 2880;
        notes.push_back({0, 40 + bar % 3, 100, at, 2800});
        for (int i = 0; i < 12; i++)
            for (int ch = 1; ch < 6; ch++) notes.push_back({ch, 60 + 4 * ch + (i + ch) % 5, 100, at + 60 + i * 230 + 20 * ch, 220});
    }
    const auto played = play(notes, std::array<uint8_t, 6>{0, 11, 11, 103, 98, 14}, true, std::array<uint8_t, 6>{100, 60, 60, 60, 60, 60});
    return count(played, [](const Played& n) { return n.channel == 0 && n.seconds > 2.8; }) == 8;
}

// Velocity pojedynczej nuty nie decyduje, kto gra. Pedalowy hi-hat zostaje caly, gdy tuz obok trafia ride, w kazdej kolejnosci.
static bool velocityDoesNotRoute() {
    const auto voicesFor = [](bool uneven) {
        std::vector<TestNote> notes;
        for (int i = 0; i < 64; i++)
            for (int part = 0; part < 7; part++)
                if (i % (part % 3 + 1) == 0) notes.push_back({part, 50 + 5 * part + i * 5 % 7, uneven ? 40 + (i * 37 + part * 53) % 88 : 100, i * 240 + 30 * part, 200 * (part % 3 + 1)});
        std::vector<std::array<int, 3>> v;
        for (const Played& n : play(notes, std::array<uint8_t, 7>{73, 48, 0, 81, 33, 80, 24})) v.push_back({static_cast<int>(std::lround(n.start * 240.0)), n.key, n.voice});
        std::ranges::sort(v);
        return v;
    };
    if (voicesFor(false) != voicesFor(true)) return false;
    for (const uint8_t ride : {uint8_t{30}, uint8_t{127}})
        for (const bool hatFirst : {false, true}) {
            Arranger a;
            a.midiMessage(0x99, hatFirst ? 44 : 51, hatFirst ? 100 : ride), a.tick(), a.tick();
            a.midiMessage(0x99, hatFirst ? 51 : 44, hatFirst ? ride : 100), a.tick();
            if (!a.noise() || a.noise()->key != 44) return false;
        }
    return true;
}

// Nuty linii na pile zachodza na siebie, a kazda nastepna jest cichsza: zadna nie moze przepasc, gdy poprzednia jeszcze trwa.
static bool legatoKeepsEveryNote() {
    std::vector<uint8_t> track{0, 0xC0, 87};
    constexpr std::array<uint8_t, 8> KEYS{65, 63, 62, 60, 58, 55, 56, 58};
    for (uint8_t i = 0; i < KEYS.size(); i++) {
        track.insert(track.end(), {static_cast<uint8_t>(i ? 40 : 0), 0x90, KEYS[i], static_cast<uint8_t>(110 - 5 * i)});
        if (i) track.insert(track.end(), {8, 0x80, KEYS[i - 1U], 0});
    }
    track.insert(track.end(), {40, 0x80, KEYS.back(), 0});
    const MidiFile file = fileOf(track);
    SongFacts song = listen(file, true);
    for (auto& [_, fact] : song) fact.wave = Wave::Saw;
    Arranger a;
    a.know(song);
    size_t next = 0;
    std::set<int> played;
    for (int t = 0; t < static_cast<int>(file.duration * Arranger::TICK_RATE); t++) {
        for (; next < file.events.size() && file.events[next].seconds * Arranger::TICK_RATE < t + 0.5; next++)
            a.midiMessage(file.events[next].status, file.events[next].d1, file.events[next].d2);
        a.tick();
        for (const Note& n : a.playing())
            if (n.voice == SAW && n.sounding) played.insert(n.id);
    }
    return played.size() == KEYS.size();
}

// Z pliku wiadomo, kto prowadzi, kto jest basem i jakie szerokosci odroznia partie, ale glosnosc zostaje taka, jak zapisano. Ozdobnik wysoko nad melodia nia nie jest,
// a instrument basowy, ktory gra wysoko, nie wchodzi na trojkat.
static bool fileOnlyChoosesNotes() {
    std::vector<uint8_t> track{0, 0xC0, 73, 0, 0xC1, 80, 0, 0xC2, 87};
    for (int beat = 0; beat < 16; beat++) {
        const auto key = static_cast<uint8_t>(74 + beat * 5 % 7);
        track.insert(track.end(), {0, 0x90, key, 80, 0, 0x91, 98, 80, 0, 0x92, 70, 80, 96, 0x80, key, 0, 0, 0x81, 98, 0, 0, 0x82, 70, 0});
    }
    const SongFacts song = listen(fileOf(track), true);
    if (song.size() != 3) return false;
    std::array<float, 3> leads{};
    std::array<int, 3> widths{};
    for (const auto& [key, part] : song) {
        leads[static_cast<size_t>(key.first)] = part.leads;
        widths[static_cast<size_t>(key.first)] = part.width;
        if (part.bass) return false;
    }
    if (leads[0] < 0.9f || leads[1] > 0.1f) return false;
    if (widths[0] != NARROW || widths[2] == widths[0]) return false; // melodia odroznia sie od tego, co gra tuz pod nia
    std::array<std::array<float, 2>, 2> level{};
    for (const int known : {0, 1}) {
        Arranger a;
        if (known) a.song = song;
        a.midiMessage(0xC0, 73, 0), a.midiMessage(0xC1, 80, 0), a.midiMessage(0xC2, 87, 0);
        a.midiMessage(0x90, 74, 80), a.midiMessage(0x91, 98, 50), a.midiMessage(0x92, 70, 80);
        for (int i = 0; i < 60; i++) a.tick();
        for (const Voice& v : a.voices)
            if (v.channel >= 0 && v.channel < 2)
                level[static_cast<size_t>(known)][static_cast<size_t>(v.channel)] = v.amplitude <= 0.0f ? 0.0f : loudness::decibels(v.amplitude) + loudness::at(loudness::curveOf(Wave::Pulse, v.duty), v.pitch);
        if (known && a.voices[TRIANGLE].amplitude > 0.0f) return false;
    }
    for (size_t i = 0; i < 2; i++) // fony: inna szerokosc pulse ma inna korekte, ale brzmi rownie glosno
        if (level[0][i] <= 0.0f || std::abs(level[0][i] - level[1][i]) > 0.1f) return false;
    return true;
}

int main() {
    int failures = 0;
    if (fileOf({0, 0x90, 60, 90, 96, 0x80, 60, 0}, true).events.size() != 2) {
        std::puts("plik .rmi sie nie wczytuje");
        failures++;
    }
    if (!partKeepsWidth()) {
        std::puts("partia zmienia szerokosc pulse");
        failures++;
    }
    if (!partsKeepOneWave()) {
        std::puts("partia zmienia fale albo wolna pila nie trafia do tej, ktorej nuty przepadaja");
        failures++;
    }
    if (!longBassIsWhole()) {
        std::puts("ciche tlo ucina dlugi bas");
        failures++;
    }
    if (!velocityDoesNotRoute()) {
        std::puts("velocity zmienia rozdzial nut albo ride ucina hi-hat");
        failures++;
    }
    if (!legatoKeepsEveryNote()) {
        std::puts("nuta na pile przepada, gdy poprzednia jeszcze trwa");
        failures++;
    }
    if (!fileOnlyChoosesNotes()) {
        std::puts("plik zmienia glosnosc albo zle rozpoznaje partie");
        failures++;
    }
    if (!topNoteIsMelody()) {
        std::printf("melodia nie jest najwyzsza nuta akordu\n");
        failures++;
    }
    if (!bassKeepsItsWave()) {
        std::puts("bas miesza trojkat z pulse");
        failures++;
    }
    if (!onlyTheStateCounts()) {
        std::puts("rozdzial nut zalezy od czegos wiecej niz to, co teraz brzmi");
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
    if (!melodyOutlastsItsAccompaniment()) {
        std::printf("akompaniament przerywa melodie\n");
        failures++;
    }
    if (!melodyIsWhole()) {
        std::printf("ktos przerywa melodie\n");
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
    if (!playsMegaVoice()) {
        std::printf("bank 8 Yamahy gra zle instrumenty, szumy albo sile\n");
        failures++;
    }
    if (!playsMt32()) {
        std::printf("MT-32 gra zle instrumenty albo wlacza sie w utworze GM\n");
        failures++;
    }
    if (!knowsBanks() || !recognisesMt32Song()) {
        std::printf("zle rozpoznany bank 127, odmiana efektu albo utwor na MT-32\n");
        failures++;
    }
    if (!knowsYamahaKits()) {
        std::printf("zestaw perkusyjny Yamahy z banku 126 gra zle klawisze\n");
        failures++;
    }
    if (!lowRiffKeepsItsWave()) {
        std::printf("niski riff zmienia fale\n");
        failures++;
    }
    if (!sawKeepsItsLine()) {
        std::printf("niska pila przechodzi na trojkat\n");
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
            synth->midiMessage(static_cast<uint8_t>(0xB0 | ch), 72, 64); // CC72 potrafi wydluzyc wybrzmiewanie 256 razy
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
