#include "../SongFacts.h"
#include "../Synth.h"
#include "Editor.h"
#include "Settings.h"
#include "Status.h"
#include "Vst2.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

// Przerobione foo_midi (foo_midi/song-path.patch) podaje w zmiennej srodowiskowej hosta sciezke granego pliku. Jeden proces hosta gra jeden
// utwor, wiec wystarczy posluchac go raz, dla wszystkich instancji. Zwykly host nic nie podaje i wtedy zostaje sam stan MIDI.
static const std::optional<SongFacts>& announcedSong(bool vrc6) {
    static const auto read = [](bool vrc6) -> std::optional<SongFacts> {
        const wchar_t* path = _wgetenv(L"FOO_MIDI_FILE");
        if (!path || !*path) return {};
        try {
            return listen(MidiFile(path), vrc6);
        } catch (...) {
            return {}; // nie MIDI
        }
    };
    if (vrc6) {
        static const auto full = read(true);
        return full;
    }
    static const auto plain = read(false);
    return plain;
}

// Host foo_midi (vsthost64.exe) tworzy trzy instancje, po jednej na port MIDI, podaje bloki po 4096
// probek i przekazuje zdarzenia z polozeniem w bloku (deltaFrames). Plugin sam dzieli blok.
class Plugin {
public:
    explicit Plugin(vst2::HostCallback host) : host(host) {
        effect.magic = 'V' << 24 | 's' << 16 | 't' << 8 | 'P';
        effect.dispatcher = [](vst2::Effect* e, int32_t op, int32_t index, intptr_t value, void* ptr, float opt) {
            if (op == vst2::CLOSE) {
                delete self(e);
                return intptr_t{1};
            }
            return self(e)->dispatch(op, index, value, ptr, opt);
        };
        effect.process = [](vst2::Effect* e, float**, float** out, int32_t frames) { self(e)->process(out, frames, true); };
        effect.processReplacing = [](vst2::Effect* e, float**, float** out, int32_t frames) { self(e)->process(out, frames, false); };
        effect.setParameter = [](vst2::Effect* e, int32_t index, float value) { self(e)->setParameter(index, value); };
        effect.getParameter = [](vst2::Effect* e, int32_t index) { return Settings::valid(index) ? self(e)->settings.get(index) : 0.0f; };
        effect.numPrograms = 1;
        effect.numParams = Settings::COUNT;
        effect.numOutputs = 2;
        effect.flags = vst2::HAS_EDITOR | vst2::CAN_REPLACING | vst2::PROGRAM_CHUNKS | vst2::IS_SYNTH;
        effect.ioRatio = 1.0f;
        effect.object = this;
        effect.uniqueId = 'N' << 24 | 'V' << 16 | 'r' << 8 | '6';
        effect.version = VERSION;
        setSampleRate(44100.0);
    }

    ~Plugin() {
        Plugin* me = this;
        reporter.compare_exchange_strong(me, nullptr);
    }

    vst2::Effect effect{};

private:
    static constexpr int32_t VERSION = 1200;
    static constexpr float MAX_GAIN = 1.4f; // przy polowie skali najglosniejszy utwor korpusu ma szczyt 0.77

    struct Pending {
        int32_t frame;
        unsigned char data[3];
        std::vector<uint8_t> sysex;
    };

    static Plugin* self(vst2::Effect* e) { return static_cast<Plugin*>(e->object); }

    void setSampleRate(double rate) {
        sampleRate = rate;
        synth.init(rate);
    }

    void setParameter(int32_t index, float value) {
        if (!Settings::valid(index)) return;
        settings.set(index, value);
        if (editor) editor->refresh();
    }

    // O stanie mowi jedna instancja procesu: ta, ktora pierwsza dostala nuty.
    status::Slot* slot() {
        Plugin* nobody = nullptr;
        return reporter == this || (heard && reporter.compare_exchange_strong(nobody, this)) ? status::board().own() : nullptr;
    }

