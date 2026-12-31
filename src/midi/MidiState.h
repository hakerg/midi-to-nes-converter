#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include "Mt32.h"
#include "YamahaArticulation.h"

// Stan sterownikow jednego kanalu MIDI (GM/GS/XG w zakresie, ktory wplywa na NES).
struct MidiChannel {
    uint8_t program = 0;  // wedlug GM
    uint8_t selected = 0; // tak, jak wybral utwor
    uint8_t bankMsb = 0, bankLsb = 0;
    int megaVoice = -1; // program MegaVoice Yamahy; -1 = zwykly instrument
    uint8_t volume = 100;
    uint8_t expression = 127;
    uint8_t modulation = 0;
    uint8_t rpnMsb = 127, rpnLsb = 127, nrpnMsb = 127, nrpnLsb = 127;
    uint8_t attackTime = 64, releaseTime = 64; // CC73, CC72
    std::array<int8_t, 128> drumLevel = noDrumLevels(); // glosnosc jednego bebna; -1 = fabryczna
    std::array<int8_t, 128> drumPitch{}; // przestrojenie jednego bebna, zobacz drumSemitones
    bool sustain = false;
    bool drums = false;
    bool xg = false;     // system XG: inne klawisze perkusji i banki
    bool portamento = false;
    uint8_t portamentoTime = 0;
    int lastKey = -1;    // ostatnio zagrany klawisz: stad sunie nastepna nuta
    int glideFrom = -1;  // CC84: poczatek suwania tylko dla nastepnej nuty
    int bend = 0; // -8192..8191
    float bendRange = 2.0f;
    float fineTune = 0.0f;
    float coarseTune = 0.0f;

    static constexpr std::array<int8_t, 128> noDrumLevels() { std::array<int8_t, 128> a{}; a.fill(-1); return a; }

    // Ile razy dluzej narasta i zanika: w Sound Canvas VA (zmierzone) co 16 wartosci 4 razy, narastanie najwyzej okolo 2 s.
    static float timeScale(uint8_t value) { return std::exp2(static_cast<float>(value - 64) / 8.0f); }
    float attackMs(float ms) const { return attackTime == 64 ? ms : std::min(std::max(ms, 2000.0f), std::max(ms, 15.0f) * timeScale(attackTime)); }
    float releaseRate(float rate) const { return rate / timeScale(releaseTime); }

    // Zmierzone: jednostka to w Sound Canvas VA 0,45 poltonu, a w S-YXG2006LE caly polton.
    float drumSemitones(int key) const { return static_cast<float>(drumPitch[static_cast<size_t>(key)]) * (xg ? 1.0f : 0.45f); }

    float pitchOffset() const { return static_cast<float>(bend) / 8192.0f * bendRange + fineTune + coarseTune; }

    // Portamento jak w Sound Canvas VA (zmierzone): stale tempo zalezne tylko od CC5, bez wzgledu na odstep.
    float glideRate() const { // poltony na sekunde
        static constexpr std::array RATES{4000.0f, 394.0f, 183.0f, 125.0f, 93.0f, 62.4f, 44.8f, 31.0f, 23.1f, 15.3f, 11.5f, 7.6f, 5.7f, 3.7f, 2.5f, 1.2f, 0.06f}; // co 8 wartosci CC5
        const size_t i = portamentoTime / 8u;
        return RATES[i] * std::pow(RATES[i + 1] / RATES[i], static_cast<float>(portamentoTime % 8) / 8.0f);
    }
    // O ile poltonow od celu zaczyna sie nuta `key`. Wolane raz na nute.
    float glideStart(int key) {
        const int from = glideFrom >= 0 ? glideFrom : portamento ? lastKey : -1;
        glideFrom = -1;
        lastKey = key;
        return from >= 0 ? static_cast<float>(from - key) : 0.0f;
    }

    void resetControllers() {
        portamento = false;
        glideFrom = -1;
        expression = 127;
        modulation = 0;
        rpnMsb = rpnLsb = 127;
        sustain = false;
        bend = 0;
    }
};

class MidiState {
public:
    static constexpr int CHANNELS = 16;
    enum class SysEx { Ignored, SystemReset, DrumPartChanged, MasterVolume };

