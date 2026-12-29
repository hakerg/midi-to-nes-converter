#pragma once
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

// Czytnik Standard MIDI File: splaszcza sciezki do jednej listy z czasem w sekundach.
struct MidiFileEvent {
    double seconds = 0.0;
    double beat = 0.0; // cwiercnuty od poczatku
    uint8_t status = 0, d1 = 0, d2 = 0;
    int port = -1;              // -1 = wszystkie
    std::vector<uint8_t> sysex; // z bajtem F0
};

class MidiFile {
public:
    std::vector<MidiFileEvent> events;
    double duration = 0.0;
    // Zmiany tempa i metrum, zawsze z wpisem na poczatku. Beat to cwiercnuta.
    struct Tempo { double beat = 0.0, seconds = 0.0, bpm = 120.0; };
    struct Meter { double beat = 0.0; int numerator = 4, denominator = 4; double bar() const { return 4.0 * numerator / denominator; } };
    std::vector<Tempo> tempos{{}};
    std::vector<Meter> meters{{}};
    std::string title;

    std::set<int> ports; // porty, na ktorych graja nuty poza perkusja (kanal 10)

    explicit MidiFile(const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary);
        data.assign(std::istreambuf_iterator<char>(in), {});
        size_t p = 0;
        if (data.size() < 14 || data[0] != 'M' || data[1] != 'T')
            throw std::runtime_error("to nie jest plik MIDI");
        const int division = data[12] << 8 | data[13];
        if (division == 0 || (division & 0x8000 && (division & 0xFF) == 0))
            throw std::runtime_error("zly podzial czasu w pliku MIDI");
        p = 8 + be32(4);
        std::vector<Raw> raw;
        while (p + 8 <= data.size()) {
            const size_t length = be32(p + 4);
            const bool track = data[p] == 'M' && data[p + 1] == 'T' && data[p + 2] == 'r' && data[p + 3] == 'k';
            const size_t end = std::min(data.size(), p + 8 + length);
            if (track)
                parseTrack(p + 8, end, raw);
            p = end;
        }
        std::ranges::stable_sort(raw, {}, &Raw::tick);
        const double ticksPerBeat = division & 0x8000 ? 0.5 * (256 - (division >> 8)) * (division & 0xFF) : division;
        double seconds = 0.0, tickSeconds = division & 0x8000 ? 1.0 / ((256 - (division >> 8)) * (division & 0xFF)) : 0.5 / division;
        uint64_t last = 0;
        for (Raw& r : raw) {
            seconds += static_cast<double>(r.tick - last) * tickSeconds;
            last = r.tick;
            if (r.tempo) {
                if (!(division & 0x8000)) {
                    tickSeconds = r.tempo * 1e-6 / division;
                    const double beat = static_cast<double>(r.tick) / ticksPerBeat;
                    if (tempos.back().beat >= beat) tempos.pop_back();
                    tempos.push_back({beat, seconds, 6e7 / r.tempo});
                }
                continue;
            }
            if (r.numerator) {
                const double beat = static_cast<double>(r.tick) / ticksPerBeat;
                if (meters.back().beat >= beat) meters.pop_back();
                meters.push_back({beat, r.numerator, r.denominator});
                continue;
            }
            r.event.seconds = seconds;
            r.event.beat = static_cast<double>(r.tick) / ticksPerBeat;
            events.push_back(std::move(r.event));
        }
        duration = seconds;
        data.clear();
    }

private:
    struct Raw {
        uint64_t tick = 0;
        uint32_t tempo = 0;
        MidiFileEvent event;
        int numerator = 0, denominator = 4;
    };
    std::vector<uint8_t> data;

    size_t be32(size_t p) const {
        return static_cast<size_t>(data[p]) << 24 | static_cast<size_t>(data[p + 1]) << 16 | static_cast<size_t>(data[p + 2]) << 8 | data[p + 3];
    }
    uint32_t vlq(size_t& p, size_t end) const {
        uint32_t v = 0;
        while (p < end) {
            const uint8_t b = data[p++];
            v = v << 7 | (b & 0x7F);
            if (!(b & 0x80))
                break;
        }
        return v;
    }
    void parseTrack(size_t p, size_t end, std::vector<Raw>& out) {
        uint64_t tick = 0;
        int port = 0;
        uint8_t running = 0;
        while (p < end) {
            tick += vlq(p, end);
            if (p >= end)
                break;
            uint8_t status = data[p];
            if (status & 0x80)
                p++;
            else
                status = running;
            if (status == 0xFF) {
                if (p >= end)
                    break;
                const uint8_t type = data[p++];
                const uint32_t n = vlq(p, end);
                if (type == 0x51 && n >= 3 && p + 3 <= end)
                    out.push_back({tick, static_cast<uint32_t>(data[p] << 16 | data[p + 1] << 8 | data[p + 2]), {}});
                if (type == 0x58 && n >= 2 && p + 2 <= end && data[p] && data[p] <= 32 && data[p + 1] <= 5)
                    out.push_back({tick, 0, {}, data[p], 1 << data[p + 1]});
                if (type == 0x03 && title.empty() && p + n <= end)
                    title.assign(data.begin() + static_cast<long long>(p), data.begin() + static_cast<long long>(p + n));
                if (type == 0x21 && n >= 1 && p < end)
                    port = data[p];
                p += n;
                if (type == 0x2F)
                    break;
            } else if (status == 0xF0 || status == 0xF7) {
                const uint32_t n = vlq(p, end);
                if (status == 0xF0 && p + n <= end) {
                    Raw r{tick, 0, {}};
                    r.event.status = 0xF0;
                    r.event.sysex.push_back(0xF0);
                    r.event.sysex.insert(r.event.sysex.end(), data.begin() + static_cast<long long>(p), data.begin() + static_cast<long long>(p + n));
                    out.push_back(std::move(r));
                }
                p += n;
            } else if (status >= 0x80 && status < 0xF0) {
                running = status;
                Raw r{tick, 0, {}};
                r.event.status = status;
                r.event.port = port;
                const bool two = (status & 0xE0) != 0xC0;
                if (p + (two ? 2 : 1) > end)
                    break;
                r.event.d1 = data[p++];
                if (two)
                    r.event.d2 = data[p++];
                if ((status & 0xF0) == 0x90 && (status & 0x0F) != 9 && r.event.d2)
                    ports.insert(port);
                out.push_back(std::move(r));
            } else {
                break;
            }
        }
    }
};
