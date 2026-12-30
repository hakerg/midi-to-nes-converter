// Wtyczka widziana oczami hosta: parametry, zapis ustawien, opoznienie i okno (ukryte).
// Uzycie: plugin_test <NesVrc6.dll> [utwor.mid [obraz.bmp]]
#include "../src/vst/Settings.h"
#include "../src/vst/Vst2.h"
#include "../src/midi/MidiFile.h"
#include <windows.h>
#include <iostream>
#include <memory>

static int failures = 0;
static float automated[Settings::COUNT];
static void check(bool ok, const char* what) {
    if (!ok) std::cout << "NIEUDANE: " << what << "\n", failures++;
}
static intptr_t __cdecl hostCallback(vst2::Effect*, int32_t op, int32_t index, intptr_t, void*, float value) {
    if (op == vst2::HOST_AUTOMATE && Settings::valid(index)) automated[index] = value;
    return op == vst2::HOST_VERSION ? 2400 : 0;
}

struct Plugin {
    vst2::Effect* e;
    explicit Plugin(HMODULE dll) {
        const auto entry = reinterpret_cast<vst2::Effect*(__cdecl*)(vst2::HostCallback)>(reinterpret_cast<void*>(GetProcAddress(dll, "VSTPluginMain")));
        e = entry(hostCallback);
        call(vst2::OPEN);
    }
    ~Plugin() { call(vst2::CLOSE); }
    intptr_t call(int32_t op, int32_t index = 0, intptr_t value = 0, void* ptr = nullptr, float opt = 0.0f) const { return e->dispatcher(e, op, index, value, ptr, opt); }
    void start() const {
        call(vst2::SET_SAMPLE_RATE, 0, 0, nullptr, 44100.0f);
        call(vst2::MAINS_CHANGED, 0, 1);
    }
    void send(uint8_t a, uint8_t b, uint8_t c, int32_t frame) const {
        vst2::MidiEvent m{};
        m.header = {vst2::MIDI_EVENT, sizeof m, frame, 0};
        m.data[0] = a, m.data[1] = b, m.data[2] = c;
        vst2::Events list{1, 0, {&m.header, nullptr}};
        call(vst2::PROCESS_EVENTS, 0, 0, &list);
    }
    std::vector<float> render(int32_t frames) const {
        std::vector<float> left(static_cast<size_t>(frames)), right(left.size());
        float* out[2] = {left.data(), right.data()};
        e->processReplacing(e, nullptr, out, frames);
        return left;
    }
};

static size_t onset(const std::vector<float>& x) { // pierwsza probka dzwieku
    size_t i = 0;
    while (i < x.size() && std::abs(x[i]) < 0.01f) i++;
    return i;
}

