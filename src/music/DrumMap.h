#pragma once
#include "../midi/MidiState.h"
#include "Samples.h"
#include "YamahaKits.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <utility>

namespace drums {
enum class Kit { Standard, Room, HipHop, Techno, Power, Electronic, Analog, Dance, Jazz, Brush, Orchestra };
inline constexpr size_t KITS = 11;
}

enum class Variation : uint8_t { None, Phone, Chimes }; // efekty spoza GM, ktore graja

// Uderzenie grane na kanale szumu albo DPCM.
// Dobor brzmien i ich kolejnosc waznosci pochodza z InstrumentBase.h konwertera; dopisane sa
// instrumenty, ktorych tam brakowalo, a ktore w kolekcji MIDI wystepuja czesto (konga, marakasy...).
struct DrumSound {
    const RawSound* sample = nullptr; // puste = kanal szumu
    float semitones = 0.0f;           // przestrojenie nagrania
    float trim = 0.0f;                // dB; druga warstwa uderzenia wzgledem pierwszej
    int noisePeriod = 0;             // indeks okresu szumu, 0 = najwyzszy
    bool shortMode = false;
    int decayFrames = 16;   // wybrzmienie w klatkach 60 Hz, kwadratowe: wiekszosc dzwieku jest w pierwszej polowie
    int riseFrames = 0;     // > 0: dzwiek trwa do puszczenia klawisza; tyle narasta, a potem dopiero wybrzmiewa
    int releaseFrames = 0;  // wybrzmienie po puszczeniu klawisza
    bool tone = false;      // efekt o okreslonej wysokosci (tonePitch): gra na wolnym pulse zamiast na szumie
    int peakVolume = 15;
    float weight = 0.5f; // istotnosc rytmiczna 0..1
    Variation variation = Variation::None; // odmiana telefonu (program 124)
    int program = -1;    // >= 0: efekt GM, takze wziety przez zestaw perkusyjny
    drums::Kit kit = drums::Kit::Standard;
    int key = 60;        // klawisz wedlug GS: po nim i po zestawie znajduje sie korekte glosnosci
    int setupKey = 0;    // klawisz, ktory naprawde zagrano

    bool usesSample() const { return sample != nullptr; }
    bool held() const { return riseFrames > 0; }
    float envelope(int frame) const { // 0..1, kanal szumu
        if (frame < riseFrames) return static_cast<float>(frame) / static_cast<float>(riseFrames);
        const float left = decayFrames > 0 ? std::max(0.0f, 1.0f - static_cast<float>(frame - riseFrames) / static_cast<float>(decayFrames)) : 0.0f;
        return left * left;
    }
    float seconds() const {
        return usesSample() ? std::min(sample->seconds(semitones), 0.98f) : static_cast<float>(riseFrames + decayFrames) / 60.0f;
    }
};