    // Zapisuje stan kanalow na chwile, w ktorej bedzie go slychac.
    void record(status::Slot& s, const ChipState& chip, int64_t at) {
        if (at / status::FRAME == lastFrame) return;
        lastFrame = at / status::FRAME;
        std::array<status::Channel, status::CHANNELS> now{};
        const auto percent = [](float x) { return static_cast<uint8_t>(x <= 0.0f ? 0 : std::clamp(static_cast<int>(std::lround(x * 100.0f)), 1, 100)); };
        for (size_t i = 0; i < MELODIC_VOICES; i++) {
            const Voice& v = synth.arranger.voices[i];
            now[i].key = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(v.pitch)), 0, 127));
            if (v.program) now[i].program = static_cast<uint8_t>(loudness::indexOf(*v.program));
        }
        for (size_t i = 0; i < 2; i++) {
            now[PULSE1 + i].level = percent(static_cast<float>(chip.pulse[i].volume) / 15.0f);
            now[PULSE1 + i].width = static_cast<uint8_t>((2 << chip.pulse[i].duty) - 1);
            now[VRC_PULSE1 + i].level = percent(static_cast<float>(chip.vrcPulse[i].volume) / 15.0f);
            now[VRC_PULSE1 + i].width = chip.vrcPulse[i].duty;
        }
        now[SAW].level = percent(static_cast<float>(chip.saw.rate) / 30.0f);
        now[TRIANGLE].level = chip.triangle.on ? 100 : 0;
        const auto drum = [](status::Channel& c, const DrumHit& hit) {
            if (hit.sound->program >= 0) c.program = static_cast<uint8_t>(hit.sound->program);
            else c.drum = static_cast<uint8_t>(hit.sound->key);
        };
        const double time = synth.arranger.now();
        if (const DrumHit* hit = synth.arranger.noise()) drum(now[MELODIC_VOICES], *hit), now[MELODIC_VOICES].level = percent(static_cast<float>(chip.noise.volume) / 15.0f);
        if (const DrumHit& hit = synth.arranger.sampleHit; hit.sound) {
            drum(now[MELODIC_VOICES + 1], hit);
            now[MELODIC_VOICES + 1].level = percent(hit.amplitude * std::max(0.0f, 1.0f - static_cast<float>(time - hit.start) / hit.sound->seconds()));
        }
        status::Frame& f = s.frames[static_cast<size_t>(lastFrame % status::FRAMES)];
        f.at = -1; // okno nie moze trafic na zapis w polowie
        for (size_t i = 0; i < status::CHANNELS; i++) {
            uint64_t bits = 0;
            std::memcpy(&bits, &now[i], sizeof now[i]);
            f.channels[i] = bits;
        }
        f.at = at;
    }

    void report(status::Slot& s) {
        s.known = announcedSong(synth.arranger.router.vrc6).has_value();
        s.origin = clock.startsAt();
        s.end = clock.position();
        s.beat = GetTickCount64();
    }

    // Zmiana z okna: host zapisuje ja jak kazda automatyzacje.
    void edited(int32_t index, float value) {
        host(&effect, vst2::HOST_BEGIN_EDIT, index, 0, nullptr, 0.0f);
        setParameter(index, value);
        host(&effect, vst2::HOST_AUTOMATE, index, 0, nullptr, settings.get(index));
        host(&effect, vst2::HOST_END_EDIT, index, 0, nullptr, 0.0f);
    }

    static intptr_t text(void* ptr, const char* value, size_t size) {
        std::snprintf(static_cast<char*>(ptr), size, "%s", value);
        return 1;
    }

    intptr_t dispatch(int32_t op, int32_t index, intptr_t value, void* ptr, float opt) {
        using namespace vst2;
        switch (op) {
        case SET_SAMPLE_RATE:
            if (opt >= 8000.0f)
                setSampleRate(opt);
            pending.clear();
            return 1;
        case MAINS_CHANGED:
            pending.clear();
            synth.reset();
            clock.restart();
            lastFrame = -1;
            if (reporter == this)
                if (status::Slot* s = status::board().own())
                    for (status::Frame& f : s->frames) f.at = -1;
            return 1;
        case EDIT_GET_RECT:
            rect = {0, 0, static_cast<int16_t>(window().height()), static_cast<int16_t>(window().width())};
            *static_cast<EditorRect**>(ptr) = &rect;
            return 1;
        case EDIT_OPEN: return window().open(static_cast<HWND>(ptr));
        case EDIT_CLOSE: editor.reset(); return 1;
        case GET_CHUNK: {
            const auto& data = settings.save();
            *static_cast<const void**>(ptr) = data.data();
            return static_cast<intptr_t>(data.size());
        }
        case SET_CHUNK: {
            const bool read = settings.load(ptr, value > 0 ? static_cast<size_t>(value) : 0);
            if (editor) editor->refresh();
            return read;
        }
        case PROCESS_EVENTS: queue(*static_cast<const Events*>(ptr)); return 1;
        case GET_PLUG_CATEGORY: return CATEGORY_SYNTH;
        case GET_EFFECT_NAME:
        case GET_PRODUCT_STRING: return text(ptr, "NES VRC6", 32);
        case GET_VENDOR_STRING: return text(ptr, "hakerg", 32);
        case GET_VENDOR_VERSION: return VERSION;
        case GET_VST_VERSION: return 2400;
        case GET_PROGRAM_NAME:
        case GET_PROGRAM_NAME_INDEXED: return text(ptr, "Default", 24);
        case GET_PARAM_NAME: return Settings::valid(index) ? text(ptr, Settings::INFO[static_cast<size_t>(index)].name, 8) : 0;
        case GET_PARAM_LABEL: return Settings::valid(index) ? text(ptr, Settings::INFO[static_cast<size_t>(index)].unit, 8) : 0;
        case GET_PARAM_DISPLAY: return Settings::valid(index) ? text(ptr, settings.text(index).c_str(), 8) : 0;
        case CAN_BE_AUTOMATED: return Settings::valid(index);
        case GET_TAIL_SIZE: return 1; // brak ogona
        case CAN_DO: {
            const char* what = static_cast<const char*>(ptr);
            return !std::strcmp(what, "receiveVstMidiEvent") || !std::strcmp(what, "receiveVstEvents") ? 1 : 0;
        }
        default: return 0;
        }
    }

    Editor& window() {
        if (!editor) editor = std::make_unique<Editor>(settings, [this](int32_t index, float value) { edited(index, value); });
        return *editor;
    }

    void queue(const vst2::Events& events) {
        heard |= events.count > 0;
        for (int32_t i = 0; i < events.count; i++) {
            const vst2::Event* e = events.events[i];
            if (e->type == vst2::MIDI_EVENT) {
                const auto* m = reinterpret_cast<const vst2::MidiEvent*>(e);
                pending.push_back({e->deltaFrames, {m->data[0], m->data[1], m->data[2]}, {}});
            } else if (e->type == vst2::SYSEX_EVENT) {
                const auto* s = reinterpret_cast<const vst2::SysexEvent*>(e);
                if (s->dump && s->dumpBytes > 0)
                    pending.push_back({e->deltaFrames, {0xF0, 0, 0}, {s->dump, s->dump + s->dumpBytes}});
            }
        }
        std::ranges::stable_sort(pending, {}, &Pending::frame);
    }

    void process(float** out, int32_t frames, bool accumulate) {
        if (frames <= 0)
            return;
        mono.resize(static_cast<size_t>(frames));
        synth.gain = settings.get(Settings::Volume) * MAX_GAIN;
        synth.arranger.detune = settings.on(Settings::Detune);
        synth.arranger.setVrc6(settings.on(Settings::Vrc6));
        if (knownFor != settings.on(Settings::Vrc6)) { // dopiero przed graniem, bo host najpierw tworzy wtyczke, a potem przywraca jej ustawienia
            knownFor = settings.on(Settings::Vrc6);
            synth.arranger.song = announcedSong(*knownFor).value_or(SongFacts{});
        }
        size_t next = 0;
        status::Slot* const s = slot();
        int tickAt = 0;
        synth.render(mono.data(), frames, [&](int frame) {
            for (; next < pending.size() && pending[next].frame <= frame; next++)
                deliver(pending[next]);
            tickAt = frame;
        }, [&](const ChipState& chip) {
            if (s) record(*s, chip, clock.position() + static_cast<int64_t>(tickAt * 1000.0 / sampleRate));
        });
        // Zdarzenia po ostatnim takcie bloku czekaja na pierwszy takt nastepnego.
        pending.erase(pending.begin(), pending.begin() + static_cast<ptrdiff_t>(next));
        for (Pending& p : pending)
            p.frame -= frames;
        for (int c = 0; c < 2; c++)
            for (size_t i = 0; i < mono.size(); i++)
                out[c][i] = accumulate ? out[c][i] + mono[i] : mono[i];
        clock.rendered(static_cast<int64_t>(GetTickCount64()), frames * 1000.0 / sampleRate);
        if (s) report(*s);
    }

    void deliver(const Pending& p) {
        if (p.sysex.empty())
            synth.midiMessage(p.data[0], p.data[1], p.data[2]);
        else
            synth.sysEx(p.sysex);
    }

    static inline std::atomic<Plugin*> reporter = nullptr;

    vst2::HostCallback host;
    Settings settings;
    std::unique_ptr<Editor> editor;
    vst2::EditorRect rect{};
    Synth synth;
    double sampleRate = 44100.0;
    bool heard = false;
    std::optional<bool> knownFor; // ustawienie VRC6, dla ktorego znamy utwor
    status::Clock clock;
    int64_t lastFrame = -1;
    std::vector<Pending> pending;
    std::vector<float> mono;
};

extern "C" vst2::Effect* __cdecl VSTPluginMain(vst2::HostCallback host) {
    if (!host || host(nullptr, vst2::HOST_VERSION, 0, 0, nullptr, 0.0f) == 0)
        return nullptr;
    try {
        return &(new Plugin(host))->effect;
    } catch (...) {
        return nullptr;
    }
}
