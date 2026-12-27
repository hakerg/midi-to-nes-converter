#pragma once
#include <cstdint>

// Minimalny opis binarnego interfejsu VST 2.4, napisany od zera na podstawie publicznie znanego
// ukladu struktur (SDK Steinberga nie jest juz rozpowszechniane, wiec go tu nie ma).
// Zawiera tylko to, czego potrzebuje instrument bez edytora.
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

enum Flags : int32_t { CAN_REPLACING = 1 << 4, IS_SYNTH = 1 << 8 };

enum Opcode : int32_t {
    OPEN = 0, CLOSE = 1, SET_PROGRAM = 2, GET_PROGRAM = 3, GET_PROGRAM_NAME = 5,
    GET_PARAM_LABEL = 6, GET_PARAM_DISPLAY = 7, GET_PARAM_NAME = 8,
    SET_SAMPLE_RATE = 10, SET_BLOCK_SIZE = 11, MAINS_CHANGED = 12,
    PROCESS_EVENTS = 25, CAN_BE_AUTOMATED = 26, GET_PROGRAM_NAME_INDEXED = 29,
    GET_PLUG_CATEGORY = 35, GET_EFFECT_NAME = 45, GET_VENDOR_STRING = 47, GET_PRODUCT_STRING = 48,
    GET_VENDOR_VERSION = 49, CAN_DO = 51, GET_TAIL_SIZE = 52, GET_VST_VERSION = 58,
};
inline constexpr int32_t CATEGORY_SYNTH = 2;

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
