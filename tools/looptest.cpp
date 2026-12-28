// Czy decyzje sa takie same w drugim obiegu petli i po zmianie kolejnosci rownoczesnych nut?
#include "../src/Arranger.h"
#include "../src/midi/MidiFile.h"
#include "common/ParamsFile.h"
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <tuple>
using Key = std::tuple<int, int, int>; // takt, kanal, klawisz
template <class Rt> std::map<Key, int> play(const std::vector<MidiFileEvent>& ev, double len, int loops) {
    using Ar = BasicArranger<Rt>; auto a = std::make_unique<Ar>(); std::map<Key, int> out; std::map<int, bool> seen; const double DT = Ar::DT;
    const long total = std::lround(len / DT), look = Ar::LOOKAHEAD_TICKS; size_t n = 0, k = 0; const size_t E = ev.size() * static_cast<size_t>(loops);
    auto tickOf = [&](size_t i) { return static_cast<long>(i / ev.size()) * total + static_cast<long>(std::ceil(ev[i % ev.size()].seconds / DT)); };
    for (long t = 0; t < total * loops; t++) {
        for (; k < E && tickOf(k) <= t + look; k++) { auto& e = ev[k % ev.size()]; e.status == 0xF0 ? a->announce(e.sysex) : a->announce(e.status, e.d1, e.d2, tickOf(k) * DT); }
        for (; n < E && tickOf(n) <= t; n++) { auto& e = ev[n % ev.size()]; e.status == 0xF0 ? a->sysEx(e.sysex) : a->midiMessage(e.status, e.d1, e.d2); }
        a->tick();
        for (const Note& x : a->activeNotes()) if (!seen[x.id] && x.decided) { seen[x.id] = true;
            const long s = std::lround(x.start / DT); if (s / total == loops - 1) out[{static_cast<int>(s % total), x.channel, x.key}] = x.voice < 0 ? -1 : x.voice == SAW ? 2 : x.voice == TRIANGLE ? 1 : 0; }
    }
    return out;
}
static double diff(const std::map<Key, int>& a, const std::map<Key, int>& b, int from) { double d = 0, n = 0; for (auto& [k, v] : a) if (std::get<0>(k) >= from) { auto i = b.find(k); n++; d += i == b.end() || i->second != v; } return n ? 100 * d / n : 0; }
template <class Rt> void test(const char* name, int argc, wchar_t** argv) {
    double l = 0, o = 0, j = 0; int c = 0; std::mt19937 g(1);
    for (int i = 1; i < argc; i++) try {
        MidiFile m(argv[i]); std::vector<MidiFileEvent> ev; const double len = std::min(60.0, m.duration);
        for (auto& e : m.events) if (e.seconds < len - 0.05) ev.push_back(e);
        for (int ch = 0; ch < 16; ch++) for (int cc : {64, 123}) { MidiFileEvent e = ev.back(); e.seconds = len - 0.04; e.status = static_cast<uint8_t>(0xB0 | ch); e.d1 = static_cast<uint8_t>(cc); e.d2 = 0; e.sysex.clear(); ev.push_back(e); }
        auto one = play<Rt>(ev, len, 1), two = play<Rt>(ev, len, 2); auto sh = ev;
        for (size_t a = 0; a < sh.size();) { size_t b = a; auto on = [&](const MidiFileEvent& e) { return (e.status & 0xF0) == 0x90 && e.d2; }; while (b < sh.size() && on(sh[b]) && sh[b].seconds == sh[a].seconds) b++; if (b > a + 1) std::shuffle(sh.begin() + a, sh.begin() + b, g); a = std::max(b, a + 1); }
        l += diff(two, one, 480); o += diff(play<Rt>(sh, len, 1), one, 0); c++;
        auto jit = ev; for (auto& e : jit) if ((e.status & 0xF0) == 0x90 && e.d2) e.d2 = static_cast<uint8_t>(std::clamp(int(e.d2) + int(g() % 25) - 12, 1, 127));
        j += diff(play<Rt>(jit, len, 1), one, 0);
    } catch (...) {}
    std::cout << name << " : " << l / c << ' ' << o / c << ' ' << j / c << "\n";
}
int wmain(int argc, wchar_t** argv) { if (const char* p = std::getenv("G_P"); p && *p) loadParams(p); test<NoteRouter>("obecny  ", argc, argv); test<ScoreRouter>("punktowy", argc, argv); return 0; }
