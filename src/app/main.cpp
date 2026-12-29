// NesVrc6Export: utwory MIDI jako dzwiek, modul FamiTrackera, NSF albo kartridz .nes. Bez opcji otwiera okno.
#include "CommandLine.h"
#include "Window.h"

int wmain(int argc, wchar_t** argv) {
    std::vector<std::wstring> args(argv + 1, argv + argc);
    try {
        CommandLine line(args);
        if (!line.wantsWindow()) return line.run();
        // Program konsolowy, zeby dzialal z wiersza polecen; Windows 11 nie otwiera mu konsoli z Eksploratora (app.manifest), starszy otwiera wlasna.
        std::array<DWORD, 2> list{};
        if (GetConsoleProcessList(list.data(), 2) == 1) FreeConsole();
        return Window({args.begin(), args.end()}).run();
    } catch (const std::exception& e) {
        fputs(e.what(), stderr);
        return 1;
    }
}