    std::array<MidiChannel, CHANNELS> channels;
    float masterVolume = 1.0f;
    enum class System { Unknown, Gm, Gs, Xg, Mt32 } system = System::Unknown; // co utwor sam wybral
    bool songIsMt32 = false; // rozpoznane po calym pliku (SongFacts.h): plik nic nie wybral, wiec kazdy reset wyslal odtwarzacz

    MidiState() { reset(); }

    void reset() {
        channels = {};
        channels[9].drums = true;
        masterVolume = 1.0f;
        system = System::Unknown;
        if (songIsMt32) startMt32();
    }

    void startMt32() {
        system = System::Mt32;
        for (MidiChannel& c : channels) c.bendRange = mt32::BEND_RANGE;
        for (size_t i = 0; i < mt32::START_PROGRAMS.size(); i++) channels[i + 1].program = mt32::GM_PROGRAM[mt32::START_PROGRAMS[i]];
    }

    void setProgram(int ch, uint8_t program) {
        MidiChannel& c = channels[static_cast<size_t>(ch)];
        c.selected = program;
        if (c.bankMsb == 127 && isXgKit(program)) recogniseXg();
        // Bank 8 znaczy to tylko w XG: w GS sa w nim odmiany instrumentow GM.
        const auto yamahas = c.xg && c.bankMsb == 8 ? yamaha::gmProgram(program, c.bankLsb) : std::nullopt;
        c.megaVoice = yamahas && c.bankLsb < 32 ? program : -1;
        // W XG kanal perkusyjny wybiera sie bankiem, a bank zaczyna dzialac przy zmianie programu.
        if (c.xg)
            c.drums = c.bankMsb == 127 || c.bankMsb == 126 || (ch == 9 && c.bankMsb == 0);
        const bool mt32Sound = !c.drums && (system == System::Mt32 || c.bankMsb == 127); // w GS bank 127 to brzmienia MT-32
        c.program = mt32Sound ? mt32::GM_PROGRAM[program & 127] : yamahas.value_or(program);
    }

    void controlChange(int ch, uint8_t number, uint8_t value) {
        MidiChannel& c = channels[static_cast<size_t>(ch)];
        switch (number) {
        case 0: c.bankMsb = value; break;
        case 1: c.modulation = value; break;
        case 5: c.portamentoTime = value; break;
        case 6: dataEntry(c, value); break;
        case 7: c.volume = value; break;
        case 11: c.expression = value; break;
        case 32: c.bankLsb = value; break;
        case 38:
            if (c.rpnMsb == 0 && c.rpnLsb == 0)
                c.bendRange = static_cast<float>(static_cast<int>(c.bendRange)) + static_cast<float>(value) / 100.0f;
            break;
        case 64: c.sustain = value >= 64; break;
        case 65: c.portamento = value >= 64; break;
        case 84: c.glideFrom = value; break;
        case 72: c.releaseTime = value; break;
        case 73: c.attackTime = value; break;
        case 98: c.nrpnLsb = value, c.rpnMsb = c.rpnLsb = 127; break; // kolejne Data Entry dotyczy tego, co wybrano ostatnio
        case 99: c.nrpnMsb = value, c.rpnMsb = c.rpnLsb = 127; break;
        case 100: c.rpnLsb = value, c.nrpnMsb = c.nrpnLsb = 127; break;
        case 101: c.rpnMsb = value, c.nrpnMsb = c.nrpnLsb = 127; break;
        case 121: c.resetControllers(); break;
        default: break;
        }
    }

