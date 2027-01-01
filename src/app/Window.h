#pragma once
#include "Exporter.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>

// ============================================================================
// Okno eksportera: lista utworow, ustawienia i postep. Wyglad: Canvas.
// Wszystko, co mozna kliknac, jest na jednej liscie `items`; Tab i strzalki chodza po niej, spacja klika.
// ============================================================================
class Window : Canvas {
public:
    explicit Window(const std::vector<std::filesystem::path>& songs) {
        settings.formats = {Format::Wav, Format::Ftm};
        addSongs(songs);
    }
    ~Window() {
        run_.reset();
        freeFonts();
        if (field) DeleteObject(field);
    }

    int run() {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        dpi = std::clamp(static_cast<int>((work.bottom - work.top - 50) * 96 / HEIGHT), 72, dpi); // niski ekran: mniejsze okno
        makeFonts();
        field = CreateSolidBrush(PANEL);
        makeItems();

        WNDCLASSEXW c{};
        c.cbSize = sizeof c;
        c.lpfnWndProc = procedure;
        c.hInstance = GetModuleHandleW(nullptr);
        c.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
        c.hIcon = LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
        c.lpszClassName = L"NesVrc6Export";
        RegisterClassExW(&c);
        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
        RECT r{0, 0, px(WIDTH), px(HEIGHT)};
        AdjustWindowRect(&r, style, FALSE);
        const int w = r.right - r.left, h = r.bottom - r.top;
        window = CreateWindowExW(WS_EX_ACCEPTFILES, c.lpszClassName, L"NES VRC6 Export", style, static_cast<int>(work.left + (work.right - work.left - w) / 2),
                                 static_cast<int>(work.top + std::max(0l, (work.bottom - work.top - h) / 2)), w, h, nullptr, nullptr, c.hInstance, this);
        if (!window) return 1;
        const BOOL dark = TRUE;
        DwmSetWindowAttribute(window, 20, &dark, sizeof dark); // DWMWA_USE_IMMERSIVE_DARK_MODE
        ShowWindow(window, SW_SHOW);

        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            if (m.message == WM_KEYDOWN && m.wParam == VK_TAB) {
                move(GetKeyState(VK_SHIFT) < 0 ? -1 : 1, true);
                continue;
            }
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (SUCCEEDED(com)) CoUninitialize();
        return 0;
    }

private:
    static constexpr int WIDTH = 660, HEIGHT = 676, MARGIN = 18, LABEL_W = 124, X = MARGIN + LABEL_W;
    static constexpr int LIST_Y = 48, SONG_H = 24, SONGS = 6, BUTTONS_Y = LIST_Y + SONGS * SONG_H + 16, ROWS_Y = BUTTONS_Y + 42, ROW_H = 33, CHIP_H = 25;
    static constexpr int BOTTOM_Y = HEIGHT - 82;

    struct Song {
        std::filesystem::path path;
        enum State { Waiting, Working, Done, Failed } state = Waiting;
        double progress = 0.0;
        std::vector<ExportResult> results;
    };
    struct Item {
        enum Kind { Chip, Button, Edit } kind = Chip;
        int x = 0, y = 0, w = 0, h = CHIP_H;
        std::wstring label, hint;
        std::function<void()> click;
        std::function<bool()> on;      // zaznaczony
        std::function<bool()> enabled; // brak = zawsze
        HWND edit = nullptr;
        bool active() const { return !enabled || enabled(); }
    };
    struct Label { int y; std::wstring text; std::function<bool()> enabled; };

    HWND window = nullptr;
    HBRUSH field = nullptr;
    ExportSettings settings;
    std::vector<Item> items;
    std::vector<Label> labels;
    std::vector<Song> songs;
    size_t scroll = 0, focus = 0, hovered = NONE, selected = NONE, hoveredSong = NONE;
    std::wstring message; // zostaje do nastepnego klikniecia
    std::mutex lock;      // songs w czasie eksportu
    std::unique_ptr<ExportRun> run_;
    std::filesystem::path lastFolder;
    bool keyboard = false; // pokazuj ramke wybranego
    static constexpr size_t NONE = static_cast<size_t>(-1);

