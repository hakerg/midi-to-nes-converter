#pragma once
#include "PlayerCode.h"
#include "Screen.h"
#include "Stream.h"
#include <algorithm>
#include <cmath>
#include <string>

// ============================================================================
// NSF i .nes: ten sam strumien i odtwarzacz, inna obudowa. Uklad pamieci opisuje player/player.s.
// ============================================================================
namespace cartridge {

inline constexpr double FRAMES_PER_SECOND = 39375000.0 / 11.0 * 6.0 / 4.0 / (341.0 * 262.0 - 0.5); // obraz NTSC
inline constexpr int LINES = 262, SPLIT_LINE = 21 + 184; // od poczatku wygaszania

struct Options {
    std::string title, artist, copyright;
    bool loop = false;
    bool screen = true, pad = true; // tylko .nes
};

struct TooBig : std::runtime_error { using std::runtime_error::runtime_error; };

struct Info {
    size_t bytes = 0, songBytes = 0, sampleBytes = 0;
    int chapters = 0;
};

// Muzyka w .nes idzie rowno z obrazem, wiec takt jest wielokrotnoscia klatki: 60,0988 Hz zamiast 60.
inline double nesTickRate(int hz) { return std::max(1, static_cast<int>(std::lround(hz / 60.0))) * FRAMES_PER_SECOND; }

// NSF podaje dlugosc taktu w calych mikrosekundach.
inline double nsfTickRate(int hz) { return 1e6 / std::round(1e6 / hz); }

namespace detail {

inline constexpr size_t BANK = 0x2000;
using Fixed = std::array<uint8_t, BANK>; // $E000-$FFFF
inline size_t at(int address) { return static_cast<size_t>(address - 0xE000); }

// Granica miedzy klawiszem a nastepnym, w jednostkach okresu.
inline int boundary(double clock, int key) { return static_cast<int>(std::lround(std::min(65535.0, clock / (440.0 * std::exp2((key + 0.5 - 69.0) / 12.0)) - 1.0))); }

inline int lowestKey(const Take& take) { // 64 klawisze ekranu obejmuja jak najwiecej nut
    std::array<int, 128> use{};
    for (const auto& t : take.ticks)
        for (const Voice& v : t.voices)
            if (v.amplitude > 0.0f) use[static_cast<size_t>(std::clamp(static_cast<int>(std::lround(v.pitch)), 0, 127))]++;
    int best = 36, most = -1;
    for (int base = 24; base <= 60; base++) {
        int sum = 0;
        for (int k = base; k < base + 64; k++) sum += use[static_cast<size_t>(k)];
        if (sum > most || (sum == most && std::abs(base - 36) < std::abs(best - 36))) most = sum, best = base;
    }
    return best;
}

// Przerwania w klatce: takty muzyki co LINES / n linii i podzial ekranu, przed ktorym poprzedni takt ma najwiecej czasu.
struct Event { double line; bool split; };
inline std::vector<Event> schedule(int perFrame, bool split) {
    const double gap = static_cast<double>(LINES) / perFrame;
    double phase = 24.0;
    if (split) {
        double best = -1.0;
        for (double p = 24.0; p < 24.0 + std::min(gap, 200.0); p += 1.0) {
            double before = SPLIT_LINE, after = 1e9;
            for (int i = 0; i < perFrame; i++) {
                const double d = SPLIT_LINE - (p + i * gap);
                if (d > 0) before = std::min(before, d);
                else after = std::min(after, -d);
            }
            if (after >= 4.0 && p + (perFrame - 1) * gap < 256.0 && before > best) best = before, phase = p;
        }
    }
    std::vector<Event> events;
    for (int i = 0; i < perFrame; i++) events.push_back({phase + i * gap, false});
    if (split) events.push_back({static_cast<double>(SPLIT_LINE), true});
    std::ranges::sort(events, {}, &Event::line);
    return events;
}

} // namespace detail

// Najkrotsze rozdzialy, z jakimi utwor sie miesci: przeskakiwanie kosztuje pamiec, bo kazdy pakuje sie osobno.
class Builder {
public:
    Info info;

