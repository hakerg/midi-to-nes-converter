#include "../Synth.h"
#include "Editor.h"
#include "Settings.h"
#include "Status.h"
#include "Vst2.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

// Przerobione foo_midi podaje w zmiennej srodowiskowej hosta sciezke granego pliku. Jeden proces hosta gra jeden utwor,
// wiec wystarczy ulozyc go raz, dla wszystkich instancji.
// Bez sciezki albo przy innym formacie wtyczka uklada kanaly na biezaco.
struct Announced {
    Arranger::Song song;
    status::State state = status::State::NoPath;
    uint32_t milliseconds = 0, notes = 0, placed = 0;
};
static const std::wstring& announcedPath() {
    static const std::wstring path = [] {
        const wchar_t* p = _wgetenv(L"FOO_MIDI_FILE");
        return std::wstring(p ? p : L"");
    }();
    return path;
}
static const Announced& analysedSong(bool vrc6) {
    static const auto analyse = [](bool vrc6) {
        Announced a;
        a.song.vrc6 = vrc6;
        if (announcedPath().empty())
            return a;
        status::Slot* slot = status::board().own();
        if (slot) slot->state = status::State::Analysing;
        const auto begin = std::chrono::steady_clock::now();
        try {
            a.song = Arranger::Song(MidiFile(announcedPath()), vrc6);
            a.state = a.song.arrangement ? status::State::Arranged : status::State::SeveralPorts;
        } catch (...) {
            a.song = Arranger::Song(vrc6);
            a.state = status::State::Unreadable;
        }
        a.milliseconds = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count());
        if (a.song.arrangement) {
            const auto& notes = a.song.arrangement->notes;
            a.notes = static_cast<uint32_t>(notes.size());
            a.placed = static_cast<uint32_t>(std::ranges::count_if(notes, [](const auto& n) { return n.voice >= 0; }));
        }
        return a;
    };
    if (vrc6) {
        static const Announced full = analyse(true);
        return full;
    }
    static const Announced plain = analyse(false);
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
    static constexpr int32_t VERSION = 1100;
    static constexpr float MAX_GAIN = 1.4f; // przy polowie skali najglosniejszy utwor korpusu ma szczyt 0.76

    struct Pending {
        int32_t frame;
        unsigned char data[3];
        std::vector<uint8_t> sysex;
    };

    static Plugin* self(vst2::Effect* e) { return static_cast<Plugin*>(e->object); }

    void setSampleRate(double rate) {
        sampleRate = rate;
        synth.init(rate);
        reportDelay();
    }

    void setParameter(int32_t index, float value) {
        if (!Settings::valid(index)) return;
        settings.set(index, value);
        reportDelay();
        if (editor) editor->refresh();
    }

    // Aranzacja calego utworu zna przyszlosc bez czekania.
    double delaySeconds() const { return arranged && settings.on(Settings::Instant) ? 0.0 : settings.amount(Settings::Delay) / 1000.0; }

    void reportDelay() { // host moze wyrownac opoznienie
        const auto delay = static_cast<int32_t>(std::lround(delaySeconds() * sampleRate));
        if (delay == effect.initialDelay) return;
        effect.initialDelay = delay;
        if (ready) host(&effect, vst2::HOST_IO_CHANGED, 0, 0, nullptr, 0.0f);
    }

    // Dopiero przed graniem, bo host najpierw tworzy wtyczke, a potem przywraca jej ustawienia.
    void prepare() {
        const bool analyse = settings.on(Settings::Analyse);
        const bool vrc6 = settings.on(Settings::Vrc6);
        const Announced* found = analyse ? &analysedSong(vrc6) : nullptr;
        synth.arranger.setSong(found ? found->song : Arranger::Song(vrc6));
        arranged = found && found->song.arrangement;
        state = found ? found->state : status::State::Off;
        if (status::Slot* slot = found ? status::board().own() : nullptr) {
            slot->milliseconds = found->milliseconds;
            slot->notes = found->notes;
            slot->placed = found->placed;
        }
        prepared = true;
        busy = {};
        reported = 0;
        reportDelay();
    }

    // O stanie mowi jedna instancja procesu: ta, ktora pierwsza dostala nuty.
    void report(int32_t count) {
        Plugin* nobody = nullptr;
        if (reporter != this && (!heard || !reporter.compare_exchange_strong(nobody, this))) return;
        status::Slot* slot = status::board().own();
        if (!slot) return;
        reported += count;
        for (size_t i = 0; i < status::CHANNELS; i++) {
            const bool plays = i < MELODIC_VOICES ? synth.arranger.voices[i].amplitude > 0.0f : i == MELODIC_VOICES ? synth.arranger.noise() != nullptr : synth.arranger.sampleHit.sound.has_value();
            busy[i] += plays ? count : 0;
            slot->busy[i] = static_cast<float>(static_cast<double>(busy[i]) / static_cast<double>(reported));
        }
        if (slot->state != state) {
            const std::wstring& path = announcedPath();
            const size_t name = path.find_last_of(L"\\/");
            std::swprintf(slot->file, std::size(slot->file), L"%ls", path.substr(name == std::wstring::npos ? 0 : name + 1).substr(0, std::size(slot->file) - 1).c_str());
        }
        slot->delay = static_cast<uint32_t>(std::lround(synth.latencySeconds() * 1000.0));
        slot->planned = static_cast<uint32_t>(synth.arranger.router.planned);
        slot->guessed = static_cast<uint32_t>(synth.arranger.router.guessed);
        slot->beat = GetTickCount64();
        slot->state = state;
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
            if (value) prepare();
            ready = true;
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
            reportDelay();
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
        case CAN_BE_AUTOMATED: return Settings::valid(index) && index != Settings::Analyse && index != Settings::Vrc6; // dzialaja od nastepnego utworu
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
        if (!prepared) prepare(); // host, ktory nie wlacza wtyczki przed graniem
        synth.gain = settings.get(Settings::Volume) * MAX_GAIN;
        synth.arranger.detune = settings.on(Settings::Detune) ? std::optional<float>{} : 0.0f;
        synth.setLatency(delaySeconds());
        size_t next = 0;
        synth.render(mono.data(), frames, [&](int frame) {
            for (; next < pending.size() && pending[next].frame <= frame; next++)
                deliver(pending[next]);
        });
        // Zdarzenia po ostatnim takcie bloku czekaja na pierwszy takt nastepnego.
        pending.erase(pending.begin(), pending.begin() + static_cast<ptrdiff_t>(next));
        for (Pending& p : pending)
            p.frame -= frames;
        for (int c = 0; c < 2; c++)
            for (size_t i = 0; i < mono.size(); i++)
                out[c][i] = accumulate ? out[c][i] + mono[i] : mono[i];
        report(frames);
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
    bool ready = false, prepared = false, arranged = false, heard = false;
    status::State state = status::State::Idle;
    std::array<int64_t, status::CHANNELS> busy{};
    int64_t reported = 0;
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
