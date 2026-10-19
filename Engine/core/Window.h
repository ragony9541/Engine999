#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <string>
#include <Windows.h>
#include <functional>

namespace e999
{
    class Window
    {
    public:
        Window(int width, int height, const wchar_t* title, HWND parent = nullptr);
        ~Window();

        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        void PollEvents();
        std::function<void(int,int)> pick;std::function<void(float)> wheel;std::function<void(wchar_t)> character;
        // IME composition in progress (e.g. a Hangul syllable being typed); empty when it ends or commits.
        // When set, the system composition window is hidden so the game draws the text itself.
        std::function<void(const std::wstring&)> composition;
        std::function<bool(const MSG&)> filter;
        std::function<bool(const MSG&)> pointer;

        bool ShouldClose() const
        {
            return m_ShouldClose;
        }

        HWND GetNativeHandle() const
        {
            return m_Handle;
        }

    private:
        static LRESULT CALLBACK WindowProc(
            HWND handle,
            UINT message,
            WPARAM wParam,
            LPARAM lParam
        );

        HWND m_Handle = nullptr;
        bool m_ShouldClose = false;
    };
}
