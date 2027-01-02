// Komponent foobara: gra pliki MIDI przez konwerter NesVrc6Export. Sam nic nie liczy, tylko uruchamia program wskazany w ustawieniach,
// domyslnie ten, ktory lezy obok niego, a z build.ps1 -Develop ten z folderu build: po przebudowaniu konwertera foobar od razu gra nowa wersja.
#include <SDK/foobar2000.h>
#include <string>
#include <vector>
#include "converter.h" // z build.ps1: CONVERTER z -Develop, inaczej nic

extern "C" IMAGE_DOS_HEADER __ImageBase;

#undef min
#undef max

DECLARE_COMPONENT_VERSION("NES VRC6 MIDI player", "3.3", "Plays MIDI files through NesVrc6Export, as an NES with the VRC6 chip.")
VALIDATE_COMPONENT_FILENAME("foo_nesvrc6.dll")

static std::string defaultConverter() {
#ifdef CONVERTER
    return "\"" CONVERTER "\"";
#else
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), path, MAX_PATH);
    const std::wstring here(path);
    return "\"" + std::string(pfc::stringcvt::string_utf8_from_wide((here.substr(0, here.rfind(L'\\') + 1) + L"NesVrc6Export.exe").c_str()).get_ptr()) + "\"";
#endif
}
static const GUID SETTING = {0x5f0c1b7f, 0x2d43, 0x4c19, {0x9a, 0x61, 0x3e, 0x8d, 0x27, 0xb4, 0x50, 0xc2}};
static advconfig_string_factory converter("NES VRC6 MIDI player: converter and its options", "foo_nesvrc6.converter", SETTING, advconfig_branch::guid_branch_decoding, 0, defaultConverter().c_str());

// Podaje programowi utwor na wejscie i zwraca wszystko, co napisal. Najpierw program czyta caly utwor, dopiero potem pisze.
static std::vector<uint8_t> convert(const std::vector<uint8_t>& song, const char* options, abort_callback& abort) {
    pfc::string8 command;
    converter.get(command);
    command << " " << options;
    std::wstring line = pfc::stringcvt::string_wide_from_utf8(command).get_ptr();

    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr;
    CreatePipe(&inRead, &inWrite, &inherit, 1 << 16);
    CreatePipe(&outRead, &outWrite, &inherit, 1 << 20);
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof start, start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdInput = inRead, start.StartupInfo.hStdOutput = outWrite;
    // Dziedziczy tylko te dwa uchwyty: foobar uruchamia kilka konwersji naraz, a cudzy uchwyt nie pozwolilby im sie skonczyc.
    HANDLE handles[] = {inRead, outWrite};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<uint8_t> attributes(size);
    start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &size);
    UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof handles, nullptr, nullptr);
    PROCESS_INFORMATION process{};
    const bool started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &start.StartupInfo, &process);
    DeleteProcThreadAttributeList(start.lpAttributeList);
    CloseHandle(inRead), CloseHandle(outWrite);

    std::vector<uint8_t> out;
    DWORD n = 0;
    if (started) {
        for (size_t at = 0; at < song.size() && WriteFile(inWrite, song.data() + at, static_cast<DWORD>(std::min<size_t>(song.size() - at, 1 << 16)), &n, nullptr); at += n) {}
        CloseHandle(inWrite), inWrite = nullptr;
        std::vector<uint8_t> part(1 << 20);
        while (!abort.is_aborting() && ReadFile(outRead, part.data(), static_cast<DWORD>(part.size()), &n, nullptr) && n) out.insert(out.end(), part.begin(), part.begin() + n);
        if (abort.is_aborting()) TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hProcess), CloseHandle(process.hThread);
    }
    if (inWrite) CloseHandle(inWrite);
    CloseHandle(outRead);
    abort.check();
    if (!started) throw exception_io_data((std::string("Cannot start the converter: ") + command.c_str()).c_str());
    if (out.empty()) throw exception_io_data("The converter cannot play this file");
    return out;
}

class NesInput : public input_stubs {
public:
    void open(service_ptr_t<file> hint, const char* path, t_input_open_reason reason, abort_callback& abort) {
        if (reason == input_open_info_write) throw exception_tagging_unsupported();
        source = hint;
        input_open_file_helper(source, path, reason, abort);
        song.resize(pfc::downcast_guarded<size_t>(source->get_size_ex(abort)));
        source->read_object(song.data(), song.size(), abort);
    }
    void get_info(file_info& info, abort_callback& abort) {
        const auto text = convert(song, "--length", abort);
        info.set_length(pfc::string_to_float(reinterpret_cast<const char*>(text.data()), text.size()));
        info.info_set_int("samplerate", RATE);
        info.info_set_int("channels", 1);
        info.info_set("encoding", "synthesized");
        info.info_set("codec", "MIDI (NES VRC6)");
    }
    t_filestats2 get_stats2(unsigned flags, abort_callback& abort) { return source->get_stats2_(flags, abort); }
    t_filestats get_file_stats(abort_callback& abort) { return source->get_stats(abort); }

    void decode_initialize(unsigned, abort_callback& abort) {
        sound = convert(song, ("--pipe --sample-rate " + std::to_string(RATE)).c_str(), abort);
        at = HEADER;
    }
    bool decode_run(audio_chunk& chunk, abort_callback&) {
        const size_t n = std::min<size_t>((sound.size() - std::min(at, sound.size())) / FRAME, 4096);
        if (!n) return false;
        chunk.set_data_fixedpoint(sound.data() + at, n * FRAME, RATE, 1, 24, audio_chunk::channel_config_mono);
        at += n * FRAME;
        return true;
    }
    void decode_seek(double seconds, abort_callback&) { at = HEADER + static_cast<size_t>(audio_math::time_to_samples(seconds, RATE)) * FRAME; }
    bool decode_can_seek() { return true; }
    bool decode_get_dynamic_info(file_info&, double&) { return false; }
    bool decode_get_dynamic_info_track(file_info&, double&) { return false; }
    void decode_on_idle(abort_callback&) {}
    void retag(const file_info&, abort_callback&) { throw exception_tagging_unsupported(); }
    void remove_tags(abort_callback&) { throw exception_tagging_unsupported(); }

    static bool g_is_our_content_type(const char*) { return false; }
    static bool g_is_our_path(const char*, const char* extension) {
        for (const char* e : {"mid", "midi", "kar", "rmi"})
            if (stricmp_utf8(extension, e) == 0) return true;
        return false;
    }
    static const char* g_get_name() { return "NES VRC6 MIDI player"; }
    static GUID g_get_guid() { return {0x8b1f6a02, 0x73de, 0x4f5c, {0xb0, 0x4e, 0x19, 0xc6, 0x5a, 0xe3, 0x7d, 0x94}}; }

private:
    static constexpr unsigned RATE = 48000;
    static constexpr size_t HEADER = 44, FRAME = 3; // WAV: 24 bity, mono
    service_ptr_t<file> source;
    std::vector<uint8_t> song, sound;
    size_t at = 0;
};

static input_singletrack_factory_t<NesInput> factory;
DECLARE_FILE_TYPE("MIDI files", "*.MID;*.MIDI;*.KAR;*.RMI");