    SysEx sysEx(std::span<const uint8_t> d) {
        if (system == System::Unknown && mt32::isOwnData(d)) {
            reset();
            startMt32();
            return SysEx::SystemReset;
        }
        if (d.size() >= 6 && d[0] == 0xF0 && d[1] == 0x7E && d[3] == 0x09) // GM / GM2 / GM off
            return systemReset(System::Gm);
        if (d.size() >= 8 && d[1] == 0x7F && d[3] == 0x04 && d[4] == 0x01) {
            masterVolume = static_cast<float>(d[6]) / 127.0f;
            return SysEx::MasterVolume;
        }
        if (d.size() >= 9 && d[1] == 0x43 && (d[2] & 0xF0) == 0x10 && d[3] == 0x4C) { // XG: adres d[4..6], wartosc d[7]
            recogniseXg();
            if (d[4] == 0 && d[5] == 0 && (d[6] == 0x7E || d[6] == 0x7F))
                return systemReset(System::Xg);
            if (d[4] == 0 && d[5] == 0 && d[6] == 4) {
                masterVolume = static_cast<float>(d[7] & 127) / 127.0f;
                return SysEx::MasterVolume;
            }
            if (d[4] == 8 && d[5] < CHANNELS && d[6] == 7) { // PART MODE
                channels[d[5]].drums = d[7] != 0;
                channels[d[5]].bankMsb = d[7] != 0 ? 127 : 0;
                return SysEx::DrumPartChanged;
            }
            if ((d[4] & 0xF0) == 0x30 && (d[6] == 0 || d[6] == 2)) // DRUM SETUP: wysokosc, glosnosc
                for (MidiChannel& c : channels)
                    if (c.drums) (d[6] ? c.drumLevel : c.drumPitch)[d[5] & 127] = static_cast<int8_t>((d[7] & 127) - (d[6] ? 0 : 64));
        }
        if (d.size() >= 11 && d[1] == 0x41 && d[3] == 0x42 && d[4] == 0x12) {
            if ((d[5] == 0x40 || d[5] == 0x00) && d[6] == 0x00 && d[7] == 0x7F)
                return systemReset(System::Gs);
            if (d[5] == 0x40 && d[6] == 0x00 && d[7] == 0x04) {
                masterVolume = static_cast<float>(d[8] & 127) / 127.0f;
                return SysEx::MasterVolume;
            }
            if (d[5] == 0x40 && (d[6] & 0xF0) == 0x10 && d[7] == 0x15) { // USE FOR RHYTHM PART
                const int part = d[6] & 0x0F; // GS: blok 0 to kanal 10, 1..9 to 1..9, dalej 11..16
                const int ch = part == 0 ? 9 : part <= 9 ? part - 1 : part;
                channels[static_cast<size_t>(ch)].drums = d[8] != 0;
                return SysEx::DrumPartChanged;
            }
            if (d[5] == 0x41 && (d[6] & 0x0F) == 2) // DRUM SETUP: glosnosc
                for (MidiChannel& c : channels)
                    if (c.drums) c.drumLevel[d[7] & 127] = static_cast<int8_t>(d[8] & 127);
        }
        return SysEx::Ignored;
    }

private:
    // Wiele utworow na keyboardy Yamahy nie wysyla resetu XG albo wysyla po nim reset GM. Zdradza je kazde ustawienie XG i zestaw
    // perkusyjny z banku 127. Kanaly, ktore maja juz instrument, wybieraja go od nowa.
    void recogniseXg() {
        if (system != System::Unknown && system != System::Gm) return;
        system = System::Xg;
        for (MidiChannel& c : channels) c.xg = true;
        for (int ch = 0; ch < CHANNELS; ch++)
            if (const MidiChannel& c = channels[static_cast<size_t>(ch)]; c.bankMsb == 8) setProgram(ch, c.selected);
    }

    static bool isXgKit(int program) { return program == 0 || program == 8 || program == 16 || (program >= 24 && program <= 28) || program == 40 || program == 48; }

    SysEx systemReset(System chosen) {
        reset();
        if (songIsMt32) return SysEx::SystemReset;
        system = chosen;
        for (MidiChannel& c : channels) c.xg = chosen == System::Xg;
        return SysEx::SystemReset;
    }

    static void dataEntry(MidiChannel& c, uint8_t value) {
        if (c.nrpnMsb == 0x18) c.drumPitch[c.nrpnLsb & 127] = static_cast<int8_t>(value - 64);
        if (c.nrpnMsb == 0x1A) c.drumLevel[c.nrpnLsb & 127] = static_cast<int8_t>(value);
        if (c.nrpnMsb == 1 && c.nrpnLsb == 0x63) c.attackTime = value;
        if (c.nrpnMsb == 1 && c.nrpnLsb == 0x66) c.releaseTime = value;
        if (c.rpnMsb != 0)
            return;
        if (c.rpnLsb == 0)
            c.bendRange = value;
        else if (c.rpnLsb == 1)
            c.fineTune = static_cast<float>(value - 64) / 64.0f;
        else if (c.rpnLsb == 2)
            c.coarseTune = static_cast<float>(value - 64);
    }
};