namespace drums {

inline constexpr int FOREVER = 1 << 24;
inline DrumSound held(float period, int rise, int decay, int release, bool shortMode = false) {
    return {.noisePeriod = std::clamp(static_cast<int>(std::lround(period)), 2, 15), .shortMode = shortMode, .decayFrames = decay, .riseFrames = rise, .releaseFrames = release};
}
inline DrumSound noise(int note, int frames, float weight, bool shortMode = false, int peak = 15) {
    return {.noisePeriod = 15 - note, .shortMode = shortMode, .decayFrames = frames, .peakVolume = peak, .weight = weight};
}
inline DrumSound dpcm(const RawSound& sample, float semitones, float weight) {
    return {.sample = &sample, .semitones = semitones, .weight = weight};
}

// Programy zestawow wedlug GS (Sound Canvas VA) i XG.
inline Kit kitOf(int program, bool xg) {
    if (xg && program >= 80 && program <= 89) { // zestawy Live! z instrumentow Yamahy; 83..85 to 80..82 z perkusjonaliami
        static constexpr std::array LIVE{Kit::Standard, Kit::HipHop, Kit::Brush, Kit::Standard, Kit::HipHop, Kit::Brush, Kit::Room, Kit::Power, Kit::Power, Kit::Jazz};
        return LIVE[static_cast<size_t>(program - 80)];
    }
    switch (program) {
    case 8: return Kit::Room;
    case 9: return Kit::HipHop;
    case 10:
    case 11: return Kit::Techno;
    case 16: return Kit::Power;
    case 24: return Kit::Electronic;
    case 25: return Kit::Analog;
    case 26: return xg ? Kit::Analog : Kit::Techno;
    case 27: return xg ? Kit::Techno : Kit::Analog; // Dance Kit, CR-78
    case 28: return xg ? Kit::HipHop : Kit::Analog; // Hip Hop Kit, TR-606
    case 29: return xg ? Kit::Techno : Kit::Dance;  // Jungle Kit, TR-707
    case 30: return Kit::Dance;                     // TR-909
    case 32: return Kit::Jazz;
    case 40: return Kit::Brush;
    case 48: return Kit::Orchestra;
    default: return program % 8 && program < 56 ? kitOf(program / 8 * 8, xg) : Kit::Standard; // jak w GS: nieznana odmiana to najblizszy nizszy zestaw
    }
}

// Czym roznia sie zestawy. Ocena AI wybiera tylko grupe prawie rownie dobrych dzwiekow (chce, zeby kazdy zestaw gral tym samym);
// z grupy kazdy zestaw ma swoj wlasny, podobny do oryginalu i slyszalnie inny niz w pozostalych.
struct KitSounds {
    const RawSound &kick, &snare, &tom; // klawisze 36, 38 (ton pod szumem) i 47
    int snareNote, snareFrames;         // szum werbla
    bool machine;                       // automat perkusyjny: ciemniejszy hi-hat, klaskanie i cowbell z TR-808
};
inline const KitSounds& soundsOf(Kit kit) {
    using namespace samples;
    static constexpr std::array<KitSounds, KITS> SOUNDS = {{
        {KICK, SNARE, TOM, 8, 16, false},                              // Standard
        {KICK_ROOM, SNARE_ROOM, TOM_ROOM, 7, 16, false},               // Room
        {KICK_HIPHOP, SNARE_HIPHOP, TOM_HIPHOP, 7, 12, false},         // HipHop
        {KICK_TECHNO, SNARE_TECHNO, TOM_606, 9, 12, true},             // Techno
        {KICK_POWER, SNARE_POWER, TOM_POWER, 8, 20, false},            // Power
        {KICK_ELECTRONIC, SNARE_ELECTRONIC, TOM_ELECTRONIC, 7, 20, true}, // Electronic
        {KICK_808, SNARE_808, TOM_808, 8, 12, true},                   // Analog
        {KICK_DANCE, SNARE_DANCE, TOM_DANCE, 9, 16, true},             // Dance
        {KICK_JAZZ, SNARE_JAZZ, TOM_JAZZ, 8, 12, false},               // Jazz
        {KICK_JAZZ, SNARE, TOM_JAZZ, 10, 16, false},                   // Brush
        {KICK_ORCHESTRA, SNARE, TOM_POWER, 10, 6, false},              // Orchestra
    }};
    return SOUNDS[static_cast<size_t>(kit)];
}

// Nagranie o okreslonej wysokosci: brzmi w tonacji klawisza, z dokladnoscia do oktawy.
inline DrumSound pitched(const RawSound& sample, int recordedKey, int lowest, int highest, int key, float weight) {
    while (key > highest) key -= 12;
    while (key < lowest) key += 12;
    return dpcm(sample, static_cast<float>(key - recordedKey), weight);
}
inline DrumSound single(const RawSound& sample, int key, float weight) {
    return dpcm(sample, std::clamp(static_cast<float>(key - 60) * 0.5f, -24.0f, 12.0f), weight);
}

inline std::optional<DrumSound> fromProgram(int program, int key);
inline std::optional<DrumSound> fromKey(Kit kit, int key);

// Klawisze 13..34 znacza w XG co innego niz w GS: tu odpowiedniki z GS, a 25..28 w zestawie Brush. Sprawdzone w Yamaha S-YXG2006LE.
inline int keyFromXg(int key) {
    static constexpr std::array<int8_t, 22> KEYS = {86, 87, 27, 28, 29, 30, 39, 33, 33, 34, 31, 31, 38, 40, 39, 40, 38, 85, 38, 31, 36, 40};
    return key >= 13 && key <= 34 ? KEYS[static_cast<size_t>(key - 13)] : key;
}
// Zestaw efektow GS (program 57): te same dzwieki, co w programach od 120.
inline std::optional<DrumSound> fromVariation(Variation variation, int key);
inline std::optional<DrumSound> fromEffects(int key) {
    switch (key) {
    case 58: return fromProgram(126, 60); // oklaski
    case 70: return fromProgram(125, 60); // helikopter
    case 72: return fromProgram(127, 60); // strzal
    case 78: return fromProgram(123, 60); // ptaki
    case 62: return fromVariation(Variation::Chimes, 60);
    case 82: return fromProgram(122, 60); // morze
    default: return {};
    }
}

inline std::optional<DrumSound> fromKit(const MidiChannel& c, int key) {
    if (c.program == 56 && !c.xg) return fromEffects(key);
    if (c.xg && c.bankMsb == 126 && c.program == 1 && (key == 41 || key == 42)) return fromVariation(key == 41 ? Variation::Chimes : Variation::Phone, 60);
    if (c.program == 57 || c.program == 56 || (c.xg && c.bankMsb == 126 && c.program < 2)) return {}; // zestawy efektow
    if (const auto* own = c.xg ? yamaha::percussionKit(c.bankMsb, c.program) : nullptr) {
        const int same = key >= 13 && key <= 91 ? own->keys[static_cast<size_t>(key - 13)] : 0;
        key = same ? same : keyFromXg(key);
        // Bebny orientalne: dum i tak maja wlasne nagrania (klawisz 0: bez korekty z tablicy), latynoskie to zwykle konga i bongosy.
        const auto hand = [](const RawSound& sample, float semitones) {
            DrumSound s = dpcm(sample, semitones, 0.135f);
            s.key = 0, s.trim = -10.0f;
            return s;
        };
        switch (c.program == 40 || c.program == 43 ? 0 : key) {
        case 60: return hand(samples::TAK, 0.0f);
        case 61: return hand(samples::TAK, -3.0f);
        case 62: return hand(samples::TAK, -6.0f);
        case 64: return hand(samples::DUM, 0.0f);
        case 86: return hand(samples::DUM, -4.0f);
        case 87: return hand(samples::DUM, -8.0f);
        }
        auto sound = fromKey(Kit::Standard, key);
        if (sound) sound->key = key;
        return sound;
    }
    Kit kit = kitOf(c.program, c.xg);
    const bool dance = c.program >= 24 && c.program <= 30;
    if (dance && key == (c.xg ? 28 : 52) && (c.xg || c.program != 25)) return fromProgram(119, 60); // talerz od tylu
    if (c.xg && key >= 25 && key <= 28) kit = Kit::Brush;
    if (c.xg) key = keyFromXg(key);
    if (kit == Kit::Orchestra && !c.xg) {
        if (key >= 27 && key <= 30) { // hi-hat i ride; ich zwykle klawisze zajmuja kotly
            auto sound = fromKey(Kit::Standard, std::array{42, 44, 46, 51}[static_cast<size_t>(key - 27)]);
            sound->kit = kit, sound->key = key;
            return sound;
        }
        if (key == 88) return fromProgram(126, 60);
    }
    if (c.xg && kit == Kit::Orchestra && key >= 41) kit = Kit::Standard; // Symphony Kit XG ma zwykle tomy
    auto sound = fromKey(kit, key);
    if (sound) sound->kit = kit, sound->key = key;
    return sound;
}

// Uderzenie w zestawie, klawisz wedlug GS.
// Szum gra to, co ma byc jasne: hi-hat, marakasy, tamburyn. Reszta idzie na DPCM, ktory miksuje dowolnie wiele uderzen, wiec
// nic ich nie zaglusza i one tez nie zabieraja szumu hi-hatowi. Werbel gra na obu, zobacz bodyOf.
inline std::optional<DrumSound> fromKey(Kit kit, int key) {
    using namespace samples;
    const KitSounds& k = soundsOf(kit);
    if (kit == Kit::Brush) { // miotelki: krotkie szurniecie, plasniecie, dlugie pociagniecie
        if (key == 38) return noise(11, 8, 0.7f);
        if (key == 39) return noise(k.snareNote, k.snareFrames, 0.8f);
        if (key == 40) return noise(11, 12, 0.6f);
    }
    if (kit == Kit::Orchestra) {
        if (key >= 41 && key <= 53) return pitched(TIMPANI, 41, 33, 57, key, 0.51f);
        if (key == 39) key = 85;
        if (key == 59) key = 57;
    }
    const int hat = k.machine ? 11 : 12;
    const auto tom = [&](float semitones) { return dpcm(k.tom, semitones, 0.45f); };
    switch (key) {
    case 27: return noise(11, 8, 0.25f, true, 10);
    case 28: return noise(11, 5, 0.35f);
    case 29:
    case 30: return noise(9, 6, 0.25f);
    case 31: return dpcm(STICK, 0.0f, 0.105f);
    case 32:
    case 33: return noise(12, 5, 0.25f, true, 10);
    case 34: return noise(14, 15, 0.25f, true, 14);
    case 35: return dpcm(k.kick, -2.0f, 1.0f);
    case 36: return dpcm(k.kick, 0.0f, 1.0f);
    case 37: return dpcm(kit == Kit::HipHop || kit == Kit::Analog ? SIDE_STICK_808 : SIDE_STICK, 0.0f, 0.135f);
    case 38: return noise(k.snareNote, k.snareFrames, 0.95f);
    case 40: return noise(k.snareNote, k.snareFrames * 3 / 4, 0.95f);
    case 39: return k.machine ? dpcm(CLAP_808, 0.0f, 0.8f) : noise(9, 14, 0.8f);
    case 41: return tom(-7.0f);
    case 43: return tom(-5.0f);
    case 45: return tom(-3.0f);
    case 47: return tom(0.0f);
    case 48: return tom(2.0f);
    case 50: return tom(5.0f);
    case 42:
    case 44: return noise(hat, 8, 0.5f); // wazniejszy niz ride, ktory czesto trafia tuz obok
    // Talerze sa celowo krotsze niz w Sound Canvas VA: dluzsze zagluszaja reszte perkusji, a GroovaScore wyraznie ich nie lubi.
    case 46: return noise(hat, 16, 0.55f);
    case 49: return noise(11, 24, 1.0f);
    case 52: return noise(9, 32, 0.95f);
    case 57: return noise(10, 24, 1.0f);
    case 55: return noise(10, 16, 0.85f);
    case 51:
    case 53:
    case 59: return noise(13, 14, 0.45f);
    case 54: return noise(14, 6, 0.3f);
    case 56: return dpcm(k.machine ? COWBELL_808 : COWBELL, 0.0f, 0.135f);
    case 58: return noise(12, 24, 0.25f, true, 10);
    case 60: return dpcm(BONGO, 0.0f, 0.135f);
    case 61: return dpcm(BONGO, -3.0f, 0.135f);
    case 62: return dpcm(CONGA, 3.0f, 0.12f);
    case 63: return dpcm(CONGA, 0.0f, 0.135f);
    case 64: return dpcm(CONGA, -5.0f, 0.135f);
    case 65: return dpcm(TIMBALE, 0.0f, 0.18f);
    case 66: return dpcm(TIMBALE, -5.0f, 0.18f);
    case 67: return noise(12, 8, 0.35f, true);
    case 68: return noise(11, 8, 0.35f, true);
    case 69:
    case 70:
    case 82: return noise(12, 6, 0.25f);
    case 71: return noise(14, 8, 0.3f, true, 10); // gwizdek: krotki LFSR daje tu ton 2,4 kHz
    case 72: return noise(14, 33, 0.3f, true, 14);
    case 73: return noise(11, 5, 0.1f, true, 10); // guiro: na DPCM ginelo w jego szumie
    case 74: return noise(11, 25, 0.1f, true, 10);
    case 75: return dpcm(CLAVES, 0.0f, 0.105f);
    case 76: return dpcm(WOOD_BLOCK, 0.0f, 0.12f);
    case 77: return dpcm(WOOD_BLOCK, -5.0f, 0.12f);
    case 78: return noise(12, 8, 0.25f, true, 10); // cuica, 600 Hz
    case 79: return noise(12, 18, 0.25f, true, 10);
    case 80: return noise(15, 8, 0.25f, true);
    case 81: return noise(15, 24, 0.3f, true);
    case 83: return noise(14, 12, 0.25f, true);
    case 84: return noise(15, 24, 0.2f, true);
    case 85: return noise(14, 3, 0.09f); // kastaniety, za ciche na DPCM
    case 86: return dpcm(TOM_POWER, -4.0f, 0.15f);
    case 87: return dpcm(TOM_POWER, -9.0f, 0.15f);
    default: return {};
    }
}

// Przestrojenie jednego bebna (NRPN 18h, w XG takze SysEx). Szum ma 16 okresow, wiec bierze najblizszy.
inline void tune(DrumSound& sound, float semitones) {
    if (sound.usesSample()) {
        sound.semitones += semitones;
        return;
    }
    static constexpr std::array PERIODS{4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068};
    const float wanted = std::log2(static_cast<float>(PERIODS[static_cast<size_t>(sound.noisePeriod)])) - semitones / 12.0f;
    const auto far = [&](int period) { return std::abs(std::log2(static_cast<float>(period)) - wanted); };
    sound.noisePeriod = static_cast<int>(std::ranges::min_element(PERIODS, {}, far) - PERIODS.begin());
}

// Druga warstwa werbla, na DPCM: sam szum nie ma tonu bebna. W miotelkach ma ja tylko plasniecie (39), w orkiestrze zaden werbel.
inline std::optional<DrumSound> bodyOf(const MidiChannel& c, const DrumSound& main) {
    const bool brush = main.kit == Kit::Brush;
    if (main.program >= 0 || main.usesSample() || main.kit == Kit::Orchestra || !(brush ? main.key == 39 : main.key == 38 || main.key == 40)) return {};
    DrumSound body = dpcm(soundsOf(main.kit).snare, 0.0f, 0.4f);
    body.trim = -2.0f, body.kit = main.kit, body.key = main.key, body.setupKey = main.setupKey;
    tune(body, c.drumSemitones(main.setupKey));
    return body;
}

// Swiergot ptakow (program 123) wedlug nagrania z Sound Canvas VA: gwizd, seria coraz nizszych cwierkniec i wysoki ton.
// Dzwonek telefonu (124) to dwa tony naraz, tu grane na przemian co klatke. Wysokosc MIDI w `t` sekundzie; brak = przerwa.
inline std::optional<float> tonePitch(const DrumSound& sound, float t) {
    const int program = sound.program, key = sound.key;
    if (sound.variation == Variation::Phone) return 0.3f * static_cast<float>(key - 60) + (static_cast<int>(t * 30.0f) % 2 ? 81.5f : 78.0f);
    if (sound.variation == Variation::Chimes) {
        static constexpr std::array BELLS{107, 110, 103, 108, 101, 105, 112, 103, 106, 100};
        return 0.3f * static_cast<float>(key - 60) + static_cast<float>(BELLS[static_cast<size_t>(t / 0.08f) % BELLS.size()]);
    }
    if (program == 124) return 89.0f + 0.2f * static_cast<float>(key - 60) + (static_cast<int>(t * 60.0f) % 2 ? 26.7f : 0.0f);
    const float higher = 0.3f * static_cast<float>(key - 60), whistle = 101.7f + higher; // klawisz przestraja o 0,3 poltonu
    t = std::fmod(t * std::exp2(higher / 12.0f), 1.5f);
    if (t < 0.18f) return whistle;
    if (t >= 0.2f && t < 1.16f) {
        const float chirp = std::floor((t - 0.2f) / 0.08f), within = (t - 0.2f) / 0.08f - chirp;
        if (within < 0.6f) return whistle - 1.5f - 0.6f * chirp - 6.0f * within;
    }
    if (t >= 1.2f && t < 1.36f) return whistle + 10.7f;
    return {};
}

// Programy melodyczne, ktore na NES brzmia jak perkusja.
inline std::optional<DrumSound> programSound(int program, int key) {
    using namespace samples;
    switch (program) {
    case 47: return pitched(TIMPANI, 41, 33, 57, key, 0.51f);
    case 55: return pitched(ORCHESTRA_HIT, 65, 60, 72, key, 0.95f); // nagranie to krotszy Bam Hit z Sound Canvas VA
    case 113: return noise(12, 8, 0.35f, true);
    case 115: return single(WOOD, key, 0.12f);
    case 116: return single(TAIKO, key, 0.51f);
    case 117: return single(TOM_POWER, key, 0.42f);
    case 118: return single(TOM_SYNTH, key, 0.42f);
    // Efekty trwajace, zmierzone w Sound Canvas VA: narastanie, wybrzmienie, puszczenie. Wyzszy klawisz jest zwykle jasniejszy.
    case 119: return held(9.0f - static_cast<float>(key - 36) / 10.0f, 81, 0, 0);                                 // talerz od tylu
    // Zgrzyt strun (120) i oddech (121) sa w Sound Canvas VA cichsze niz najnizszy stopien glosnosci NES, wiec milcza.
    case 122: return held(11.0f, 130, 225, 25);                                                                   // morze: jedna fala
    case 123: { // ptaki
        DrumSound s = held(2.0f, 1, 260, 10);
        s.tone = true;
        return s;
    }
    case 124: { // telefon
        DrumSound s = held(2.0f, 1, FOREVER, 0);
        s.tone = true;
        return s;
    }
    case 125: return held(14.0f, 130, FOREVER, 20);                                                               // helikopter
    case 126: return held(9.0f, 100, FOREVER, 20);                                                                // oklaski
    case 127: // strzal: nizszy klawisz to dluzszy i ciemniejszy huk
        return held(10.3f - static_cast<float>(key - 60) / 7.5f, 1, static_cast<int>(85.0f * std::exp2(static_cast<float>(60 - key) / 28.0f)), 6);
    default: return {};
    }
}

inline std::optional<DrumSound> fromProgram(int program, int key) {
    auto sound = programSound(program, key);
    if (sound) sound->program = program, sound->key = key;
    return sound;
}

// Efekty GM (od 119) maja w bankach GS odmiany, a XG trzyma te same efekty w banku 64. Z nich graja tylko dzwonki wietrzne i drugi
// telefon: deszcz, silnik, smiech czy wybuch na szumie i pulse sa w utworze wedlug oceny AI gorsze niz cisza.
inline bool isEffect(const MidiChannel& c) { return c.bankMsb == 0 || c.bankMsb == 121 || (c.program == 119 && c.bankMsb < 64); }
inline bool isXgEffect(const MidiChannel& c) { return c.xg && c.bankMsb == 64; }
inline std::optional<DrumSound> fromVariation(Variation variation, int key) {
    if (variation == Variation::None) return {};
    DrumSound s = held(2.0f, 1, FOREVER, variation == Variation::Chimes ? 40 : 3);
    s.tone = true, s.variation = variation, s.program = 124, s.key = key;
    return s;
}
inline Variation variationOf(const MidiChannel& c) {
    if (isXgEffect(c)) return c.program == 69 ? Variation::Chimes : c.program == 70 ? Variation::Phone : Variation::None;
    return c.xg || c.program != 124 ? Variation::None : c.bankMsb == 5 ? Variation::Chimes : c.bankMsb == 1 ? Variation::Phone : Variation::None;
}

// Dzwiek szumu, DPCM albo efekt, ktory kanal zagra zamiast zwyklej nuty.
inline std::optional<DrumSound> soundOf(const MidiChannel& c, int key) {
    if (c.drums) {
        auto sound = fromKit(c, key);
        if (!sound) return {};
        sound->setupKey = key;
        if (const float semitones = c.drumSemitones(key); semitones != 0.0f) tune(*sound, semitones);
        return c.drumLevel[static_cast<size_t>(key)] == 0 ? std::nullopt : sound; // wyciszony takze na DPCM
    }
    if (const Variation v = variationOf(c); v != Variation::None) return fromVariation(v, key);
    return isXgEffect(c) || (c.program >= 119 && !isEffect(c)) ? std::nullopt : fromProgram(c.program, key);
}
// Fabryczna glosnosc bebnow w Sound Canvas VA (NRPN 1Ah, zestaw Standard, klawisze 27..87). W XG kazdy ma 127.
inline int factoryLevel(int key) {
    static constexpr std::array<uint8_t, 61> LEVELS = {
        79, 107, 87, 91, 115, 127, 103, 103, 127, 127, 127, 99, 117, 127, 116, 105, 116, 85, 116, 115, 116, 116, 127, 116, 112, 111, 99, 119, 90, 116, 111,
        105, 105, 100, 94, 93, 84, 114, 127, 127, 91, 91, 90, 107, 79, 83, 107, 111, 110, 107, 107, 83, 87, 95, 95, 120, 119, 123, 123, 127, 127};
    return key >= 27 && key <= 87 ? LEVELS[static_cast<size_t>(key - 27)] : 127;
}
inline bool isHat(int key) { return key == 42 || key == 44 || key == 46; }
inline bool sameHat(int a, int b) { return isHat(a) && isHat(b); } // otwarty hi-hat zamyka sie pod kazdym innym
// O ile dB glosniej niz w Sound Canvas VA, w proporcji do melodii. Wybrane ocena AI na 1100 utworach; o reszcie dzwiekow i o zestawach
// z osobna modele milcza albo sie spieraja. Hi-hat bez tego gra na stopniach 1-5 z 15 i ginie w utworze.
inline float louder(const DrumSound& s) {
    if (s.variation != Variation::None) return s.variation == Variation::Chimes ? -4.0f : -7.0f; // cichsze od pierwszego telefonu
    switch (s.program) { // orchestra hit, kotly i te bebny byly na sluch za ciche; w fonach brakowalo im 3-5
    case 55: return 4.0f;
    case 47: return 2.0f;
    case 116: case 118: return -5.0f; // taiko i tom syntetyczny
    default: if (s.program >= 0) return 0.0f;
    }
    switch (s.key) {
    case 42: case 44: return 13.0f;                          // zamkniety hi-hat
    case 46: return 10.0f;                                   // otwarty
    case 35: case 36: case 38: case 40: case 51: case 53: case 59: return 5.0f; // stopy, werble i ride
    case 56: return -2.0f;                                   // cowbell
    default: return 2.0f;
    }
}

} // namespace drums
