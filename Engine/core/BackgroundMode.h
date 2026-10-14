#pragma once
#include <windows.h>

namespace e999 {
// E999_BACKGROUND=1 keeps test/validation windows from interrupting the user:
// they open without activation, never go topmost or take focus, and sit just
// outside the virtual desktop. Screenshots then use PrintWindow instead of
// copying the screen.
inline bool BackgroundMode(){
    static const bool enabled=[]{wchar_t value[8]{};return GetEnvironmentVariableW(L"E999_BACKGROUND",value,8)>0&&value[0]!=L'0';}();
    return enabled;
}
// Moves a top-level window outside every monitor without activating it.
inline void PlaceInBackground(HWND window){
    const int right=GetSystemMetrics(SM_XVIRTUALSCREEN)+GetSystemMetrics(SM_CXVIRTUALSCREEN);
    SetWindowPos(window,HWND_BOTTOM,right+64,GetSystemMetrics(SM_YVIRTUALSCREEN),0,0,SWP_NOSIZE|SWP_NOACTIVATE);
}
// For tests that must stay on a monitor (screen-projected overlays): keep the
// window behind everything else and never activate it.
inline void SendToBottom(HWND window){SetWindowPos(window,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);}
// Foreground request that is skipped in background mode.
inline void RequestForeground(HWND window){
    if(BackgroundMode()){PlaceInBackground(window);return;}
    SetForegroundWindow(window);SetFocus(window);
}
}
