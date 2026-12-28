#include "../Synth.h"
#include "../router/SongPlans.h"
#include "Vst2.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

// Przerobione foo_midi podaje w zmiennej srodowiskowej hosta sciezke granego pliku. Jeden proces hosta gra jeden utwor,
// wiec jego planu szukamy raz, w pliku NesVrc6.plans obok wtyczki. Bez planu graja ustawienia domyslne.
static const std::optional<ScoreParams>& songPlan() {
    static const std::optional<ScoreParams> plan = []() -> std::optional<ScoreParams> {
        const wchar_t* song = _wgetenv(L"FOO_MIDI_FILE");
        HMODULE self = nullptr;
        wchar_t dll[4096];
        if (!song || !*song || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&songPlan), &self))
            return std::nullopt;
        const DWORD length = GetModuleFileNameW(self, dll, static_cast<DWORD>(std::size(dll)));
        if (length == 0 || length == std::size(dll))
            return std::nullopt;
        try {
            return songplans::find(std::filesystem::path(dll).replace_extension(L".plans"), song);
        } catch (...) {
            return std::nullopt;
        }
    }();
    return plan;
}

// Host foo_midi (vsthost64.exe) tworzy trzy instancje, po jednej na port MIDI, podaje bloki po 4096
// probek i przekazuje zdarzenia z polozeniem w bloku (deltaFrames). Plugin sam dzieli blok.
class Plugin {
public:
    explicit Plugin() {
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
        effect.setParameter = [](vst2::Effect* e, int32_t index, float value) {
            if (index == 0)
                self(e)->volume = std::clamp(value, 0.0f, 1.0f);
        };
        effect.getParameter = [](vst2::Effect* e, int32_t index) { return index == 0 ? self(e)->volume : 0.0f; };
        effect.numPrograms = 1;
        effect.numParams = 1;
        effect.numOutputs = 2;
        effect.flags = vst2::CAN_REPLACING | vst2::IS_SYNTH;
        effect.ioRatio = 1.0f;
        effect.object = this;
        effect.uniqueId = 'N' << 24 | 'V' << 16 | 'r' << 8 | '6';
        effect.version = VERSION;
        if (songPlan())
            synth.arranger.router.score = *songPlan();
        setSampleRate(44100.0);
    }

    vst2::Effect effect{};

private:
    static constexpr int32_t VERSION = 1000;
    static constexpr float MAX_GAIN = 1.4f; // przy polowie skali najglosniejszy utwor korpusu ma szczyt 0.76

    struct Pending {
        int32_t frame;
        unsigned char data[3];
        std::vector<uint8_t> sysex;
    };

    static Plugin* self(vst2::Effect* e) { return static_cast<Plugin*>(e->object); }

    void setSampleRate(double rate) {
        synth.init(rate);
        effect.initialDelay = static_cast<int32_t>(std::lround(Synth::latencySeconds() * rate)); // host moze je wyrownac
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
            return 1;
        case PROCESS_EVENTS: queue(*static_cast<const Events*>(ptr)); return 1;
        case GET_PLUG_CATEGORY: return CATEGORY_SYNTH;
        case GET_EFFECT_NAME:
        case GET_PRODUCT_STRING: return text(ptr, "NES VRC6", 32);
        case GET_VENDOR_STRING: return text(ptr, "hakerg", 32);
        case GET_VENDOR_VERSION: return VERSION;
        case GET_VST_VERSION: return 2400;
        case GET_PROGRAM_NAME:
        case GET_PROGRAM_NAME_INDEXED: return text(ptr, "Default", 24);
        case GET_PARAM_NAME: return index == 0 ? text(ptr, "Volume", 8) : 0;
        case GET_PARAM_LABEL: return index == 0 ? text(ptr, "%", 8) : 0;
        case GET_PARAM_DISPLAY:
            if (index == 0)
                std::snprintf(static_cast<char*>(ptr), 8, "%d", static_cast<int>(volume * 100.0f + 0.5f));
            return index == 0;
        case CAN_BE_AUTOMATED: return index == 0;
        case GET_TAIL_SIZE: return 1; // brak ogona
        case CAN_DO: {
            const char* what = static_cast<const char*>(ptr);
            return !std::strcmp(what, "receiveVstMidiEvent") || !std::strcmp(what, "receiveVstEvents") ? 1 : 0;
        }
        default: (void)value; return 0;
        }
    }

    void queue(const vst2::Events& events) {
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
        synth.gain = volume * MAX_GAIN;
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
    }

    void deliver(const Pending& p) {
        if (p.sysex.empty())
            synth.midiMessage(p.data[0], p.data[1], p.data[2]);
        else
            synth.sysEx(p.sysex);
    }

    Synth synth;
    float volume = 0.5f;
    std::vector<Pending> pending;
    std::vector<float> mono;
};

extern "C" vst2::Effect* __cdecl VSTPluginMain(vst2::HostCallback host) {
    if (!host || host(nullptr, 1 /* audioMasterVersion */, 0, 0, nullptr, 0.0f) == 0)
        return nullptr;
    try {
        return &(new Plugin())->effect;
    } catch (...) {
        return nullptr;
    }
}