    bool busy() const { return run_ != nullptr; }
    bool wants(std::initializer_list<Format> list) const {
        return std::ranges::any_of(list, [this](Format f) { return settings.formats.contains(f); });
    }

    // --- uklad ---
    void makeItems() {
        int y = ROWS_Y, x = X;
        std::function<bool()> enabled;
        const auto row = [&](const wchar_t* text, std::function<bool()> when = {}) {
            if (!labels.empty()) y += ROW_H;
            x = X, enabled = std::move(when);
            labels.push_back({y, text, enabled});
        };
        const auto chip = [&](const std::wstring& label, int w, const wchar_t* hint, std::function<bool()> on, std::function<void()> click) {
            items.push_back({.x = x, .y = y, .w = w, .label = label, .hint = hint, .click = std::move(click), .on = std::move(on),
                             .enabled = [this, enabled] { return !busy() && (!enabled || enabled()); }});
            x += w + 6;
        };
        const auto toggle = [&](const wchar_t* label, int w, const wchar_t* hint, bool& value) { chip(label, w, hint, [&value] { return value; }, [&value] { value = !value; }); };
        const auto choice = [&](const std::wstring& label, int w, const wchar_t* hint, int& value, int v) { chip(label, w, hint, [&value, v] { return value == v; }, [&value, v] { value = v; }); };
        const auto button = [&](int bx, int by, int w, const wchar_t* label, const wchar_t* hint, std::function<void()> click, std::function<bool()> when) {
            items.push_back({.kind = Item::Button, .x = bx, .y = by, .w = w, .label = label, .hint = hint, .click = std::move(click), .on = {}, .enabled = std::move(when)});
        };
        const auto idle = [this] { return !busy(); };
        const auto any = [this] { return !busy() && !songs.empty(); };

        button(MARGIN, BUTTONS_Y, 96, L"Add songs...", L"MIDI files. You can also drop files and folders on this window.", [this] { browse(false); }, idle);
        button(MARGIN + 102, BUTTONS_Y, 100, L"Add folder...", L"All MIDI files in a folder and the folders inside it.", [this] { browse(true); }, idle);
        button(MARGIN + 208, BUTTONS_Y, 64, L"Clear", L"Empty the list. The files stay where they are.", [this] { songs.clear(), scroll = 0, selected = NONE; }, any);

        row(L"Formats");
        const auto format = [&](Format f, const wchar_t* label, const wchar_t* hint) {
            chip(label, 58, hint, [this, f] { return settings.formats.contains(f); }, [this, f] {
                if (!settings.formats.erase(f)) settings.formats.insert(f);
            });
        };
        format(Format::Wav, L"WAV", L"Sound without compression, 24 bits, mono.");
        format(Format::Mp3, L"MP3", L"Sound, best variable bit rate. Needs ffmpeg.");
        format(Format::Flac, L"FLAC", L"Sound with lossless compression. Needs ffmpeg.");
        format(Format::Ogg, L"OGG", L"Sound, Ogg Vorbis. Needs ffmpeg.");
        x += 14;
        format(Format::Ftm, L"FTM", L"FamiTracker module to edit: instruments, patterns and the tempo of the song.");
        format(Format::Nsf, L"NSF", L"Music file for NES players and emulators, with the same register values as the sound.");
        format(Format::Nes, L"NES", L"Cartridge with the VRC6 chip (mapper 24) for emulators and flash cartridges.");

        row(L"Ticks per second");
        for (const int hz : {60, 120, 180, 240, 300, 360}) choice(std::to_wstring(hz), 50, L"How often volume and pitch change. 240 is as good as it gets; 60 is typical of NES games and sounds a little rougher.", settings.hz, hz);

        row(L"Playing");
        toggle(L"VRC6 expansion", 118, L"Two more pulses and a sawtooth. Off: only the channels of the NES itself, so fewer notes fit.", settings.vrc6);
        toggle(L"Detune equal tones", 138, L"When several channels play the same tone, each is tuned slightly apart, so they do not cancel each other out.", settings.detune);
        toggle(L"Loop", 58, L"FTM, NSF and NES repeat as the loop markers in the MIDI file say, or from the beginning.", settings.loop);

        const auto sound = [this] { return wants({Format::Wav, Format::Mp3, Format::Flac, Format::Ogg}); };
        row(L"Sound files", sound);
        choice(L"44.1 kHz", 74, L"Sample rate of the sound files.", settings.sampleRate, 44100);
        choice(L"48 kHz", 74, L"Sample rate of the sound files.", settings.sampleRate, 48000);
        x += 14;
        toggle(L"Equalizer", 88, L"8 dB less around 6 kHz, where the chip is sharper than real instruments. Off: the bare sound of the chip.", settings.equalizer);

        const auto module = [this] { return wants({Format::Ftm}); };
        row(L"FTM: one row is", module);
        choice(L"Auto", 50, L"The longest rows in which every note has its own place.", settings.rowsPerBeat, 0);
        for (const int rows : {2, 3, 4, 6, 8, 12, 16}) choice(Exporter::rowName(rows), 52, L"Length of a row as a part of a whole note; T is a triplet. Shorter rows keep fast notes, longer rows are easier to read.", settings.rowsPerBeat, rows);

        row(L"FTM: one pattern is", module);
        choice(L"Auto", 50, L"Whole bars, about 64 rows.", settings.barsPerPattern, 0);
        for (const int bars : {1, 2, 4, 8}) choice(std::to_wstring(bars) + (bars == 1 ? L" bar" : L" bars"), 58, L"Bars in a pattern. More are used when the song would need over 128 patterns.", settings.barsPerPattern, bars);
        x += 14;
        toggle(L"Exact timing", 98, L"Notes between rows keep their place with the effect Gxx. Off: every note starts exactly on a row.", settings.exact);

        const auto cartridge = [this] { return wants({Format::Nes}); };
        row(L"NES", cartridge);
        toggle(L"Piano roll", 88, L"Shows the notes, a keyboard, the channels and the time while the song plays. Off: a black screen.", settings.screen);
        toggle(L"Controller", 88, L"Start pauses, left and right jump. With the piano roll Select picks a channel, A mutes it and B plays it alone.", settings.pad);

        row(L"Title");
        const auto edit = [&](int w, const wchar_t* hint, bool title = false) {
            items.push_back({.kind = Item::Edit, .x = x, .y = y, .w = w, .label = {}, .hint = hint, .click = {}, .on = {}, .enabled = [this, title] { return !busy() && (!title || songs.size() < 2); }});
            x += w + 6;
        };
        edit(WIDTH - MARGIN - X, L"Empty: the name of the file. With several songs each one gets the name of its file.", true);
        row(L"Artist, copyright");
        edit((WIDTH - MARGIN - X - 6) / 2, L"Author of the music, saved in the files.");
        edit((WIDTH - MARGIN - X - 6) / 2, L"Copyright, saved in the files.");

        row(L"Save");
        chip(L"Next to the songs", 126, L"Each file is saved in the folder of its song.", [this] { return settings.folder.empty(); }, [this] { settings.folder.clear(); });
        chip(L"In a folder...", 98, L"Choose one folder for all files.", [this] { return !settings.folder.empty(); }, [this] {
            if (const auto p = pick(true, false); !p.empty()) settings.folder = p.front();
        });

        button(WIDTH - MARGIN - 116, BOTTOM_Y + 12, 116, L"Export", L"", [this] { busy() ? run_->cancel() : start(); }, [this] { return busy() || (!songs.empty() && !settings.formats.empty()); });
        items.back().h = 34;
        button(WIDTH - MARGIN - 116 - 104, BOTTOM_Y + 12, 96, L"Open folder", L"Show the exported files.", [this] { ShellExecuteW(window, L"open", lastFolder.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }, [this] { return !busy() && !lastFolder.empty(); });
        items.back().h = 34;
    }

    void makeEdits() {
        for (Item& i : items) {
            if (i.kind != Item::Edit) continue;
            i.edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, px(i.x + 8), px(i.y + 4), px(i.w - 16), px(i.h - 7), window, nullptr, GetModuleHandleW(nullptr), nullptr);
            SendMessageW(i.edit, WM_SETFONT, reinterpret_cast<WPARAM>(fonts[Body]), FALSE);
            SendMessageW(i.edit, EM_SETLIMITTEXT, 200, 0);
        }
    }
    std::wstring textOf(size_t n) const { // n-te pole
        for (const Item& i : items)
            if (i.kind == Item::Edit && n-- == 0) {
                std::wstring s(static_cast<size_t>(GetWindowTextLengthW(i.edit)) + 1, L'\0');
                s.resize(static_cast<size_t>(GetWindowTextW(i.edit, s.data(), static_cast<int>(s.size()))));
                return s;
            }
        return {};
    }

