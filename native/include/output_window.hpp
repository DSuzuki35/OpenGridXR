#pragma once
#include <algorithm>
#include <windows.h>
#include <windowsx.h>
namespace og {
inline void sizeOutputClient(HWND window, unsigned width, unsigned height) {
    RECT rect{0, 0, LONG(width), LONG(height)};
    const auto style = DWORD(GetWindowLongPtrW(window, GWL_STYLE));
    const auto extended = DWORD(GetWindowLongPtrW(window, GWL_EXSTYLE));
    // Borderless keeps WS_THICKFRAME for Windows' resize loop, but its
    // WM_NCCALCSIZE handler removes the nonclient frame entirely.
    if (!(style & WS_POPUP))
        AdjustWindowRectExForDpi(&rect, style, FALSE, extended, GetDpiForWindow(window));
    SetWindowPos(window, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}
inline LRESULT borderlessHitTest(HWND window, LPARAM point) {
    RECT rect{}; GetWindowRect(window, &rect);
    const int grip = std::max(6, MulDiv(8, GetDpiForWindow(window), 96));
    const int x = GET_X_LPARAM(point), y = GET_Y_LPARAM(point);
    const bool left = x < rect.left + grip, right = x >= rect.right - grip;
    const bool top = y < rect.top + grip, bottom = y >= rect.bottom - grip;
    if (top) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
    if (bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
    return left ? HTLEFT : right ? HTRIGHT : HTCAPTION;
}
}
