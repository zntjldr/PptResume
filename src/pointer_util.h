// pointer_util.h — small helpers for unified WM_POINTER input (mouse, touch, pen).
//
// The app calls EnableMouseInPointer(TRUE) once at start-up, so mouse input
// arrives as WM_POINTER* messages just like touch and pen. That gives us
// immediate press feedback and generous touch slop on a touch screen while
// keeping the exact same code path for a mouse.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <windowsx.h>

#ifndef WM_POINTERUPDATE
#define WM_POINTERUPDATE 0x0245
#define WM_POINTERDOWN 0x0246
#define WM_POINTERUP 0x0247
#define WM_POINTERENTER 0x0249
#define WM_POINTERLEAVE 0x024A
#define WM_POINTERACTIVATE 0x024B
#define WM_POINTERCAPTURECHANGED 0x024C
#define WM_POINTERWHEEL 0x024E
#endif

#ifndef PA_NOACTIVATE
#define PA_NOACTIVATE 3
#endif

// Pointer id carried in the low word of wParam for WM_POINTER* messages.
inline UINT32 PointerIdFromWParam(WPARAM wParam) {
    return static_cast<UINT32>(LOWORD(wParam));
}

// Converts the pointer's current screen position to client coordinates.
inline bool PointerClientPos(HWND hwnd, UINT32 pointerId, POINT& out) {
    POINTER_INFO pi{};
    if (!GetPointerInfo(pointerId, &pi)) return false;
    out.x = pi.ptPixelLocation.x;
    out.y = pi.ptPixelLocation.y;
    return ScreenToClient(hwnd, &out) != FALSE;
}

// True for touch and pen pointers, false for a mouse (or when unknown).
inline bool PointerIsTouch(UINT32 pointerId) {
    POINTER_INPUT_TYPE type = PT_MOUSE;
    if (!GetPointerType(pointerId, &type)) return false;
    return type != PT_MOUSE;
}

inline int PointerWheelDelta(WPARAM wParam) {
    return GET_WHEEL_DELTA_WPARAM(wParam);
}