    Builder(const Take& take, Options options, bool nsf) : take(take), o(std::move(options)), nsf(nsf) {
        const int ticks = static_cast<int>(std::lround(take.tickRate / 60.0)) * 60;
        second = nsf ? static_cast<int>(std::lround(take.tickRate)) : ticks;
        const int total = std::max(1, static_cast<int>(take.chip.size()) / second);
        const size_t room = nsf ? 1024 * 1024 : 256 * 1024;
        size_t needed = 0;
        for (length = nsf ? total + 1 : std::max(10, total / static_cast<int>(stream::MAX_CHAPTERS - 1) + 1);; length *= 2) {
            const stream::Encoder song(take, second, length);
            layOut(song);
            needed = image.size() + detail::BANK;
            if (needed <= room) return;
            if (length > total) break;
        }
        throw TooBig("the song needs " + std::to_string(needed / 1024) + " KB and " + (nsf ? "an NSF file holds 1024 KB" : "the cartridge holds 256 KB") + "; choose a lower tick rate");
    }

    std::vector<uint8_t> nsfFile() const {
        std::vector<uint8_t> out(128, 0);
        std::ranges::copy(std::string("NESM\x1A"), out.begin());
        const auto word = [&](size_t p, int v) { out[p] = static_cast<uint8_t>(v), out[p + 1] = static_cast<uint8_t>(v >> 8); };
        const auto text = [&](size_t p, const std::string& s) { std::copy_n(s.begin(), std::min<size_t>(31, s.size()), out.begin() + static_cast<long long>(p)); };
        out[5] = out[6] = out[7] = 1;
        word(8, 0x8000), word(10, 0xF000), word(12, 0xF003);
        text(14, o.title), text(46, o.artist), text(78, o.copyright);
        const int speed = static_cast<int>(std::lround(1e6 / take.tickRate));
        word(110, speed), word(120, speed);
        const int last = static_cast<int>(image.size() / 0x1000);
        for (int i = 0; i < 8; i++) out[112 + static_cast<size_t>(i)] = static_cast<uint8_t>(i < 4 ? i : i < 6 ? i - 4 : last + i - 6);
        out[123] = 1; // VRC6
        out.insert(out.end(), image.begin(), image.end());
        out.insert(out.end(), fixed.begin(), fixed.end());
        return out;
    }

    std::vector<uint8_t> nesFile() const {
        size_t banks = 4; // po 8 KB
        while (banks * detail::BANK < image.size() + detail::BANK) banks *= 2;
        std::vector<uint8_t> out = {'N', 'E', 'S', 0x1A, static_cast<uint8_t>(banks / 2), 1, 24 % 16 << 4 | 1, (24 & 0xF0) | 0x08, 0, 0, 0x07, 0, 0, 0, 0, 0};
        out.insert(out.end(), image.begin(), image.end());
        out.resize(16 + (banks - 1) * detail::BANK, 0xFF);
        out.insert(out.end(), fixed.begin(), fixed.end());
        const auto& chr = view().chr;
        out.insert(out.end(), chr.begin(), chr.end());
        return out;
    }

    int chapterTicks() const { return length * second; }

private:
    const Take& take;
    Options o;
    bool nsf;
    int second, length = 0; // takty na sekunde, sekundy na rozdzial
    std::vector<uint8_t> image; // banki przed stalym
    detail::Fixed fixed{};

    int tableKey() const { return detail::lowestKey(take); }
    screen::Builder view() const { return {o.title, static_cast<int>(take.seconds()), tableKey(), o.pad}; }

