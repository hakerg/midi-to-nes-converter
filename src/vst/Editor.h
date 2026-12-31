#pragma once
#include "../export/InstrumentNames.h"
#include "../ui/Canvas.h"
#include "Settings.h"
#include "Status.h"
#include <functional>
#include <string>

// ============================================================================
// Okno wtyczki: co slychac teraz na kazdym kanale i ustawienia. Samo GDI, bez dodatkowych bibliotek.
// Mysz: przeciaganie, kolko, podwojne klikniecie przywraca wartosc domyslna. Klawiatura: gora/dol wybiera, lewo/prawo zmienia.
// ============================================================================
class Editor : Canvas {
public:
    using Change = std::function<void(int32_t id, float value)>;
    Editor(const Settings& settings, Change change) : settings(settings), change(std::move(change)) {}
    ~Editor() { close(); }
    Editor(const Editor&) = delete;
    Editor& operator=(const Editor&) = delete;

    int width() const { return px(WIDTH); }
    int height() const { return px(HEIGHT); }

    bool open(HWND parent) {
        close();
        WNDCLASSEXW c{};
        c.cbSize = sizeof c;
        c.style = CS_DBLCLKS;
        c.lpfnWndProc = procedure;
        c.hInstance = module();
        c.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
        c.lpszClassName = CLASS;
        RegisterClassExW(&c); // drugi raz zawodzi, bo klasa juz jest
        makeFonts();
        window = CreateWindowExW(0, CLASS, L"NES VRC6", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, width(), height(), parent, nullptr, module(), this);
        if (window) SetTimer(window, 1, 30, nullptr);
        return window != nullptr;
    }

    void close() {
        if (window) DestroyWindow(window);
        window = nullptr;
        freeFonts();
    }

    void refresh() {
        if (window) InvalidateRect(window, nullptr, FALSE);
    }

private:
    static constexpr const wchar_t* CLASS = L"NesVrc6Editor";
    static constexpr int WIDTH = 460, HEIGHT = 448, MARGIN = 18;
    static constexpr int STATE_Y = 46, CHANNELS_Y = 74, CHANNEL_H = 24, ROWS_Y = 284, ROW_H = 36, HINT_Y = 400;
    static constexpr size_t MELODIC = 6; // dalej szum i DPCM, ktore nie maja nut
    static constexpr int TRACK_X = 150, TRACK_W = 220;

    struct Row {
        Settings::Id id;
        const wchar_t *label, *hint;
    };
    static constexpr std::array<Row, Settings::COUNT> ROWS = {{
        {Settings::Volume, L"Volume", L"Output level. The loudest songs reach about 80% of full scale at 50%."},
        {Settings::Vrc6, L"VRC6 expansion", L"Two more pulses and a sawtooth. Off: only the channels of the NES itself,\nso fewer notes fit."},
        {Settings::Detune, L"Detune equal tones", L"When several channels play the same tone, each is tuned slightly apart.\nWithout it they can cancel each other out and sound thin."},
    }};
    static constexpr std::array<const wchar_t*, status::CHANNELS> CHANNEL_NAMES = {L"Pulse 1", L"Pulse 2", L"VRC6 1", L"VRC6 2", L"VRC6 saw", L"Triangle", L"Noise", L"DPCM"};

