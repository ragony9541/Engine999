#include "Window.h"
#include <imm.h>
#pragma comment(lib, "imm32.lib")
#include "Input.h"
#include "BackgroundMode.h"

#include <stdexcept>
#include <windowsx.h>

namespace e999
{
    namespace
    {
        constexpr wchar_t WindowClassName[] = L"E999WindowClass";
    }

    Window::Window(int width, int height, const wchar_t* title, HWND parent)
    {
        if (width <= 0 || height <= 0)
        {
            throw std::invalid_argument("Invalid window size.");
        }

        HINSTANCE instance = GetModuleHandleW(nullptr);

        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.lpfnWndProc = WindowProc;
        windowClass.hInstance = instance;
        windowClass.lpszClassName = WindowClassName;
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);

        if (RegisterClassExW(&windowClass) == 0)
        {
            if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            {
                throw std::runtime_error("Window class registration failed.");
            }
        }

        const DWORD style = parent ? WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS : WS_OVERLAPPEDWINDOW;

        RECT rect{ 0, 0, width, height };

        if (!AdjustWindowRectEx(&rect, style, FALSE, 0))
        {
            throw std::runtime_error("Window size adjustment failed.");
        }

        m_Handle = CreateWindowExW(
            0,
            WindowClassName,
            title,
            style,
            parent ? 0 : CW_USEDEFAULT,
            parent ? 0 : CW_USEDEFAULT,
            rect.right - rect.left,
            rect.bottom - rect.top,
            parent,
            nullptr,
            instance,
            this
        );

        if (m_Handle == nullptr)
        {
            throw std::runtime_error("Window creation failed.");
        }

