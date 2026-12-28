#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <span>

// Stan sterownikow jednego kanalu MIDI (GM/GS/XG w zakresie, ktory wplywa na NES).
struct MidiChannel {
    uint8_t program = 0;
    uint8_t bankMsb = 0;
    uint8_t volume = 100;
    uint8_t expression = 127;
    uint8_t modulation = 0;
    uint8_t rpnMsb = 127, rpnLsb = 127;
    bool sustain = false;
    bool drums = false;
    bool portamento = false;
    uint8_t portamentoTime = 0;
    int lastKey = -1;    // ostatnio zagrany klawisz: stad sunie nastepna nuta
    int glideFrom = -1;  // CC84: poczatek suwania tylko dla nastepnej nuty
    int bend = 0; // -8192..8191
    float bendRange = 2.0f;
    float fineTune = 0.0f;
    float coarseTune = 0.0f;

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

    MidiState() { reset(); }

    void reset() {
        channels = {};
        channels[9].drums = true;
        masterVolume = 1.0f;
        xg = false;
    }

    void setProgram(int ch, uint8_t program) {
        MidiChannel& c = channels[static_cast<size_t>(ch)];
        c.program = program;
        // W XG kanal perkusyjny wybiera sie bankiem, a bank zaczyna dzialac przy zmianie programu.
        if (xg)
            c.drums = c.bankMsb == 127 || c.bankMsb == 126 || (ch == 9 && c.bankMsb == 0);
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
        case 38:
            if (c.rpnMsb == 0 && c.rpnLsb == 0)
                c.bendRange = static_cast<float>(static_cast<int>(c.bendRange)) + static_cast<float>(value) / 100.0f;
            break;
        case 64: c.sustain = value >= 64; break;
        case 65: c.portamento = value >= 64; break;
        case 84: c.glideFrom = value; break;
        case 98:
        case 99: c.rpnMsb = c.rpnLsb = 127; break; // NRPN: kolejne Data Entry nie dotyczy RPN
        case 100: c.rpnLsb = value; break;
        case 101: c.rpnMsb = value; break;
        case 121: c.resetControllers(); break;
        default: break;
        }
    }

    SysEx sysEx(std::span<const uint8_t> d) {
        if (d.size() >= 6 && d[0] == 0xF0 && d[1] == 0x7E && d[3] == 0x09) // GM / GM2 / GM off
            return systemReset(false);
        if (d.size() >= 8 && d[1] == 0x7F && d[3] == 0x04 && d[4] == 0x01) {
            masterVolume = static_cast<float>(d[6]) / 127.0f;
            return SysEx::MasterVolume;
        }
        if (d.size() >= 9 && d[1] == 0x43 && (d[2] & 0xF0) == 0x10 && d[3] == 0x4C && d[4] == 0 && d[5] == 0 &&
            (d[6] == 0x7E || d[6] == 0x7F))
            return systemReset(true);
        if (d.size() >= 11 && d[1] == 0x41 && d[3] == 0x42 && d[4] == 0x12) {
            if ((d[5] == 0x40 || d[5] == 0x00) && d[6] == 0x00 && d[7] == 0x7F)
                return systemReset(false);
            if (d[5] == 0x40 && (d[6] & 0xF0) == 0x10 && d[7] == 0x15) { // USE FOR RHYTHM PART
                const int part = d[6] & 0x0F; // GS: blok 0 to kanal 10, 1..9 to 1..9, dalej 11..16
                const int ch = part == 0 ? 9 : part <= 9 ? part - 1 : part;
                channels[static_cast<size_t>(ch)].drums = d[8] != 0;
                return SysEx::DrumPartChanged;
            }
        }
        return SysEx::Ignored;
    }

private:
    bool xg = false;

    SysEx systemReset(bool isXg) {
        reset();
        xg = isXg;
        return SysEx::SystemReset;
    }

    static void dataEntry(MidiChannel& c, uint8_t value) {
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