static void saveBitmap(HWND window, const vst2::EditorRect& r, const wchar_t* path) {
    BITMAPINFO info{};
    info.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = r.right, .biHeight = r.bottom, .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB, .biSizeImage = 0,
                      .biXPelsPerMeter = 0, .biYPelsPerMeter = 0, .biClrUsed = 0, .biClrImportant = 0};
    void* bits = nullptr;
    const HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    const HGDIOBJ old = SelectObject(dc, bitmap);
    SendMessageW(window, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    GdiFlush();
    const DWORD size = static_cast<DWORD>(r.right) * static_cast<DWORD>(r.bottom) * 4;
    size_t colours = 0;
    for (DWORD i = 4; i < size / 4; i++) colours += static_cast<const uint32_t*>(bits)[i] != static_cast<const uint32_t*>(bits)[i - 1];
    check(colours > 500, "okno jest puste");
    if (path) {
        std::ofstream f(std::filesystem::path(path), std::ios::binary);
        BITMAPFILEHEADER h{};
        h.bfType = 0x4D42;
        h.bfOffBits = sizeof h + sizeof(BITMAPINFOHEADER);
        h.bfSize = h.bfOffBits + size;
        f.write(reinterpret_cast<const char*>(&h), sizeof h);
        f.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(BITMAPINFOHEADER));
        f.write(static_cast<const char*>(bits), size);
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 2;
    const HMODULE dll = LoadLibraryW(argv[1]);
    if (!dll) return std::cout << "nie da sie wczytac wtyczki\n", 2;

    { // zapis ustawien
        Plugin a(dll), b(dll);
        check(a.e->numParams == Settings::COUNT && (a.e->flags & vst2::HAS_EDITOR), "opis wtyczki");
        for (int i = 0; i < a.e->numParams; i++) {
            char name[64] = {}, value[64] = {};
            check(a.call(vst2::GET_PARAM_NAME, i, 0, name) && a.call(vst2::GET_PARAM_DISPLAY, i, 0, value) && name[0] && value[0], "nazwa i wartosc parametru");
            a.e->setParameter(a.e, i, 0.1f * static_cast<float>(i + 1));
        }
        void* chunk = nullptr;
        const intptr_t size = a.call(vst2::GET_CHUNK, 0, 0, &chunk);
        std::vector<uint8_t> copy(static_cast<uint8_t*>(chunk), static_cast<uint8_t*>(chunk) + size);
        for (intptr_t k = 0; k < size; k++) b.call(vst2::SET_CHUNK, 0, k, copy.data()); // urwany zapis nie moze zaszkodzic
        b.call(vst2::SET_CHUNK, 0, size, copy.data());
        for (int i = 0; i < a.e->numParams; i++) check(a.e->getParameter(a.e, i) == b.e->getParameter(b.e, i), "ustawienia po zapisie");
        std::vector<uint8_t> foreign(copy.size(), 0xFF);
        check(!b.call(vst2::SET_CHUNK, 0, size, foreign.data()), "obcy zapis przyjety");
        b.e->setParameter(b.e, 99, 1.0f);
        b.e->setParameter(b.e, Settings::Volume, std::nanf(""));
        check(b.e->getParameter(b.e, 99) == 0.0f && b.e->getParameter(b.e, Settings::Volume) == 0.1f, "zle parametry");
    }
    // Zapisy z czasow, gdy byly tez opoznienie i analiza (6 parametrow); w "NVR6" Detune to centy, a najstarsze nie znaja VRC6.
    struct Old { const char* name; std::vector<float> values; float detune, vrc6; };
    for (const Old& old : {Old{"NVR6", {0.7f, 0.5f, 1.0f, 1.0f, 1.0f / 3.0f}, 1.0f, 1.0f}, Old{"NVR6", {0.7f, 0.5f, 1.0f, 1.0f, 0.0f}, 0.0f, 1.0f},
                           Old{"NVR7", {0.7f, 0.5f, 0.0f, 1.0f, 0.0f, 0.0f}, 0.0f, 0.0f}, Old{"NVR7", {0.7f, 0.5f, 0.0f, 0.0f, 1.0f, 1.0f}, 1.0f, 1.0f}}) {
        std::vector<uint8_t> data(8 + 4 * old.values.size());
        const auto count = static_cast<uint32_t>(old.values.size());
        std::memcpy(data.data(), old.name, 4);
        std::memcpy(data.data() + 4, &count, 4);
        std::memcpy(data.data() + 8, old.values.data(), 4 * old.values.size());
        Plugin a(dll);
        check(a.call(vst2::SET_CHUNK, 0, static_cast<intptr_t>(data.size()), data.data()) && a.e->getParameter(a.e, Settings::Volume) == 0.7f &&
                  a.e->getParameter(a.e, Settings::Detune) == old.detune && a.e->getParameter(a.e, Settings::Vrc6) == old.vrc6, "dawny zapis ustawien");
    }
    { // piec instrumentow: bez VRC6 slychac tylko dwa pulse, wiec jest ciszej
        float power[2] = {};
        for (const int on : {0, 1}) {
            Plugin a(dll);
            a.e->setParameter(a.e, Settings::Vrc6, static_cast<float>(on));
            a.start();
            for (uint8_t ch = 0; ch < 5; ch++) a.send(0xC0 | ch, ch == 4 ? 81 : 80, 0, 0), a.send(0x90 | ch, static_cast<uint8_t>(64 + ch * 4), 100, 0); // za wysoko na trojkat
            a.render(30000);
            for (const float x : a.render(44100)) power[on] += x * x;
            a.e->setParameter(a.e, Settings::Vrc6, 0.0f); // przelacznik dziala od razu
            a.render(44100);
            float after = 0.0f;
            for (const float x : a.render(44100)) after += x * x;
            check(on == 0 || after < power[1] / 1.5f, "VRC6 gra po wylaczeniu");
        }
        check(power[0] > 0.0f && power[1] > 1.5f * power[0], "przelacznik VRC6 nic nie zmienia");
    }
    for (const uint8_t key : {52, 57, 69}) { // ten sam dzwiek na dwoch kanalach dudni; od ok. 320 Hz krok timera ma ponad 5 centow, wiec oba stroja
        float swing[2] = {};
        for (const int on : {0, 1}) {
            Plugin a(dll);
            a.e->setParameter(a.e, Settings::Detune, static_cast<float>(on));
            a.start();
            for (const uint8_t channel : {0, 1}) a.send(0xC0 | channel, 80, 0, 0), a.send(0x90 | channel, key, 100, 0);
            a.render(22050);
            float low = 1e9f, high = 0.0f;
            for (int i = 0; i < 80; i++) {
                float power = 0.0f;
                for (const float x : a.render(1764)) power += x * x; // 40 ms
                low = std::min(low, power), high = std::max(high, power);
            }
            swing[on] = 10.0f * std::log10(high / low);
        }
        std::cout << "detune, klawisz " << int(key) << ": wahanie glosnosci " << swing[0] << " dB bez, " << swing[1] << " dB z\n";
        check(key < 64 ? swing[1] > swing[0] + 1.5f : swing[1] == swing[0], key < 64 ? "Detune nic nie zmienia" : "wysokie dzwieki nie stroja");
    }
    { // nuta brzmi od razu i cichnie po puszczeniu
        Plugin a(dll);
        a.start();
        a.send(0x90, 69, 100, 1000);
        const auto found = static_cast<int32_t>(onset(a.render(20000)));
        check(a.e->initialDelay == 0 && std::abs(found - 1000) < 600, "opoznienie");
        a.send(0x80, 69, 0, 0);
        a.render(100000);
        const auto rest = a.render(20000);
        check(*std::ranges::max_element(rest) < 0.001f, "nuta zawisla");
    }
    { // okno
        Plugin a(dll);
        if (argc > 2) {
            std::vector<MidiFileEvent> events = {{.seconds = 0.1, .status = 0x90, .d1 = 60, .d2 = 100, .sysex = {}}}; // wtyczka ma zniesc takze plik, ktory nie jest MIDI
            try { events = MidiFile(argv[2]).events; } catch (const std::exception&) {}
            a.start();
            size_t next = 0;
            for (int block = 0; block < 400; block++) {
                for (; next < events.size() && events[next].seconds * 44100.0 < (block + 1) * 4096.0; next++)
                    if (const auto& e = events[next]; e.status != 0xF0) a.send(e.status, e.d1, e.d2, std::max(0, static_cast<int32_t>(events[next].seconds * 44100.0) - block * 4096));
                a.render(4096);
            }
        }
        const HWND parent = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 600, 600, nullptr, nullptr, nullptr, nullptr);
        vst2::EditorRect* r = nullptr;
        check(a.call(vst2::EDIT_OPEN, 0, 0, parent) && a.call(vst2::EDIT_GET_RECT, 0, 0, &r) && r && r->right > 100, "okno sie nie otwiera");
        const HWND w = GetWindow(parent, GW_CHILD);
        check(w != nullptr, "brak okna");
        if (w && r) {
            const float scale = static_cast<float>(r->right) / 460.0f;
            const auto at = [&](int x, int y) { return MAKELPARAM(static_cast<int>(static_cast<float>(x) * scale), static_cast<int>(static_cast<float>(y) * scale)); };
            saveBitmap(w, *r, argc > 3 ? argv[3] : nullptr);
            SendMessageW(w, WM_LBUTTONDOWN, 0, at(150 + 165, 232)); // glosnosc 75%
            SendMessageW(w, WM_LBUTTONUP, 0, at(150 + 165, 232));
            check(std::abs(a.e->getParameter(a.e, Settings::Volume) - 0.75f) < 0.02f && automated[Settings::Volume] == a.e->getParameter(a.e, Settings::Volume), "suwak glosnosci");
            SendMessageW(w, WM_LBUTTONDBLCLK, 0, at(315, 232));
            SendMessageW(w, WM_LBUTTONUP, 0, at(315, 232));
            check(a.e->getParameter(a.e, Settings::Volume) == 0.5f, "wartosc domyslna");
            SendMessageW(w, WM_LBUTTONDOWN, 0, at(420, 268));
            check(a.e->getParameter(a.e, Settings::Vrc6) == 0.0f, "przelacznik VRC6");
            SendMessageW(w, WM_LBUTTONDOWN, 0, at(420, 304));
            check(a.e->getParameter(a.e, Settings::Detune) == 0.0f, "przelacznik Detune");
            SendMessageW(w, WM_KEYDOWN, VK_DOWN, 0); // z ostatniego wiersza na pierwszy
            SendMessageW(w, WM_KEYDOWN, VK_LEFT, 0);
            check(std::abs(a.e->getParameter(a.e, Settings::Volume) - 0.49f) < 1e-4f, "klawiatura");
            a.call(vst2::EDIT_CLOSE);
            check(!IsWindow(w), "okno zostalo");
        }
        check(a.call(vst2::EDIT_OPEN, 0, 0, parent), "ponowne otwarcie");
        DestroyWindow(parent); // bez EDIT_CLOSE
        a.call(vst2::EDIT_IDLE);
    }
    FreeLibrary(dll);
    std::cout << (failures ? "" : "wtyczka: ok\n");
    return failures;
}
