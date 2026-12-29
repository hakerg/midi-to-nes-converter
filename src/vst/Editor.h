#pragma once
#include "Settings.h"
#include "Status.h"
#include <functional>
#include <string>

// ============================================================================
// Okno wtyczki: stan granego utworu, zajetosc kanalow i ustawienia. Samo GDI, bez dodatkowych bibliotek.
// Mysz: przeciaganie, kolko, podwojne klikniecie przywraca wartosc domyslna. Klawiatura: gora/dol wybiera, lewo/prawo zmienia.
// ============================================================================
class Editor {
public:
    using Change = std::function<void(int32_t id, float value)>;
    Editor(const Settings& settings, Change change) : settings(settings), change(std::move(change)), dpi(systemDpi()) {}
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
        for (size_t i = 0; i < fonts.size(); i++)
            fonts[i] = CreateFontW(-px(FONT_SIZE[i]), 0, 0, 0, i == Title || i == Strong ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        window = CreateWindowExW(0, CLASS, L"NES VRC6", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, width(), height(), parent, nullptr, module(), this);
        if (window) SetTimer(window, 1, 100, nullptr);
        return window != nullptr;
    }

    void close() {
        if (window) DestroyWindow(window);
        window = nullptr;
        for (HFONT& f : fonts) {
            if (f) DeleteObject(f);
            f = nullptr;
        }
    }

    void refresh() {
        if (window) InvalidateRect(window, nullptr, FALSE);
    }

private:
    static constexpr const wchar_t* CLASS = L"NesVrc6Editor";
    static constexpr int WIDTH = 460, HEIGHT = 508, MARGIN = 18;
    static constexpr int FILE_Y = 52, BARS_Y = 146, BARS_H = 44, ROWS_Y = 236, ROW_H = 36, HINT_Y = 462;
    static constexpr int TRACK_X = 150, TRACK_W = 220;
    enum Font { Title, Strong, Body, Small };
    static constexpr std::array<int, 4> FONT_SIZE = {20, 14, 13, 12};
    static constexpr COLORREF BACK = RGB(26, 27, 32), PANEL = RGB(37, 39, 46), LINE = RGB(66, 69, 80), TEXT = RGB(236, 237, 241), DIM = RGB(163, 167, 180), ACCENT = RGB(229, 79, 71),
                              GOOD = RGB(98, 196, 126), WARN = RGB(233, 180, 76);

    struct Row {
        Settings::Id id;
        const wchar_t *label, *hint;
    };
    static constexpr std::array<Row, Settings::COUNT> ROWS = {{
        {Settings::Volume, L"Volume", L"Output level. The loudest songs reach about 75% of full scale at 50%."},
        {Settings::Vrc6, L"VRC6 expansion", L"Two more pulses and a sawtooth. Off: only the channels of the NES itself,\nso fewer notes fit. Takes effect from the next song."},
        {Settings::Analyse, L"Analyse whole song", L"Read the MIDI file before playing and arrange all of it at once.\nNeeds foo_midi with the song path patch."},
        {Settings::Instant, L"No delay when analysed", L"An analysed song needs no look-ahead, so it can play without the delay."},
        {Settings::Delay, L"Delay", L"How far ahead notes are known when a song is not analysed.\nBelow 500 ms more melodies are cut; above it nothing improves."},
        {Settings::Detune, L"Detune equal tones", L"When several channels play the same tone, each is tuned slightly apart.\nWithout it they can cancel each other out and sound thin."},
    }};
    static constexpr std::array<const wchar_t*, status::CHANNELS> CHANNEL_NAMES = {L"Pulse 1", L"Pulse 2", L"VRC 1", L"VRC 2", L"Saw", L"Triangle", L"Noise", L"DPCM"};