    void layOut(const stream::Encoder& song) {
        using detail::at;
        image.clear();
        fixed.fill(0);
        std::ranges::copy(nsf ? PLAYER_NSF : PLAYER_NES, fixed.begin() + 0x1000);
        const bool screenOn = o.screen && !nsf;
        fixed[at(0xE000)] = static_cast<uint8_t>((screenOn ? 1 : 0) | (o.pad && !nsf ? 2 : 0) | (o.loop ? 4 : 0));
        fixed[at(0xE001)] = static_cast<uint8_t>(song.chapters.size());
        fixed[at(0xE002)] = static_cast<uint8_t>(second);
        fixed[at(0xE003)] = static_cast<uint8_t>(second >> 8);
        fixed[at(0xE006)] = static_cast<uint8_t>(song.loopChapter);
        for (size_t i = 0; i < song.chapters.size(); i++) {
            const auto& c = song.chapters[i];
            fixed[at(0xE300) + i] = static_cast<uint8_t>(image.size() / 0x4000);
            fixed[at(0xE340) + i] = static_cast<uint8_t>(image.size());
            fixed[at(0xE380) + i] = static_cast<uint8_t>(0x80 | (image.size() >> 8 & 0x3F));
            fixed[at(0xE3C0) + i] = static_cast<uint8_t>(c.second / 60);
            fixed[at(0xE400) + i] = static_cast<uint8_t>(c.second % 60);
            image.insert(image.end(), c.packed.begin(), c.packed.end());
        }
        info.songBytes = image.size();
        info.chapters = static_cast<int>(song.chapters.size());
        image.resize((image.size() + detail::BANK - 1) / detail::BANK * detail::BANK, 0xFF);
        placeSamples(song);
        info.bytes = image.size() + detail::BANK;
        if (nsf) return;

        const int perFrame = second / 60;
        const auto events = detail::schedule(perFrame, screenOn);
        const auto latch = [](double lines) { return static_cast<uint8_t>(256 - std::clamp(static_cast<int>(std::lround(lines)), 1, 256)); };
        fixed[at(0xE004)] = latch(events.front().line);
        for (size_t i = 0; i < events.size(); i++) {
            const bool last = i + 1 == events.size();
            fixed[at(0xE440) + i] = last ? 0 : latch(std::round(events[i + 1].line) - std::round(events[i].line));
            fixed[at(0xE450) + i] = last ? 0 : 2;
            fixed[at(0xE460) + i] = events[i].split;
        }
        const int base = tableKey();
        fixed[at(0xE005)] = static_cast<uint8_t>(base - 24);
        for (int k = 0; k < 96; k++) {
            const int pulse = detail::boundary(NesChip::CPU_CLOCK / 16.0, 24 + k), saw = detail::boundary(NesChip::CPU_CLOCK / 14.0, 24 + k);
            const auto i = static_cast<size_t>(k);
            fixed[at(0xE500) + i] = static_cast<uint8_t>(pulse), fixed[at(0xE560) + i] = static_cast<uint8_t>(pulse >> 8);
            fixed[at(0xE5C0) + i] = static_cast<uint8_t>(saw), fixed[at(0xE620) + i] = static_cast<uint8_t>(saw >> 8);
        }
        std::ranges::copy(screen::PALETTE, fixed.begin() + static_cast<long long>(at(0xE700)));
        const auto names = view().names;
        std::ranges::copy(names, fixed.begin() + static_cast<long long>(at(0xE800)));
    }

    // Probka zaczyna sie co 64 bajty i musi lezec w calosci w swoim banku 8 KB. Najdluzsze najpierw, tam gdzie jest miejsce.
    void placeSamples(const stream::Encoder& song) {
        std::vector<size_t> order(song.samples.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        std::ranges::stable_sort(order, std::greater{}, [&](size_t i) { return song.samples[i].data.size(); });
        std::map<const uint8_t*, size_t> placed; // ta sama probka z inna predkoscia
        std::vector<size_t> filled;
        const size_t first = image.size();
        info.sampleBytes = 0;
        for (const size_t i : order) {
            const auto& s = song.samples[i];
            const size_t size = (s.data.size() + 14) / 16 * 16 + 1, slot = (size + 63) / 64 * 64; // dlugosc 16n + 1
            if (!placed.contains(s.data.data())) {
                size_t bank = 0;
                while (bank < filled.size() && filled[bank] + slot > detail::BANK) bank++;
                if (bank == filled.size()) filled.push_back(0), image.resize(first + filled.size() * detail::BANK, 0xAA);
                placed[s.data.data()] = first + bank * detail::BANK + filled[bank];
                filled[bank] += slot;
                std::ranges::copy(s.data, image.begin() + static_cast<long long>(placed[s.data.data()]));
                info.sampleBytes += slot;
            }
            const size_t where = placed[s.data.data()];
            fixed[detail::at(0xE100) + i] = static_cast<uint8_t>(where / (nsf ? 0x1000 : detail::BANK) & (nsf ? ~size_t{1} : ~size_t{0}));
            fixed[detail::at(0xE180) + i] = static_cast<uint8_t>(where % detail::BANK / 64);
            fixed[detail::at(0xE200) + i] = static_cast<uint8_t>((size - 1) / 16);
            fixed[detail::at(0xE280) + i] = s.rate;
            fixed[detail::at(0xE680) + i] = s.level;
        }
    }
};

} // namespace cartridge
