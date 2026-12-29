#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

// Modul FamiTrackera i jego zapis w formacie .ftm, ktory czyta takze oryginalny FamiTracker 0.4.6 (2A03 + VRC6).
namespace ftm {

enum Channel : int { Pulse1, Pulse2, Triangle, Noise, Dpcm, Vrc1, Vrc2, Saw, CHANNELS };
enum Macro : int { Volume, Arpeggio, Pitch, HiPitch, Duty, MACROS };
// Numery efektow w pliku; w nazwie litera z edytora.
enum Effect : uint8_t { Speed = 1, Jump = 2, Skip = 3, Halt = 4, Glide = 6, Vibrato = 11, FinePitch = 13, Delay = 14, Dac = 15, SlideUp = 20, SlideDown = 21, Cut = 23 };
inline constexpr int DPCM_REST = 64; // poziom $4011, od ktorego zaczyna sie kazda probka
inline constexpr int NO_VOLUME = 16, NO_INSTRUMENT = 64, RELEASE = 13, HALT = 14, NOTES = 96;
inline constexpr size_t MAX_ITEMS = 252, MAX_INSTRUMENTS = 64, MAX_FRAMES = 128, MAX_ROWS = 256, MAX_EFFECTS = 4;

struct Sequence {
    std::vector<int8_t> items;
    int loop = -1, release = -1, setting = 0; // setting 1 przy glosnosci pily: 64 stopnie
    bool operator==(const Sequence&) const = default;
};

struct Instrument {
    struct Key { int sample = -1, rate = 15, level = DPCM_REST; }; // level -1: probka zaczyna od obecnego poziomu
    std::string name;
    bool vrc6 = false;
    std::array<int, MACROS> macros = {-1, -1, -1, -1, -1};
    std::map<int, Key> keys; // DPCM: nuta -> probka
};

struct Sample {
    std::string name;
    std::vector<uint8_t> data; // 16n + 1 bajtow
};

struct Cell {
    int note = 0, octave = 0; // 1..12 = C..H
    int instrument = NO_INSTRUMENT, volume = NO_VOLUME;
    std::vector<std::pair<Effect, uint8_t>> effects;
    bool empty() const { return !note && instrument == NO_INSTRUMENT && volume == NO_VOLUME && effects.empty(); }
    void setNote(int index) { note = index % 12 + 1, octave = index / 12; }
    bool operator==(const Cell&) const = default;
};
using Pattern = std::vector<Cell>;

struct Module {
    std::string title, artist, copyright, comment;
    bool vrc6 = true;
    int hz = 60, speed = 6, tempo = 150, rows = 64;
    int beatRows = 4, barRows = 16; // podswietlenie
    std::vector<Instrument> instruments;
    std::array<std::array<std::vector<Sequence>, MACROS>, 2> sequences; // [vrc6][makro]
    std::vector<Sample> samples;
    std::vector<std::array<int, CHANNELS>> frames;
    std::array<std::vector<Pattern>, CHANNELS> patterns;

    int channels() const { return vrc6 ? CHANNELS : 5; }

    int addSequence(bool chip, Macro kind, Sequence s) {
        auto& list = sequences[chip][static_cast<size_t>(kind)];
        const auto at = std::ranges::find(list, s);
        if (at != list.end()) return static_cast<int>(at - list.begin());
        list.push_back(std::move(s));
        return static_cast<int>(list.size()) - 1;
    }
    // Taki sam pattern uzywa sie ponownie.
    int addPattern(int channel, Pattern p) {
        auto& list = patterns[static_cast<size_t>(channel)];
        const auto at = std::ranges::find(list, p);
        if (at != list.end()) return static_cast<int>(at - list.begin());
        list.push_back(std::move(p));
        return static_cast<int>(list.size()) - 1;
    }