    static HINSTANCE module() {
        HMODULE m = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&procedure), &m);
        return m;
    }
    static int rowY(size_t row) { return ROWS_Y + static_cast<int>(row) * ROW_H; }
    static const Settings::Info& info(size_t row) { return Settings::INFO[ROWS[row].id]; }

    // --- rysowanie ---
    static std::wstring wide(const char* s) { return {s, s + std::strlen(s)}; }
    static std::wstring noteName(int key) {
        static constexpr std::array NAMES = {L"C", L"C#", L"D", L"D#", L"E", L"F", L"F#", L"G", L"G#", L"A", L"A#", L"B"};
        return NAMES[static_cast<size_t>(key % 12)] + std::to_wstring(key / 12 - 1);
    }
    static std::wstring soundName(const status::Channel& c) {
        if (c.program < PROGRAM_NAMES.size()) return wide(PROGRAM_NAMES[c.program]);
        if (c.drum >= 27 && c.drum < 27 + DRUM_NAMES.size()) return wide(DRUM_NAMES[c.drum - 27u]);
        return L"Effect";
    }

    // Co slychac w tej chwili: glosnosc, nuta, szerokosc pulse i instrument.
    void drawChannel(HDC dc, size_t i, const status::Channel& c, bool absent) const {
        static constexpr std::array WIDTHS = {L"6%", L"12%", L"19%", L"25%", L"31%", L"38%", L"44%", L"50%"};
        const int y = CHANNELS_Y + static_cast<int>(i) * CHANNEL_H, bar = 96;
        const bool plays = c.level > 0;
        write(dc, CHANNEL_NAMES[i], MARGIN, y, 66, CHANNEL_H, Small, absent ? LINE : plays ? TEXT : DIM);
        fill(dc, MARGIN + 70, y + 8, bar, 8, PANEL);
        fill(dc, MARGIN + 70, y + 8, bar * std::min<int>(c.level, 100) / 100, 8, ACCENT); // z cudzego procesu, wiec moze byc wszystkim
        if (absent) write(dc, L"off", MARGIN + 180, y, 60, CHANNEL_H, Small, LINE);
        if (!plays) return;
        if (i < MELODIC && c.key < 128) write(dc, noteName(c.key), MARGIN + 180, y, 40, CHANNEL_H, Body, TEXT);
        if (i < MELODIC && c.width < WIDTHS.size()) write(dc, WIDTHS[c.width], MARGIN + 222, y, 40, CHANNEL_H, Small, DIM);
        write(dc, soundName(c), MARGIN + 268, y, WIDTH - 2 * MARGIN - 268, CHANNEL_H, Small, TEXT);
    }

    void draw(HDC dc) const {
        fill(dc, 0, 0, WIDTH + 1, HEIGHT + 1, BACK);
        write(dc, L"NES VRC6", MARGIN, 12, 200, 30, Title, TEXT);
        write(dc, settings.on(Settings::Vrc6) ? L"2A03 + VRC6" : L"2A03", WIDTH - MARGIN - 200, 12, 200, 30, Small, DIM, RIGHT);

        const auto now = status::board().latest();
        const bool playing = now && now->playing;
        round(dc, MARGIN, STATE_Y + 7, 8, 8, 4, playing ? GOOD : DIM);
        write(dc, playing ? L"Playing" : now ? L"Stopped" : L"Nothing is playing", MARGIN + 16, STATE_Y, 130, 22, Body, TEXT);
        if (now) write(dc, now->known ? L"Arranged from the whole song" : L"Arranged live, the host names no file", MARGIN + 150, STATE_Y, WIDTH - 2 * MARGIN - 150, 22, Small, DIM, RIGHT);
        for (size_t i = 0; i < status::CHANNELS; i++) {
            const status::Channel c = playing ? now->channels[i] : status::Channel{};
            drawChannel(dc, i, c, i >= 2 && i <= 4 && !c.level && !settings.on(Settings::Vrc6));
        }

        for (size_t i = 0; i < ROWS.size(); i++) {
            const int y = rowY(i);
            const Settings::Id id = ROWS[i].id;
            if (i == selected && GetFocus() == window && window) round(dc, MARGIN - 8, y + 2, WIDTH - 2 * MARGIN + 16, ROW_H - 4, 5, PANEL);
            write(dc, ROWS[i].label, MARGIN, y, TRACK_X + 60, ROW_H, Body, TEXT);
            if (info(i).toggle) {
                const bool on = settings.on(id);
                round(dc, WIDTH - MARGIN - 40, y + 8, 40, 20, 10, on ? ACCENT : LINE);
                round(dc, WIDTH - MARGIN - (on ? 18 : 38), y + 10, 16, 16, 8, TEXT);
            } else {
                const int at = static_cast<int>(std::lround(settings.get(id) * TRACK_W));
                round(dc, TRACK_X, y + ROW_H / 2 - 2, TRACK_W, 4, 2, LINE);
                if (at > 3) round(dc, TRACK_X, y + ROW_H / 2 - 2, at, 4, 2, ACCENT);
                round(dc, TRACK_X + at - 7, y + ROW_H / 2 - 7, 14, 14, 7, TEXT);
                const std::string value = settings.text(id) + " " + info(i).unit;
                write(dc, std::wstring(value.begin(), value.end()), TRACK_X + TRACK_W + 10, y, WIDTH - MARGIN - TRACK_X - TRACK_W - 10, ROW_H, Body, TEXT, RIGHT);
            }
        }
        const std::wstring hint = hovered < ROWS.size() ? ROWS[hovered].hint : now && now->own ? L"" : L"Changes apply from the next song.";
        write(dc, hint, MARGIN, HINT_Y, WIDTH - 2 * MARGIN, HEIGHT - HINT_Y - 6, Small, DIM, DT_LEFT | DT_WORDBREAK);
    }

    void paint(HDC target) const { buffered(target, width(), height(), [this](HDC dc) { draw(dc); }); }

    // --- obsluga ---
    size_t rowAt(int y) const {
        for (size_t i = 0; i < ROWS.size(); i++)
            if (y >= px(rowY(i)) && y < px(rowY(i) + ROW_H)) return i;
        return ROWS.size();
    }
    void put(size_t row, float value) {
        change(ROWS[row].id, std::clamp(value, 0.0f, 1.0f));
        refresh();
    }
    void nudge(size_t row, int steps) { // co 1%
        const auto& i = info(row);
        if (i.toggle) put(row, steps > 0 ? 1.0f : 0.0f);
        else put(row, (std::round(settings.amount(ROWS[row].id)) + static_cast<float>(steps)) / i.scale);
    }
    void drag(int x) {
        const auto& i = info(selected);
        const float at = std::clamp(static_cast<float>(x - px(TRACK_X)) / static_cast<float>(px(TRACK_W)), 0.0f, 1.0f);
        put(selected, std::round(at * i.scale) / i.scale);
    }

    LRESULT handle(UINT message, WPARAM w, LPARAM l) {
        const int x = static_cast<int16_t>(LOWORD(l)), y = static_cast<int16_t>(HIWORD(l));
        switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT p;
            paint(BeginPaint(window, &p));
            EndPaint(window, &p);
            return 0;
        }
        case WM_PRINTCLIENT: paint(reinterpret_cast<HDC>(w)); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_TIMER:
        case WM_SETFOCUS:
        case WM_KILLFOCUS: refresh(); return 0;
        case WM_GETDLGCODE: return DLGC_WANTARROWS;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            SetFocus(window);
            const size_t row = rowAt(y);
            if (row >= ROWS.size()) return 0;
            selected = row;
            if (info(row).toggle) put(row, settings.on(ROWS[row].id) ? 0.0f : 1.0f);
            else if (message == WM_LBUTTONDBLCLK) put(row, info(row).initial);
            else if (x >= px(TRACK_X - 8)) {
                SetCapture(window);
                dragging = true;
                drag(x);
            }
            refresh();
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (dragging) drag(x);
            const size_t row = dragging ? selected : rowAt(y);
            if (row != hovered) {
                hovered = row;
                refresh();
                TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, window, 0};
                TrackMouseEvent(&t);
            }
            return 0;
        }
        case WM_MOUSELEAVE: hovered = ROWS.size(); refresh(); return 0;
        case WM_LBUTTONUP: if (dragging) ReleaseCapture(); return 0;
        case WM_CAPTURECHANGED: dragging = false; return 0;
        case WM_MOUSEWHEEL: {
            POINT p{x, y};
            ScreenToClient(window, &p);
            const size_t row = rowAt(p.y);
            const int steps = GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA;
            if (row < ROWS.size() && !info(row).toggle && steps) nudge(selected = row, steps);
            return 0;
        }
        case WM_KEYDOWN:
            switch (w) {
            case VK_UP: selected = selected ? selected - 1 : ROWS.size() - 1; hovered = selected; refresh(); break;
            case VK_DOWN: selected = (selected + 1) % ROWS.size(); hovered = selected; refresh(); break;
            case VK_LEFT: nudge(selected, -1); break;
            case VK_RIGHT: nudge(selected, 1); break;
            default: return DefWindowProcW(window, message, w, l);
            }
            return 0;
        default: return DefWindowProcW(window, message, w, l);
        }
    }

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            auto* self = static_cast<Editor*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            self->window = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto* self = reinterpret_cast<Editor*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self) return DefWindowProcW(window, message, w, l);
        if (message == WM_NCDESTROY) { // host moze zniszczyc okno nadrzedne bez EDIT_CLOSE
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            self->window = nullptr;
            return DefWindowProcW(window, message, w, l);
        }
        return self->handle(message, w, l);
    }

    const Settings& settings;
    Change change;
    HWND window = nullptr;
    size_t selected = 0, hovered = Settings::COUNT;
    bool dragging = false;
};
