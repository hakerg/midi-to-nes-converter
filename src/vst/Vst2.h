#pragma once
#include <cstdint>

// Minimalny opis binarnego interfejsu VST 2.4, napisany od zera na podstawie publicznie znanego
// ukladu struktur (SDK Steinberga nie jest juz rozpowszechniane, wiec go tu nie ma).
// Zawiera tylko to, czego uzywa ta wtyczka.
namespace vst2 {

struct Effect;
using HostCallback = intptr_t(__cdecl*)(Effect*, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt);

struct Effect {
    int32_t magic; // 'VstP'
    intptr_t(__cdecl* dispatcher)(Effect*, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt);
    void(__cdecl* process)(Effect*, float** in, float** out, int32_t frames); // przestarzale: dodaje do wyjscia
    void(__cdecl* setParameter)(Effect*, int32_t index, float value);
    float(__cdecl* getParameter)(Effect*, int32_t index);
    int32_t numPrograms, numParams, numInputs, numOutputs, flags;
    intptr_t hostReserved1, hostReserved2;
    int32_t initialDelay, realQualities, offQualities;
    float ioRatio;
    void* object;
    void* user;
    int32_t uniqueId, version;
    void(__cdecl* processReplacing)(Effect*, float** in, float** out, int32_t frames);
    void(__cdecl* processDoubleReplacing)(Effect*, double** in, double** out, int32_t frames);
    char future[56];
};
static_assert(sizeof(void*) != 8 || sizeof(Effect) == 192);

enum Flags : int32_t { HAS_EDITOR = 1 << 0, CAN_REPLACING = 1 << 4, PROGRAM_CHUNKS = 1 << 5, IS_SYNTH = 1 << 8 };

enum Opcode : int32_t {
    OPEN = 0, CLOSE = 1, SET_PROGRAM = 2, GET_PROGRAM = 3, GET_PROGRAM_NAME = 5,
    GET_PARAM_LABEL = 6, GET_PARAM_DISPLAY = 7, GET_PARAM_NAME = 8,
    SET_SAMPLE_RATE = 10, SET_BLOCK_SIZE = 11, MAINS_CHANGED = 12,
    EDIT_GET_RECT = 13, EDIT_OPEN = 14, EDIT_CLOSE = 15, EDIT_IDLE = 19, GET_CHUNK = 23, SET_CHUNK = 24,
    PROCESS_EVENTS = 25, CAN_BE_AUTOMATED = 26, GET_PROGRAM_NAME_INDEXED = 29,
    GET_PLUG_CATEGORY = 35, GET_EFFECT_NAME = 45, GET_VENDOR_STRING = 47, GET_PRODUCT_STRING = 48,
    GET_VENDOR_VERSION = 49, CAN_DO = 51, GET_TAIL_SIZE = 52, GET_VST_VERSION = 58,
};
enum HostOpcode : int32_t { HOST_AUTOMATE = 0, HOST_VERSION = 1, HOST_IO_CHANGED = 13, HOST_BEGIN_EDIT = 43, HOST_END_EDIT = 44 };
inline constexpr int32_t CATEGORY_SYNTH = 2;

struct EditorRect { int16_t top, left, bottom, right; };

enum EventType : int32_t { MIDI_EVENT = 1, SYSEX_EVENT = 6 };
struct Event { // wspolny naglowek
    int32_t type, byteSize, deltaFrames, flags;
};
struct MidiEvent {
    Event header;
    int32_t noteLength, noteOffset;
    unsigned char data[4];
    char detune, noteOffVelocity, reserved1, reserved2;
};
struct SysexEvent {
    Event header;
    int32_t dumpBytes;
    intptr_t reserved1;
    unsigned char* dump;
    intptr_t reserved2;
};
struct Events {
    int32_t count;
    intptr_t reserved;
    Event* events[2]; // w rzeczywistosci `count` wskaznikow
};

} // namespace vst2