    std::vector<uint8_t> file() const {
        std::vector<uint8_t> out;
        const auto text = [](std::vector<uint8_t>& to, const std::string& s, size_t size) { // size 0 = do zera wlacznie
            for (size_t i = 0; i < (size ? size : s.size() + 1); i++) to.push_back(i < s.size() && (!size || i + 1 < size) ? static_cast<uint8_t>(s[i]) : 0);
        };
        const auto word = [](std::vector<uint8_t>& to, int v) {
            for (int i = 0; i < 4; i++) to.push_back(static_cast<uint8_t>(static_cast<uint32_t>(v) >> (8 * i)));
        };
        const auto byte = [](std::vector<uint8_t>& to, int v) { to.push_back(static_cast<uint8_t>(v)); };
        const auto block = [&](const char* id, int version, const std::vector<uint8_t>& data) {
            text(out, id, 16), word(out, version), word(out, static_cast<int>(data.size()));
            out.insert(out.end(), data.begin(), data.end());
        };
        for (const char c : std::string("FamiTracker Module")) byte(out, c);
        word(out, 0x0440);

        std::vector<uint8_t> b;
        byte(b, vrc6);
        for (const int v : {channels(), 0, hz, 1, beatRows, barRows, 32}) word(b, v);
        block("PARAMS", 6, b);

        b.clear();
        text(b, title, 32), text(b, artist, 32), text(b, copyright, 32);
        block("INFO", 1, b);

        std::array<int, CHANNELS> columns{};
        for (size_t c = 0; c < CHANNELS; c++) {
            columns[c] = 1;
            for (const Pattern& p : patterns[c])
                for (const Cell& cell : p) columns[c] = std::max(columns[c], static_cast<int>(cell.effects.size()));
        }
        b.clear();
        byte(b, 0), text(b, "New song", 0);
        for (int c = 0; c < channels(); c++) byte(b, c), byte(b, columns[static_cast<size_t>(c)] - 1);
        block("HEADER", 3, b);

        b.clear();
        word(b, static_cast<int>(instruments.size()));
        for (size_t i = 0; i < instruments.size(); i++) {
            const Instrument& in = instruments[i];
            word(b, static_cast<int>(i)), byte(b, in.vrc6 ? 2 : 1), word(b, MACROS);
            for (const int m : in.macros) byte(b, m >= 0), byte(b, std::max(0, m));
            if (!in.vrc6)
                for (int n = 0; n < NOTES; n++) {
                    const auto k = in.keys.find(n);
                    const bool has = k != in.keys.end();
                    byte(b, has ? k->second.sample + 1 : 0), byte(b, has ? k->second.rate : 0), byte(b, has ? k->second.level : 255);
                }
            word(b, static_cast<int>(in.name.size()));
            for (const char c : in.name) byte(b, c);
        }
        block("INSTRUMENTS", 6, b);

        for (const int chip : {0, 1}) {
            if (chip && !vrc6) continue;
            std::vector<uint8_t> tail;
            int count = 0;
            b.clear();
            for (int m = 0; m < MACROS; m++)
                for (size_t i = 0; i < sequences[static_cast<size_t>(chip)][static_cast<size_t>(m)].size(); i++, count++) {
                    const Sequence& s = sequences[static_cast<size_t>(chip)][static_cast<size_t>(m)][i];
                    word(b, static_cast<int>(i)), word(b, m), byte(b, static_cast<int>(s.items.size())), word(b, s.loop);
                    for (const int8_t v : s.items) byte(b, v);
                    word(tail, s.release), word(tail, s.setting);
                }
            std::vector<uint8_t> all;
            word(all, count);
            all.insert(all.end(), b.begin(), b.end()), all.insert(all.end(), tail.begin(), tail.end());
            block(chip ? "SEQUENCES_VRC6" : "SEQUENCES", 6, all);
        }

        b.clear();
        for (const int v : {static_cast<int>(frames.size()), speed, tempo, rows}) word(b, v);
        for (const auto& f : frames)
            for (int c = 0; c < channels(); c++) byte(b, f[static_cast<size_t>(c)]);
        block("FRAMES", 3, b);

        b.clear();
        for (int c = 0; c < channels(); c++)
            for (size_t i = 0; i < patterns[static_cast<size_t>(c)].size(); i++) {
                const Pattern& p = patterns[static_cast<size_t>(c)][i];
                const auto used = std::ranges::count_if(p, [](const Cell& cell) { return !cell.empty(); });
                if (!used) continue;
                word(b, 0), word(b, c), word(b, static_cast<int>(i)), word(b, static_cast<int>(used));
                for (size_t r = 0; r < p.size(); r++) {
                    const Cell& cell = p[r];
                    if (cell.empty()) continue;
                    word(b, static_cast<int>(r)), byte(b, cell.note), byte(b, cell.octave), byte(b, cell.instrument), byte(b, cell.volume);
                    for (size_t e = 0; e < static_cast<size_t>(columns[static_cast<size_t>(c)]); e++)
                        byte(b, e < cell.effects.size() ? cell.effects[e].first : 0), byte(b, e < cell.effects.size() ? cell.effects[e].second : 0);
                }
            }
        block("PATTERNS", 5, b);

        b.clear();
        byte(b, static_cast<int>(samples.size()));
        for (size_t i = 0; i < samples.size(); i++) {
            const Sample& s = samples[i];
            byte(b, static_cast<int>(i)), word(b, static_cast<int>(s.name.size()));
            for (const char c : s.name) byte(b, c);
            word(b, static_cast<int>(s.data.size()));
            b.insert(b.end(), s.data.begin(), s.data.end());
        }
        block("DPCM SAMPLES", 1, b);

        b.clear();
        word(b, 0), text(b, comment, 0);
        block("COMMENTS", 1, b);
        for (const char c : std::string("END")) byte(out, c);
        return out;
    }
};

} // namespace ftm