    // --- pliki ---
    void addSongs(const std::vector<std::filesystem::path>& from) {
        size_t before = songs.size();
        for (auto& p : findSongs(from))
            if (std::ranges::none_of(songs, [&](const Song& s) { return s.path == p; })) songs.push_back({.path = std::move(p), .results = {}});
        if (songs.size() == before && !from.empty()) message = L"There are no new MIDI files there.";
        else message.clear();
        if (songs.size() > static_cast<size_t>(SONGS) && before) scroll = std::min(before, songs.size() - SONGS);
    }

    std::vector<std::filesystem::path> pick(bool folder, bool many) const {
        std::vector<std::filesystem::path> out;
        IFileOpenDialog* dialog = nullptr;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return out;
        DWORD options = 0;
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST) | (many ? FOS_ALLOWMULTISELECT : FOS_PATHMUSTEXIST));
        static constexpr std::array<COMDLG_FILTERSPEC, 2> TYPES = {{{L"MIDI files", L"*.mid;*.midi;*.kar;*.rmi"}, {L"All files", L"*.*"}}};
        if (!folder) dialog->SetFileTypes(static_cast<UINT>(TYPES.size()), TYPES.data());
        IShellItemArray* list = nullptr;
        if (SUCCEEDED(dialog->Show(window)) && SUCCEEDED(dialog->GetResults(&list))) {
            DWORD count = 0;
            list->GetCount(&count);
            for (DWORD i = 0; i < count; i++) {
                IShellItem* item = nullptr;
                wchar_t* name = nullptr;
                if (FAILED(list->GetItemAt(i, &item))) continue;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) out.emplace_back(name), CoTaskMemFree(name);
                item->Release();
            }
            list->Release();
        }
        dialog->Release();
        return out;
    }
    void browse(bool folder) {
        if (const auto p = pick(folder, true); !p.empty()) addSongs(p);
    }

    // --- eksport ---
    void start() {
        settings.title = songs.size() == 1 ? textOf(0) : L"", settings.artist = textOf(1), settings.copyright = textOf(2);
        std::vector<std::filesystem::path> paths;
        for (const Song& s : songs) paths.push_back(s.path);
        const auto jobs = makeJobs(paths, settings);
        if (const auto there = existingFiles(jobs, settings); !there.empty()) {
            const std::wstring text = there.size() == 1 ? there.front().filename().wstring() + L" already exists. Replace it?"
                                                        : there.front().filename().wstring() + L" and " + std::to_wstring(there.size() - 1) + L" more files already exist. Replace them?";
            if (MessageBoxW(window, text.c_str(), L"NES VRC6 Export", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) return;
        }
        for (Song& s : songs) s.state = Song::Waiting, s.progress = 0.0, s.results.clear();
        message.clear(), selected = NONE;
        lastFolder = jobs.front().folder;
        run_ = std::make_unique<ExportRun>(jobs, settings, [this](size_t i, double progress, const std::vector<ExportResult>* results) {
            const std::lock_guard guard(lock);
            Song& s = songs[i];
            s.progress = progress, s.state = Song::Working;
            if (results) s.results = *results, s.state = std::ranges::all_of(*results, &ExportResult::ok) ? Song::Done : Song::Failed;
        });
        for (const Item& i : items)
            if (i.edit) EnableWindow(i.edit, FALSE);
        SetTimer(window, 1, 60, nullptr);
    }
    void poll() {
        if (!run_ || !run_->finished()) return;
        const bool cancelled = run_->cancelled();
        run_.reset();
        KillTimer(window, 1);
        size_t done = 0, failed = 0;
        for (Song& s : songs) {
            done += s.state == Song::Done, failed += s.state == Song::Failed;
            if (s.state == Song::Working) s.state = Song::Waiting;
        }
        const auto count = [](size_t n) { return std::to_wstring(n) + (n == 1 ? L" song" : L" songs"); };
        message = cancelled ? L"Cancelled; " + count(done) + L" exported." : count(done) + L" exported" + (failed ? L", " + count(failed) + L" with errors (marked red)." : L".");
        if (songs.size() == 1) selected = 0;
        else if (failed) {
            selected = static_cast<size_t>(std::ranges::find(songs, Song::Failed, &Song::state) - songs.begin());
            if (selected < scroll || selected >= scroll + SONGS) scroll = std::min(selected, songs.size() > static_cast<size_t>(SONGS) ? songs.size() - SONGS : 0);
        }
        syncEdits();
    }
    void syncEdits() {
        for (const Item& i : items)
            if (i.edit) EnableWindow(i.edit, i.active());
    }

    // --- rysowanie ---
    void draw(HDC dc) {
        const std::lock_guard guard(lock);
        fill(dc, 0, 0, WIDTH + 1, HEIGHT + 1, BACK);
        write(dc, L"NES VRC6 Export", MARGIN, 10, 300, 30, Title, TEXT);
        const std::wstring count = songs.empty() ? L"" : std::to_wstring(songs.size()) + (songs.size() == 1 ? L" song" : L" songs");
        write(dc, count, WIDTH - MARGIN - 200, BUTTONS_Y, 200, CHIP_H, Small, DIM, RIGHT);

        round(dc, MARGIN, LIST_Y, WIDTH - 2 * MARGIN, SONGS * SONG_H + 8, 6, PANEL);
        if (songs.empty()) write(dc, L"Drop MIDI files or folders here", MARGIN, LIST_Y, WIDTH - 2 * MARGIN, SONGS * SONG_H + 8, Body, DIM, CENTER);
        for (size_t i = scroll; i < songs.size() && i < scroll + SONGS; i++) drawSong(dc, songs[i], i);
        if (songs.size() > static_cast<size_t>(SONGS)) { // pasek przewijania
            const int full = SONGS * SONG_H, h = std::max(16, static_cast<int>(static_cast<size_t>(full * SONGS) / songs.size()));
            round(dc, WIDTH - MARGIN - 7, LIST_Y + 4 + static_cast<int>(static_cast<size_t>(full - h) * scroll / (songs.size() - SONGS)), 4, h, 2, LINE);
        }

        for (const Label& l : labels) write(dc, l.text, MARGIN, l.y, LABEL_W, CHIP_H, Body, !l.enabled || l.enabled() ? TEXT : LINE);
        for (size_t i = 0; i < items.size(); i++) drawItem(dc, items[i], i);
        if (!settings.folder.empty()) {
            const Item& after = items[items.size() - 3];
            write(dc, settings.folder.wstring(), after.x + after.w + 12, after.y, WIDTH - MARGIN - after.x - after.w - 12, CHIP_H, Small, DIM, LEFT | DT_PATH_ELLIPSIS);
        }
        drawStatus(dc);
    }

    void drawSong(HDC dc, const Song& s, size_t index) const {
        const int y = LIST_Y + 4 + static_cast<int>(index - scroll) * SONG_H, w = WIDTH - 2 * MARGIN - 12;
        if (index == selected || index == hoveredSong) round(dc, MARGIN + 4, y + 1, w - 2, SONG_H - 2, 4, index == selected ? LINE : BACK);
        const COLORREF color = s.state == Song::Done ? GOOD : s.state == Song::Failed ? ACCENT : s.state == Song::Working ? WARN : LINE;
        round(dc, MARGIN + 12, y + SONG_H / 2 - 3, 7, 7, 3, color);
        write(dc, s.path.filename().wstring(), MARGIN + 28, y, w - 190, SONG_H, Body, TEXT);
        const int right = MARGIN + w - 150;
        if (s.state == Song::Working) {
            round(dc, right + 40, y + SONG_H / 2 - 2, 100, 4, 2, LINE);
            if (const int done = static_cast<int>(s.progress * 100.0); done > 3) round(dc, right + 40, y + SONG_H / 2 - 2, done, 4, 2, ACCENT);
        } else if (index == hoveredSong && !busy()) {
            write(dc, L"\u00D7", removeX(), y - 1, 20, SONG_H, Strong, TEXT, CENTER);
        } else if (s.state == Song::Done || s.state == Song::Failed) {
            std::wstring text;
            for (const auto& r : s.results)
                if (r.ok) text += (text.empty() ? L"" : L" ") + std::wstring(FORMAT_NAMES[static_cast<size_t>(r.format)]);
            write(dc, s.state == Song::Failed ? (text.empty() ? L"failed" : L"only " + text) : text, right, y, 140, SONG_H, Small, s.state == Song::Failed ? ACCENT : GOOD, RIGHT);
        }
    }
    static int removeX() { return WIDTH - MARGIN - 34; }

    void drawItem(HDC dc, const Item& i, size_t index) const {
        const bool active = i.active(), hot = active && index == hovered, focused = keyboard && index == focus;
        const COLORREF edge = focused ? TEXT : hot ? DIM : LINE;
        if (i.kind == Item::Edit) {
            round(dc, i.x, i.y, i.w, i.h, 5, active ? PANEL : BACK, i.edit && GetFocus() == i.edit ? TEXT : edge);
            return;
        }
        const bool main = i.kind == Item::Button && i.label == L"Export", on = i.on && i.on();
        const COLORREF body = main && active ? ACCENT : on ? active ? ACCENT : LINE : i.kind == Item::Button ? PANEL : BACK;
        round(dc, i.x, i.y, i.w, i.h, 5, body, focused ? TEXT : (main && active) || on ? hot ? TEXT : body : edge);
        write(dc, main && busy() ? run_->cancelled() ? L"Stopping..." : L"Cancel" : i.label, i.x + 4, i.y, i.w - 8, i.h, main ? Strong : Body, active ? TEXT : on ? BACK : LINE, CENTER);
    }

    void drawStatus(HDC dc) const {
        const int w = WIDTH - 2 * MARGIN - 116 - 104 - 12;
        fill(dc, MARGIN, BOTTOM_Y - 4, WIDTH - 2 * MARGIN, 1, LINE);
        if (busy()) {
            double sum = 0.0;
            size_t done = 0;
            for (const Song& s : songs) sum += s.state == Song::Waiting ? 0.0 : s.progress, done += s.state == Song::Done || s.state == Song::Failed;
            write(dc, L"Exporting: " + std::to_wstring(done) + L" of " + std::to_wstring(songs.size()) + (songs.size() == 1 ? L" song" : L" songs"), MARGIN, BOTTOM_Y + 10, w, 18, Body, TEXT);
            round(dc, MARGIN, BOTTOM_Y + 36, w, 6, 3, LINE);
            if (const int at = static_cast<int>(sum / static_cast<double>(songs.size()) * w); at > 5) round(dc, MARGIN, BOTTOM_Y + 36, at, 6, 3, ACCENT);
            return;
        }
        std::wstring text;
        COLORREF color = DIM;
        const size_t song = hoveredSong < songs.size() ? hoveredSong : hovered == NONE ? selected : NONE;
        if (song < songs.size() && !songs[song].results.empty()) {
            if (hoveredSong == NONE && songs.size() > 1) text = message;
            const auto& results = songs[song].results;
            for (size_t i = 0; i < results.size(); i++) { // formaty z tym samym opisem w jednym wierszu
                const bool joins = i && results[i].note == results[i - 1].note;
                if (!joins) text += text.empty() ? L"" : L"\n";
                text += std::wstring(joins ? L", " : L"") + FORMAT_NAMES[static_cast<size_t>(results[i].format)];
                if (i + 1 == results.size() || results[i + 1].note != results[i].note) text += L": " + results[i].note;
            }
            if (songs[song].state == Song::Failed) color = TEXT;
        } else if (hovered < items.size() && !items[hovered].hint.empty()) text = items[hovered].hint;
        else if (song < songs.size() && hoveredSong < songs.size()) text = songs[song].path.wstring();
        else if (!message.empty()) text = message, color = TEXT;
        else if (keyboard && focus < items.size()) text = items[focus].hint;
        write(dc, text, MARGIN, BOTTOM_Y + 2, w, HEIGHT - BOTTOM_Y - 4, Small, color, DT_LEFT | DT_WORDBREAK);
    }

    // --- obsluga ---
    void refresh() const { InvalidateRect(window, nullptr, FALSE); }
    size_t itemAt(int x, int y) const {
        for (size_t i = 0; i < items.size(); i++)
            if (x >= px(items[i].x) && x < px(items[i].x + items[i].w) && y >= px(items[i].y) && y < px(items[i].y + items[i].h)) return i;
        return NONE;
    }
    size_t songAt(int x, int y) const {
        if (x < px(MARGIN) || x >= px(WIDTH - MARGIN) || y < px(LIST_Y + 4) || y >= px(LIST_Y + 4 + SONGS * SONG_H)) return NONE;
        const size_t i = scroll + static_cast<size_t>((y - px(LIST_Y + 4)) * SONGS / px(SONGS * SONG_H));
        return i < songs.size() ? i : NONE;
    }
    void click(size_t i) {
        if (i >= items.size() || !items[i].active()) return;
        focus = i;
        message.clear(), selected = NONE;
        if (items[i].edit) SetFocus(items[i].edit);
        else if (items[i].click) items[i].click();
        syncEdits();
    }
    void move(int by, bool wrap) {
        keyboard = true;
        for (size_t n = 0, i = focus; n < items.size(); n++) {
            if (!wrap && ((by < 0 && i == 0) || (by > 0 && i + 1 == items.size()))) break;
            i = (i + items.size() + static_cast<size_t>(by)) % items.size();
            if (!items[i].active()) continue;
            focus = i;
            break;
        }
        SetFocus(items[focus].edit ? items[focus].edit : window);
        if (items[focus].edit) SendMessageW(items[focus].edit, EM_SETSEL, 0, -1);
        hovered = NONE;
        refresh();
    }
    void remove(size_t i) {
        if (busy() || i >= songs.size()) return;
        songs.erase(songs.begin() + static_cast<long long>(i));
        scroll = std::min(scroll, songs.size() > static_cast<size_t>(SONGS) ? songs.size() - SONGS : 0);
        selected = hoveredSong = NONE;
        syncEdits();
    }

    LRESULT handle(UINT m, WPARAM w, LPARAM l) {
        const int x = static_cast<int16_t>(LOWORD(l)), y = static_cast<int16_t>(HIWORD(l));
        switch (m) {
        case WM_CREATE: makeEdits(), syncEdits(); return 0;
        case WM_PAINT: {
            PAINTSTRUCT p;
            buffered(BeginPaint(window, &p), px(WIDTH), px(HEIGHT), [this](HDC dc) { draw(dc); });
            EndPaint(window, &p);
            return 0;
        }
        case WM_PRINTCLIENT: buffered(reinterpret_cast<HDC>(w), px(WIDTH), px(HEIGHT), [this](HDC dc) { draw(dc); }); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: // wylaczone pole
            SetTextColor(reinterpret_cast<HDC>(w), m == WM_CTLCOLOREDIT ? TEXT : LINE);
            SetBkColor(reinterpret_cast<HDC>(w), m == WM_CTLCOLOREDIT ? PANEL : BACK);
            SetDCBrushColor(reinterpret_cast<HDC>(w), BACK);
            return reinterpret_cast<LRESULT>(m == WM_CTLCOLOREDIT ? field : static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        case WM_COMMAND:
            if (HIWORD(w) == EN_SETFOCUS)
                for (size_t i = 0; i < items.size(); i++)
                    if (items[i].edit == reinterpret_cast<HWND>(l)) focus = i;
            if (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS) refresh();
            return 0;
        case WM_TIMER: poll(), refresh(); return 0;
        case WM_DROPFILES: {
            const auto drop = reinterpret_cast<HDROP>(w);
            std::vector<std::filesystem::path> paths;
            for (UINT i = 0, n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0); i < n; i++) {
                std::wstring name(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
                name.resize(DragQueryFileW(drop, i, name.data(), static_cast<UINT>(name.size())));
                paths.emplace_back(name);
            }
            DragFinish(drop);
            if (!busy()) addSongs(paths), syncEdits();
            refresh();
            return 0;
        }
        case WM_LBUTTONDOWN: {
            SetFocus(window);
            keyboard = false;
            if (const size_t s = songAt(x, y); s != NONE) {
                if (x >= px(removeX())) remove(s);
                else selected = selected == s ? NONE : s;
            } else click(itemAt(x, y));
            refresh();
            return 0;
        }
        case WM_LBUTTONDBLCLK: return 0;
        case WM_MOUSEMOVE: {
            const size_t i = itemAt(x, y), s = songAt(x, y);
            if (i != hovered || s != hoveredSong) {
                hovered = i, hoveredSong = s;
                refresh();
                TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, window, 0};
                TrackMouseEvent(&t);
            }
            return 0;
        }
        case WM_MOUSELEAVE: hovered = hoveredSong = NONE; refresh(); return 0;
        case WM_MOUSEWHEEL: {
            const auto most = static_cast<long long>(songs.size()) - SONGS;
            scroll = static_cast<size_t>(std::clamp<long long>(static_cast<long long>(scroll) - GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA * 3, 0, std::max(0ll, most)));
            hoveredSong = NONE;
            refresh();
            return 0;
        }
        case WM_KEYDOWN:
            switch (w) {
            case VK_LEFT:
            case VK_UP: move(-1, false); break;
            case VK_RIGHT:
            case VK_DOWN: move(1, false); break;
            case VK_SPACE:
            case VK_RETURN: keyboard = true; click(focus); refresh(); break;
            case VK_DELETE: remove(selected); refresh(); break;
            default: break;
            }
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: return DefWindowProcW(window, m, w, l);
        }
    }

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            auto* self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            self->window = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        return self ? self->handle(message, w, l) : DefWindowProcW(window, message, w, l);
    }
};