        if (!parent && BackgroundMode())
        {
            // Move while still hidden so the window never flashes on a monitor.
            PlaceInBackground(m_Handle);
            ShowWindow(m_Handle, SW_SHOWNOACTIVATE);
        }
        else
        {
            ShowWindow(m_Handle, SW_SHOW);
        }
    }

    Window::~Window()
    {
        if (m_Handle != nullptr)
        {
            DestroyWindow(m_Handle);
        }
    }

    void Window::PollEvents()
    {
        MSG message{};

        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            if (message.message == WM_QUIT)
            {
                m_ShouldClose = true;
                continue;
            }

            if(filter && filter(message)) continue;
            if(message.message==WM_KEYDOWN && message.wParam==VK_ESCAPE) Input::SetKeyDown(VK_ESCAPE,true);
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }

    LRESULT CALLBACK Window::WindowProc(
        HWND handle,
        UINT message,
        WPARAM wParam,
        LPARAM lParam
    )
    {
        Window* window = reinterpret_cast<Window*>(
            GetWindowLongPtrW(handle, GWLP_USERDATA)
            );

        if (message == WM_NCCREATE)
        {
            const auto* createInfo =
                reinterpret_cast<const CREATESTRUCTW*>(lParam);

            window = static_cast<Window*>(createInfo->lpCreateParams);

            SetWindowLongPtrW(
                handle,
                GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(window)
            );
        }

        if (window != nullptr)
        {
            switch (message)
            {

            case WM_KEYDOWN:
                if(wParam==VK_ESCAPE&&window->pointer){MSG event{handle,message,wParam,lParam};if(window->pointer(event))return 0;}

            case WM_SYSKEYDOWN:
                Input::SetKeyDown(static_cast<int>(wParam), true);
                break;

            case WM_KEYUP:
            case WM_SYSKEYUP:
                Input::SetKeyDown(static_cast<int>(wParam), false);
                break;

            case WM_LBUTTONUP:
                Input::SetKeyDown(VK_LBUTTON,false);if(window->pointer){MSG event{handle,message,wParam,lParam};if(window->pointer(event))return 0;}if(GetCapture()==handle)ReleaseCapture();return 0;
            case WM_LBUTTONDOWN:
                SetFocus(handle);Input::SetKeyDown(VK_LBUTTON,true);if(window->pointer){MSG event{handle,message,wParam,lParam};if(window->pointer(event))return 0;} SetCapture(handle);if(window->pick) window->pick(GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)); return 0;
            case WM_MBUTTONDOWN:
                SetFocus(handle);SetCapture(handle);Input::ResetMouseDelta();Input::SetMousePosition(GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam));Input::SetKeyDown(VK_MBUTTON,true);return 0;
            case WM_MBUTTONUP:
                Input::SetKeyDown(VK_MBUTTON,false);Input::ResetMouseDelta();if(GetCapture()==handle)ReleaseCapture();return 0;
            case WM_MOUSEWHEEL:
                if(window->wheel){window->wheel(float(GET_WHEEL_DELTA_WPARAM(wParam))/WHEEL_DELTA);return 0;}break;
            case WM_IME_SETCONTEXT:
                if(window->composition)lParam&=~LPARAM(ISC_SHOWUICOMPOSITIONWINDOW);break;
            case WM_IME_STARTCOMPOSITION:
                if(window->composition)return 0;break;
            case WM_IME_COMPOSITION: // the committed result still arrives as WM_CHAR through DefWindowProc
                if(window->composition){
                    if(lParam&GCS_COMPSTR){std::wstring text;if(HIMC context=ImmGetContext(handle)){const LONG bytes=ImmGetCompositionStringW(context,GCS_COMPSTR,nullptr,0);if(bytes>0){text.resize(size_t(bytes)/sizeof(wchar_t));ImmGetCompositionStringW(context,GCS_COMPSTR,text.data(),DWORD(bytes));}ImmReleaseContext(handle,context);}window->composition(text);}
                    if(lParam&GCS_RESULTSTR)window->composition(L"");}
                break;
            case WM_IME_ENDCOMPOSITION:
                if(window->composition)window->composition(L"");break;
            case WM_CHAR: // UTF-16 code units, including IME-committed Hangul; game UI text input
                if(window->character){window->character(wchar_t(wParam));return 0;}break;
            case WM_RBUTTONDOWN:
                SetFocus(handle);
                SetCapture(handle);
                Input::ResetMouseDelta();
                Input::SetMousePosition(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                Input::SetKeyDown(VK_RBUTTON, true);
                return 0;

            case WM_RBUTTONUP:
                Input::SetKeyDown(VK_RBUTTON, false);
                Input::ResetMouseDelta();
                if (GetCapture() == handle)
                    ReleaseCapture();
                return 0;

            case WM_MOUSEMOVE:
                if(window->pointer){MSG event{handle,message,wParam,lParam};if(window->pointer(event))return 0;}
                Input::SetMousePosition(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                return 0;

            case WM_CAPTURECHANGED:
                if(window->pointer){MSG event{handle,message,wParam,lParam};window->pointer(event);}
                Input::SetKeyDown(VK_LBUTTON,false);Input::SetKeyDown(VK_MBUTTON,false);Input::SetKeyDown(VK_RBUTTON, false);
                Input::ResetMouseDelta();
                return 0;

            case WM_KILLFOCUS:
                if(window->pointer){MSG event{handle,message,wParam,lParam};window->pointer(event);}
                if (GetCapture() == handle)
                    ReleaseCapture();
                Input::Reset();
                break;

            case WM_CLOSE:
                window->m_ShouldClose = true;
                return 0;

            case WM_PAINT:
            {
                PAINTSTRUCT paint{};
                // D3D12 owns the window contents; only validate the paint area.
                BeginPaint(handle, &paint);
                EndPaint(handle, &paint);
                return 0;
            }

            case WM_NCDESTROY:
                window->m_Handle = nullptr;
                window->m_ShouldClose = true;
                SetWindowLongPtrW(handle, GWLP_USERDATA, 0);
                break;
            }
        }

        return DefWindowProcW(handle, message, wParam, lParam);
    }
}





