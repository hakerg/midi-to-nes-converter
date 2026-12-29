#pragma once
#include <algorithm>
#include <array>
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// ============================================================================
// Wyglad okien wtyczki i eksportera: kolory, czcionki i proste ksztalty w GDI. Wspolrzedne sa w pikselach przy 96 DPI.
// ============================================================================
class Canvas {
public:
    enum Font { Title, Strong, Body, Small };
    static constexpr COLORREF BACK = RGB(26, 27, 32), PANEL = RGB(37, 39, 46), LINE = RGB(66, 69, 80), TEXT = RGB(236, 237, 241), DIM = RGB(163, 167, 180), ACCENT = RGB(229, 79, 71),
                              GOOD = RGB(98, 196, 126), WARN = RGB(233, 180, 76);

protected:
    static constexpr std::array<int, 4> FONT_SIZE = {20, 14, 13, 12};
    static constexpr UINT LEFT = DT_LEFT | DT_VCENTER | DT_SINGLELINE, RIGHT = DT_RIGHT | DT_VCENTER | DT_SINGLELINE, CENTER = DT_CENTER | DT_VCENTER | DT_SINGLELINE;

    int dpi = systemDpi();
    std::array<HFONT, 4> fonts{};

    static int systemDpi() {
        const HDC dc = GetDC(nullptr);
        const int d = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
        if (dc) ReleaseDC(nullptr, dc);
        return std::clamp(d, 96, 384);
    }
    int px(int v) const { return MulDiv(v, dpi, 96); }

    void makeFonts() {
        freeFonts();
        for (size_t i = 0; i < fonts.size(); i++)
            fonts[i] = CreateFontW(-px(FONT_SIZE[i]), 0, 0, 0, i == Title || i == Strong ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    }
    void freeFonts() {
        for (HFONT& f : fonts) {
            if (f) DeleteObject(f);
            f = nullptr;
        }
    }

    void fill(HDC dc, int x, int y, int w, int h, COLORREF color) const {
        const RECT r{px(x), px(y), px(x + w), px(y + h)};
        SetDCBrushColor(dc, color);
        FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    void round(HDC dc, int x, int y, int w, int h, int radius, COLORREF color) const { round(dc, x, y, w, h, radius, color, color); }
    void round(HDC dc, int x, int y, int w, int h, int radius, COLORREF color, COLORREF edge) const {
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(DC_PEN));
        SetDCBrushColor(dc, color);
        SetDCPenColor(dc, edge);
        RoundRect(dc, px(x), px(y), px(x + w), px(y + h), px(radius * 2), px(radius * 2));
    }
    void write(HDC dc, const std::wstring& text, int x, int y, int w, int h, Font font, COLORREF color, UINT format = LEFT) const {
        RECT r{px(x), px(y), px(x + w), px(y + h)};
        SelectObject(dc, fonts[font]);
        SetTextColor(dc, color);
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r, format | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

    // Rysuje bez migotania: najpierw w pamieci. `width`, `height` w pikselach.
    template <class Draw> static void buffered(HDC target, int width, int height, Draw&& draw) {
        const HDC dc = CreateCompatibleDC(target);
        const HBITMAP bitmap = CreateCompatibleBitmap(target, width, height);
        const HGDIOBJ old = SelectObject(dc, bitmap);
        const int state = SaveDC(dc);
        SetBkMode(dc, TRANSPARENT);
        draw(dc);
        RestoreDC(dc, state);
        BitBlt(target, 0, 0, width, height, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
    }
};
