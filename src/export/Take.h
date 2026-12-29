#pragma once
#include "../Synth.h"
#include "../midi/MidiFile.h"
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <vector>

// ============================================================================
// Caly utwor zagrany z pliku, takt po takcie: rejestry ukladu, nuty na kanalach i dzwiek. Z tego powstaje kazdy eksport.
// ============================================================================
struct TakeOptions {
    double tickRate = Arranger::TICK_RATE;
    bool vrc6 = true;
    bool detune = true;
    int audioRate = 0;        // 0 = bez dzwieku
    double seconds = 1e9;     // najwyzej tyle
    bool live = false;        // zdarzenia i routing dokladnie jak we wtyczce, ktora nie zna przyszlosci
    float gain = 0.7f;
    std::function<bool(double)> progress; // 0..1; false przerywa
};

struct Cancelled : std::runtime_error { Cancelled() : std::runtime_error("Cancelled") {} };

struct Take {
    struct Hit { // uderzenie na kanale szumu albo DPCM
        DrumSound sound;
        double start = 0.0;
        float peak = 0.0f;
    };
    struct Tick {
        std::array<Voice, MELODIC_VOICES> voices;
        int noise = -1, sample = -1; // indeksy w `hits`
    };

    double tickRate = 0.0;
    std::vector<ChipState> chip;
    std::vector<Tick> ticks;
    std::vector<Hit> hits;
    std::vector<float> audio;
    long loopTick = 0; // dokad wraca zapetlony utwor
    int skipped = 0; // nuty z innych portow MIDI

    double seconds() const { return static_cast<double>(chip.size()) / tickRate; }

    Take(const MidiFile& file, const TakeOptions& o) : tickRate(o.tickRate) {
        const int port = mainPort(file);
        auto synth = std::make_unique<Synth>();
        Arranger& arranger = synth->arranger;
        arranger.setSong(Arranger::Song(file, o.vrc6));
        arranger.router.fromStart = !o.live;
        if (!o.detune) arranger.detune = 0.0f;
        synth->gain = o.gain;
        const int rate = o.audioRate ? o.audioRate : 8000; // dzwiek liczy sie zawsze, bo od niego zalezy poziom DPCM
        synth->init(rate, tickRate);

        size_t next = 0;
        std::map<std::pair<int, double>, int> hitIndex;
        const auto indexOf = [&](const DrumHit* h) {
            if (!h || !h->sound) return -1;
            const auto [i, fresh] = hitIndex.try_emplace({h->sound->usesSample() ? 128 : h->key, h->start}, static_cast<int>(hits.size()));
            if (fresh) hits.push_back({*h->sound, h->start, h->peak()});
            return i->second;
        };
        const auto send = [&](const MidiFileEvent& e) {
            if (port >= 0 && e.port >= 0 && e.port != port) {
                skipped += (e.status & 0xF0) == 0x90 && e.d2;
                return;
            }
            e.status == 0xF0 ? synth->sysEx(e.sysex) : synth->midiMessage(e.status, e.d1, e.d2);
        };
        const auto events = [&](int frame) {
            const double tick = static_cast<double>(chip.size());
            while (next < file.events.size() && (o.live ? static_cast<int>(file.events[next].seconds * rate) <= static_cast<int>(done) + frame
                                                        : file.events[next].seconds * tickRate < tick + 0.5))
                send(file.events[next++]);
        };
        const auto ticked = [&](const ChipState& state) {
            chip.push_back(state);
            Tick t;
            t.voices = arranger.voices;
            t.noise = indexOf(arranger.noise());
            t.sample = indexOf(&arranger.sampleHit);
            ticks.push_back(t);
        };
        std::vector<float> block(1024);
        const double length = std::min(file.duration, o.seconds);
        const size_t loopEnd = file.repeat ? static_cast<size_t>(std::lround(file.repeat->toSeconds * tickRate)) : 0; // petla nie czeka na wybrzmienie
        while (!loopEnd || chip.size() < loopEnd) {
            const double now = static_cast<double>(done) / rate;
            if (now >= o.seconds || now >= length + (o.live ? 1.0 : TAIL) || (!o.live && !loopEnd && now >= length && next >= file.events.size() && arranger.idle())) break;
            const int frames = static_cast<int>(std::min<double>(static_cast<double>(block.size()), std::ceil(std::min(length + 1.0, o.seconds) * rate) - static_cast<double>(done)));
            const int run = frames > 0 ? frames : static_cast<int>(block.size());
            synth->render(block.data(), run, events, ticked);
            if (o.audioRate) audio.insert(audio.end(), block.begin(), block.begin() + run);
            done += static_cast<size_t>(run);
            if (o.progress && !o.progress(std::min(1.0, now / std::max(length, 0.001)))) throw Cancelled();
        }
        if (loopEnd && chip.size() >= loopEnd) {
            chip.resize(loopEnd), ticks.resize(loopEnd);
            loopTick = std::lround(file.repeat->fromSeconds * tickRate);
        }
    }

    // Kanaly roznych portow MIDI maja te same numery, a uklad jest jeden: gra port, ktory ma najwiecej nut.
    static int mainPort(const MidiFile& file) {
        if (file.ports.size() < 2) return -1;
        std::map<int, int> notes;
        for (const auto& e : file.events)
            if ((e.status & 0xF0) == 0x90 && e.d2) notes[e.port]++;
        return std::ranges::max_element(notes, {}, [](const auto& n) { return n.second; })->first;
    }

private:
    static constexpr double TAIL = 5.0; // s; najdluzej tyle wybrzmiewa ostatnia nuta
    size_t done = 0;                    // probki
};
