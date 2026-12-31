#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <optional>

// ============================================================================
// Co gra wtyczka. foo_midi otwiera okno ustawien w innym procesie niz ten, ktory gra, wiec stan idzie
// przez wspolna pamiec: kazdy grajacy proces ma w niej swoje miejsce, a okno pokazuje ten, ktory gral ostatnio.
// Sa tam stany kanalow z ostatnich sekund, a okno wybiera ten, ktory wlasnie slychac.
// Nic nie trafia na dysk; pamiec znika razem z ostatnim procesem.
// ============================================================================
namespace status {

inline constexpr size_t CHANNELS = 8; // jak MELODIC_VOICES, dalej szum i DPCM
inline constexpr int64_t FRAME = 1000 / 60, FRAMES = 256; // ms; razem ponad 4 s

// Co slychac na kanale.
struct Channel {
    static constexpr uint8_t NOTHING = 255;
    uint8_t level = 0;                       // 0..100, 0 = cisza
    uint8_t key = NOTHING, width = NOTHING;  // klawisz MIDI; szerokosc pulse w skali VRC6
    uint8_t program = NOTHING, drum = NOTHING; // instrument GM albo klawisz perkusji
};
static_assert(sizeof(Channel) <= sizeof(uint64_t));

struct Frame {
    std::atomic<int64_t> at = -1; // ms od poczatku grania
    std::array<std::atomic<uint64_t>, CHANNELS> channels;
};

struct Slot {
    std::atomic<uint32_t> process;
    std::atomic<uint64_t> beat;   // GetTickCount64 ostatniego bloku dzwieku, 0 = jeszcze nie gral
    std::atomic<int64_t> origin;  // GetTickCount64, przy ktorym slychac poczatek
    std::atomic<int64_t> end;     // ms, ile juz policzono
    std::atomic<uint32_t> known;  // czy wtyczka zna plik utworu
    std::array<Frame, FRAMES> frames;
};
static_assert(std::atomic<uint64_t>::is_always_lock_free);

// Host liczy dzwiek z wyprzedzeniem (foobar2000 okolo sekundy) i nie mowi, ile. Na poczatku i po pauzie dopelnia bufor, wiec wyprzedzenie
// widac z zegara: tyle policzonego dzwieku jest ponad to, co zdazylo zagrac.
class Clock {
public:
    void restart() { started = false, end = 0.0; }
    void rendered(int64_t now, double ms) {
        if (!started) origin = now, started = true;
        end += ms;
        const int64_t ahead = position() - (now - origin);
        if (ahead < 0 || ahead > LONGEST) origin = now - position() + (usual ? usual : LONGEST / 4); // pauza albo host, ktory nie gra na zywo
        else usual = std::max(usual, ahead);
    }
    int64_t position() const { return static_cast<int64_t>(end); }
    int64_t startsAt() const { return origin; }

private:
    static constexpr int64_t LONGEST = FRAME * FRAMES;
    bool started = false;
    double end = 0.0;
    int64_t origin = 0, usual = 0;
};

struct Snapshot {
    bool own = false; // gra ten proces, wiec zmiany ustawien slychac od razu
    bool playing = false, known = false;
    std::array<Channel, CHANNELS> channels{};
};

class Board {
public:
    Board() {
        mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Slot) * SLOTS, L"Local\\NesVrc6Status5");
        if (mapping) slots = static_cast<Slot*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Slot) * SLOTS));
    }
    ~Board() {
        if (mine) mine->process = 0;
        if (slots) UnmapViewOfFile(slots);
        if (mapping) CloseHandle(mapping);
    }
    Board(const Board&) = delete;
    Board& operator=(const Board&) = delete;

    // Miejsce tego procesu; nullptr, gdy zadnego nie ma, a wtedy po prostu nie ma statusu.
    Slot* own() {
        if (mine || !slots) return mine;
        const uint32_t me = GetCurrentProcessId();
        for (size_t i = 0; i < SLOTS; i++) {
            uint32_t holder = slots[i].process;
            if (holder != 0 && holder != me && alive(holder)) continue;
            if (slots[i].process.compare_exchange_strong(holder, me)) {
                mine = &slots[i];
                mine->beat = 0;
                return mine;
            }
        }
        return nullptr;
    }

    std::optional<Snapshot> latest() const {
        const Slot* best = nullptr;
        for (size_t i = 0; slots && i < SLOTS; i++)
            if (const Slot& s = slots[i]; s.process != 0 && s.beat != 0 && alive(s.process) && (!best || s.beat > best->beat)) best = &s;
        if (!best) return {};
        const int64_t heard = static_cast<int64_t>(GetTickCount64()) - best->origin;
        Snapshot x{.own = best->process == GetCurrentProcessId(), .playing = heard < best->end + 200, .known = best->known != 0};
        const Frame* frame = nullptr;
        int64_t at = -1;
        for (const Frame& f : best->frames)
            if (const int64_t t = f.at; t > at && t <= heard) frame = &f, at = t;
        for (size_t i = 0; x.playing && frame && i < CHANNELS; i++) {
            const uint64_t bits = frame->channels[i];
            std::memcpy(static_cast<void*>(&x.channels[i]), &bits, sizeof(Channel));
        }
        return x;
    }

private:
    static constexpr size_t SLOTS = 8;

    static bool alive(uint32_t process) {
        if (process == GetCurrentProcessId()) return true;
        const HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, process);
        if (!h) return false;
        const bool running = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
        CloseHandle(h);
        return running;
    }

    HANDLE mapping = nullptr;
    Slot* slots = nullptr;
    Slot* mine = nullptr;
};

inline Board& board() {
    static Board b;
    return b;
}

} // namespace status
