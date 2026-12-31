#pragma once
#include "Take.h"
#include <map>
#include <stdexcept>

// ============================================================================
// Strumien dla odtwarzacza 6502 (player/player.s): zmiany rejestrow takt po takcie, spakowane LZ z oknem 8 KB.
// Kazdy rozdzial zaczyna sie od pelnego stanu i pustego okna, wiec mozna do niego przeskoczyc. Petla wraca na poczatek rozdzialu.
// ============================================================================
namespace stream {

struct Sample {
    std::span<const uint8_t> data;
    uint8_t rate = 0, level = 0; // level: licznik na poczatku
};

struct Chapter {
    int second = 0; // liczona taktami: sekunda ma tyle taktow, ile gra ich odtwarzacz
    std::vector<uint8_t> packed;
};

inline constexpr size_t WINDOW = 0x2000, MIN_MATCH = 4, MAX_MATCH = 131, MAX_LITERALS = 128, MAX_SAMPLES = 126, MAX_CHAPTERS = 64;

inline std::vector<uint8_t> pack(const std::vector<uint8_t>& in) {
    const size_t n = in.size();
    // Najdluzsze powtorzenie w kazdym miejscu, potem najtanszy podzial liczony od konca.
    std::vector<int> length(n, 0), from(n, 0), previous(n, -1), head(1 << 16, -1);
    const auto hash = [&](size_t i) { return static_cast<size_t>((in[i] | in[i + 1] << 8 | in[i + 2] << 16 | static_cast<uint32_t>(in[i + 3]) << 24) * 2654435761u >> 16); };
    for (size_t i = 0; i + MIN_MATCH <= n; i++) {
        int tries = 200;
        for (int j = head[hash(i)]; j >= 0 && i - static_cast<size_t>(j) <= WINDOW && tries--; j = previous[static_cast<size_t>(j)]) {
            size_t l = 0;
            while (l < MAX_MATCH && i + l < n && in[static_cast<size_t>(j) + l] == in[i + l]) l++;
            if (static_cast<int>(l) > length[i]) length[i] = static_cast<int>(l), from[i] = j;
            if (l == MAX_MATCH) break;
        }
        previous[i] = head[hash(i)];
        head[hash(i)] = static_cast<int>(i);
    }
    std::vector<uint32_t> fresh(n + 1, 0), inside(n + 1, 0); // koszt reszty: od nowego kawalka, wewnatrz doslownego
    std::vector<int> choice(n + 1, 0);                       // dlugosc powtorzenia, 0 = doslownie
    for (size_t i = n; i-- > 0;) {
        fresh[i] = 2 + inside[i + 1];
        for (size_t l = MIN_MATCH; l <= static_cast<size_t>(length[i]); l++)
            if (3 + fresh[i + l] < fresh[i]) fresh[i] = 3 + fresh[i + l], choice[i] = static_cast<int>(l);
        inside[i] = std::min(1 + inside[i + 1], fresh[i]);
    }
    std::vector<uint8_t> out;
    size_t run = 0; // polozenie naglowka biezacego kawalka doslownego + 1
    for (size_t i = 0; i < n;) {
        const bool stay = run && inside[i] == 1 + inside[i + 1];
        if (!stay && choice[i]) {
            const size_t at = static_cast<size_t>(from[i]) % WINDOW;
            out.push_back(static_cast<uint8_t>(0x80 + choice[i] - static_cast<int>(MIN_MATCH)));
            out.push_back(static_cast<uint8_t>(at));
            out.push_back(static_cast<uint8_t>(0x60 | at >> 8));
            i += static_cast<size_t>(choice[i]);
            run = 0;
            continue;
        }
        if (!run || out[run - 1] == MAX_LITERALS - 1) out.push_back(0), run = out.size();
        else out[run - 1]++;
        out.push_back(in[i++]);
    }
    return out;
}

// Rozpakowuje tak jak odtwarzacz; sprawdzian po kazdym pakowaniu.
inline std::vector<uint8_t> unpack(const std::vector<uint8_t>& in) {
    std::vector<uint8_t> out, ring(WINDOW);
    const auto put = [&](uint8_t v) { ring[out.size() % WINDOW] = v, out.push_back(v); };
    for (size_t i = 0; i < in.size();) {
        const uint8_t token = in[i++];
        if (token < 0x80) {
            for (int k = 0; k <= token; k++) put(in[i++]);
        } else {
            size_t at = static_cast<size_t>(in[i] | (in[i + 1] & 0x1F) << 8);
            i += 2;
            for (int k = 0; k < token - 0x80 + static_cast<int>(MIN_MATCH); k++) put(ring[at]), at = (at + 1) % WINDOW;
        }
    }
    return out;
}

class Encoder {
public:
    std::vector<Sample> samples;
    std::vector<Chapter> chapters;

    int loopChapter = 0;