    static int systemDpi() {
        const HDC dc = GetDC(nullptr);
        const int d = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
        if (dc) ReleaseDC(nullptr, dc);
        return std::clamp(d, 96, 384);
    }
    static HINSTANCE module() {
        HMODULE m = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&procedure), &m);
        return m;
    }
    int px(int v) const { return MulDiv(v, dpi, 96); }
    static int rowY(size_t row) { return ROWS_Y + static_cast<int>(row) * ROW_H; }
    static const Settings::Info& info(size_t row) { return Settings::INFO[ROWS[row].id]; }

    // --- rysowanie ---
    void fill(HDC dc, int x, int y, int w, int h, COLORREF color) const {
        const RECT r{px(x), px(y), px(x + w), px(y + h)};
        SetDCBrushColor(dc, color);
        FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    void round(HDC dc, int x, int y, int w, int h, int radius, COLORREF color) const {
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(DC_PEN));
        SetDCBrushColor(dc, color);
        SetDCPenColor(dc, color);
        RoundRect(dc, px(x), px(y), px(x + w), px(y + h), px(radius * 2), px(radius * 2));
    }
    void write(HDC dc, const std::wstring& text, int x, int y, int w, int h, Font font, COLORREF color, UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE) const {
        RECT r{px(x), px(y), px(x + w), px(y + h)};
        SelectObject(dc, fonts[font]);
        SetTextColor(dc, color);
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r, format | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

    struct Message {
        COLORREF color;
        std::wstring headline, detail;
    };
    static Message describe(const std::optional<status::Snapshot>& now) {
        using status::State;
        if (!now) return {DIM, L"Nothing is playing", L"Play a song to see here how it was arranged."};
        const auto count = [](uint32_t v) { return std::to_wstring(v); };
        const std::wstring late = now->delay ? L", " + count(now->delay) + L" ms late" : L", without delay";
        const std::wstring live = L"Arranged while playing" + late;
        switch (now->state) {
        case State::Analysing: return {WARN, L"Analysing the song...", L""};
        case State::Arranged: {
            const uint32_t heard = now->planned + now->guessed;
            std::wstring detail = count(now->placed) + L" of " + count(now->notes) + L" notes found a channel";
            if (heard && now->guessed * 50 > heard) detail += L"; " + count(now->guessed * 100 / heard) + L"% do not match the file";
            return {GOOD, L"Analysed in " + (now->milliseconds ? count(now->milliseconds) + L" ms" : L"under 1 ms") + late, detail};
        }
        case State::Off: return {DIM, live, L"Song analysis is turned off."};
        case State::NoPath: return {WARN, live, L"The player did not say which file it plays, so it cannot be analysed."};
        case State::SeveralPorts: return {WARN, live, L"Songs that use several MIDI ports cannot be analysed as a whole."};
        case State::Unreadable: return {WARN, live, L"The file is not a plain MIDI file, so it cannot be analysed."};
        case State::Idle: break;
        }
        return {DIM, L"", L""};
    }

    void draw(HDC dc) const {
        SetBkMode(dc, TRANSPARENT);
        fill(dc, 0, 0, WIDTH + 1, HEIGHT + 1, BACK);
        write(dc, L"NES VRC6", MARGIN, 12, 200, 30, Title, TEXT);
        write(dc, settings.on(Settings::Vrc6) ? L"2A03 + VRC6" : L"2A03", WIDTH - MARGIN - 200, 12, 200, 30, Small, DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        const auto now = status::board().latest();
        const Message m = describe(now);
        round(dc, MARGIN, FILE_Y, WIDTH - 2 * MARGIN, 78, 6, PANEL);
        round(dc, MARGIN + 14, FILE_Y + 34, 8, 8, 4, m.color);
        write(dc, now && now->file[0] ? now->file.data() : now ? L"Unknown song" : L"No song", MARGIN + 14, FILE_Y + 6, WIDTH - 2 * MARGIN - 28, 22, Strong, TEXT);
        write(dc, m.headline, MARGIN + 30, FILE_Y + 27, WIDTH - 2 * MARGIN - 44, 22, Body, TEXT);
        write(dc, m.detail, MARGIN + 30, FILE_Y + 48, WIDTH - 2 * MARGIN - 44, 22, Small, DIM);

        const int step = (WIDTH - 2 * MARGIN + 8) / static_cast<int>(status::CHANNELS), bar = step - 8;
        for (size_t i = 0; i < status::CHANNELS; i++) {
            const int x = MARGIN + static_cast<int>(i) * step;
            const float busy = now ? std::clamp(now->busy[i], 0.0f, 1.0f) : 0.0f; // z cudzego procesu, wiec moze byc wszystkim
            const int h = static_cast<int>(std::lround(busy * BARS_H));
            fill(dc, x, BARS_Y, bar, BARS_H, PANEL);
            fill(dc, x, BARS_Y + BARS_H - h, bar, h, ACCENT);
            const bool absent = i >= 2 && i <= 4 && busy == 0.0f && !settings.on(Settings::Vrc6);
            write(dc, CHANNEL_NAMES[i], x - 4, BARS_Y + BARS_H + 3, bar + 8, 16, Small, absent ? LINE : DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            write(dc, now && !absent ? std::to_wstring(std::lround(busy * 100.0f)) + L"%" : L"-", x - 4, BARS_Y + BARS_H + 18, bar + 8, 16, Small, absent ? LINE : TEXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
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
                write(dc, std::wstring(value.begin(), value.end()), TRACK_X + TRACK_W + 10, y, WIDTH - MARGIN - TRACK_X - TRACK_W - 10, ROW_H, Body, TEXT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }
        }
        const std::wstring hint = hovered < ROWS.size() ? ROWS[hovered].hint : now && now->own ? L"" : L"Changes apply from the next song.";
        write(dc, hint, MARGIN, HINT_Y, WIDTH - 2 * MARGIN, HEIGHT - HINT_Y - 6, Small, DIM, DT_LEFT | DT_WORDBREAK);
    }

    void paint(HDC target) const {
        const HDC dc = CreateCompatibleDC(target);
        const HBITMAP bitmap = CreateCompatibleBitmap(target, width(), height());
        const HGDIOBJ old = SelectObject(dc, bitmap);
        const int state = SaveDC(dc);
        draw(dc);
        RestoreDC(dc, state);
        BitBlt(target, 0, 0, width(), height(), dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
    }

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
    void nudge(size_t row, int steps) { // co 1%, 50 ms
        const auto& i = info(row);
        const float unit = ROWS[row].id == Settings::Delay ? 50.0f : 1.0f;
        if (i.toggle) put(row, steps > 0 ? 1.0f : 0.0f);
        else put(row, (std::round(settings.amount(ROWS[row].id) / unit) + static_cast<float>(steps)) * unit / i.scale);
    }
    void drag(int x) {
        const auto& i = info(selected);
        const float at = std::clamp(static_cast<float>(x - px(TRACK_X)) / static_cast<float>(px(TRACK_W)), 0.0f, 1.0f);
        const float unit = ROWS[selected].id == Settings::Delay ? 10.0f : 1.0f;
        put(selected, std::round(at * i.scale / unit) * unit / i.scale);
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
    int dpi;
    HWND window = nullptr;
    std::array<HFONT, 4> fonts{};
    size_t selected = 0, hovered = Settings::COUNT;
    bool dragging = false;
};
