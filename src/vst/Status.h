#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>

// ============================================================================
// Co gra wtyczka. foo_midi otwiera okno ustawien w innym procesie niz ten, ktory gra, wiec stan idzie
// przez wspolna pamiec: kazdy grajacy proces ma w niej swoje miejsce, a okno pokazuje ten, ktory gral ostatnio.
// Nic nie trafia na dysk; pamiec znika razem z ostatnim procesem.
// ============================================================================
namespace status {

inline constexpr size_t CHANNELS = 8; // jak MELODIC_VOICES, dalej szum i DPCM

struct Slot {
    std::atomic<uint32_t> process;
    std::atomic<uint64_t> beat; // GetTickCount64 ostatniego bloku dzwieku, 0 = jeszcze nie gral
    std::atomic<uint32_t> notes, placed; // ile nut bylo i ile dostalo kanal
    std::atomic<uint32_t> known; // czy proporcje sa z calego pliku
    std::array<std::atomic<float>, CHANNELS> busy; // czesc czasu, przez ktora kanal gral
};
static_assert(std::atomic<uint64_t>::is_always_lock_free && std::atomic<float>::is_always_lock_free);

struct Snapshot {
    bool own = false; // gra ten proces, wiec zmiany ustawien slychac od razu
    uint64_t beat = 0;
    uint32_t notes = 0, placed = 0;
    bool known = false;
    std::array<float, CHANNELS> busy{};
};

class Board {
public:
    Board() {
        mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Slot) * SLOTS, L"Local\\NesVrc6Status4");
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
        Snapshot x{.own = best->process == GetCurrentProcessId(), .beat = best->beat, .notes = best->notes, .placed = best->placed, .known = best->known != 0};
        for (size_t i = 0; i < CHANNELS; i++) x.busy[i] = best->busy[i];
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