    Encoder(const Take& take, int ticksPerSecond, int chapterSeconds) {
        const size_t length = static_cast<size_t>(std::max(1, chapterSeconds)) * static_cast<size_t>(ticksPerSecond), loop = static_cast<size_t>(take.loopTick);
        for (size_t from = 0, to; from < take.chip.size(); from = to) {
            to = std::min(take.chip.size(), (from / length + 1) * length);
            if (loop > from) to = std::min(to, loop);
            if (from == loop) loopChapter = static_cast<int>(chapters.size());
            std::vector<uint8_t> raw = encode(std::span(take.chip).subspan(from, to - from));
            Chapter c{static_cast<int>(from / static_cast<size_t>(ticksPerSecond)), pack(raw)};
            if (unpack(c.packed) != raw) throw std::logic_error("the packed song does not match the original");
            chapters.push_back(std::move(c));
        }
    }

    size_t size() const {
        size_t n = 0;
        for (const Chapter& c : chapters) n += c.packed.size();
        return n;
    }

private:
    ChipState now; // co jest w rejestrach

    uint8_t sampleId(const ChipState& s) {
        for (size_t i = 0; i < samples.size(); i++)
            if (samples[i].data.data() == s.sample.data() && samples[i].rate == s.sampleRate) return static_cast<uint8_t>(i);
        if (samples.size() >= MAX_SAMPLES) throw std::runtime_error("the song uses too many different drum samples");
        samples.push_back({s.sample, s.sampleRate, s.level});
        return static_cast<uint8_t>(samples.size() - 1);
    }

    std::vector<uint8_t> encode(std::span<const ChipState> states) {
        std::vector<uint8_t> out;
        int idle = 0;
        const auto flush = [&] {
            for (; idle > 0; idle -= std::min(idle, 255)) out.push_back(0), out.push_back(static_cast<uint8_t>(std::min(idle, 255)));
        };
        bool all = true;
        for (ChipState s : states) {
            // Cichy kanal nie musi zmieniac niczego poza glosnoscia.
            if (!all) {
                for (size_t i = 0; i < 2; i++) {
                    if (!s.pulse[i].volume) s.pulse[i] = {now.pulse[i].duty, 0, now.pulse[i].period};
                    if (!s.vrcPulse[i].volume) s.vrcPulse[i] = {now.vrcPulse[i].duty, 0, now.vrcPulse[i].period};
                }
                if (!s.triangle.on) s.triangle.period = now.triangle.period;
                if (!s.saw.rate) s.saw.period = now.saw.period;
                if (!s.noise.volume) s.noise = {0, now.noise.period, now.noise.shortMode};
            }
            uint8_t mask = 0;
            std::vector<uint8_t> data;
            const auto put = [&](int v) { data.push_back(static_cast<uint8_t>(v)); };
            const auto period2A03 = [&](int bit, int head, uint16_t p, uint16_t old) {
                const bool lo = all || (p & 0xFF) != (old & 0xFF), hi = all || p >> 8 != old >> 8;
                mask |= static_cast<uint8_t>(1 << bit);
                put(head | (lo ? 0x10 : 0) | (hi ? 0x20 : 0));
                if (lo) put(p & 0xFF);
                if (hi) put(p >> 8);
            };
            for (size_t i = 0; i < 2; i++)
                if (all || s.pulse[i] != now.pulse[i]) period2A03(static_cast<int>(i), s.pulse[i].duty << 6 | s.pulse[i].volume, s.pulse[i].period, now.pulse[i].period);
            if (all || s.triangle != now.triangle) period2A03(2, s.triangle.on ? 0x80 : 0, s.triangle.period, now.triangle.period);
            if (all || s.noise != now.noise) {
                const int v = s.noise.period | (s.noise.shortMode ? 0x80 : 0), old = now.noise.period | (now.noise.shortMode ? 0x80 : 0);
                mask |= 0x08;
                put(s.noise.volume | (all || v != old ? 0x10 : 0));
                if (all || v != old) put(v);
            }
            for (size_t i = 0; i < 2; i++) {
                const auto &p = s.vrcPulse[i], &old = now.vrcPulse[i];
                if (!all && p == old) continue;
                const bool moved = all || p.period != old.period;
                mask |= static_cast<uint8_t>(0x10 << i);
                put(p.duty << 4 | p.volume | (moved ? 0x80 : 0));
                if (moved) put(p.period & 0xFF), put(p.period >> 8 | 0x80);
            }
            if (all || s.saw != now.saw) {
                const bool lo = all || (s.saw.period & 0xFF) != (now.saw.period & 0xFF), hi = all || s.saw.period >> 8 != now.saw.period >> 8;
                mask |= 0x40;
                put(s.saw.rate | (lo ? 0x40 : 0) | (hi ? 0x80 : 0));
                if (lo) put(s.saw.period & 0xFF);
                if (hi) put(s.saw.period >> 8 | 0x80);
            }
            if (all || s.dpcm != ChipState::Dpcm::None) {
                mask |= 0x80;
                put(s.dpcm == ChipState::Dpcm::Play ? 0x80 | sampleId(s) : s.dpcm == ChipState::Dpcm::Stop ? 0xFF : s.level & 0x7F);
            }
            now = s;
            all = false;
            if (!mask) {
                idle++;
                continue;
            }
            flush();
            out.push_back(mask);
            out.insert(out.end(), data.begin(), data.end());
        }
        flush();
        out.push_back(0), out.push_back(0);
        return out;
    }
};

} // namespace stream
