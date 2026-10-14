#include "Input.h"

namespace e999
{
    int Input::s_MouseX = 0;
    int Input::s_MouseY = 0;
    int Input::s_MouseDeltaX = 0;
    int Input::s_MouseDeltaY = 0;
    bool Input::s_HasMousePosition = false;

    void Input::SetMousePosition(int x, int y)
    {
        if (s_HasMousePosition)
        {
            s_MouseDeltaX += x - s_MouseX;
            s_MouseDeltaY += y - s_MouseY;
        }
        s_MouseX = x;
        s_MouseY = y;
        s_HasMousePosition = true;
    }

    void Input::ResetMouseDelta()
    {
        s_MouseDeltaX = 0;
        s_MouseDeltaY = 0;
        s_HasMousePosition = false;
    }

    int Input::MouseDeltaX() { return s_MouseDeltaX; }
    int Input::MouseDeltaY() { return s_MouseDeltaY; }

    bool Input::s_Keys[256] = {};
    bool Input::s_Pressed[256] = {};

    void Input::BeginFrame()
    {
        s_MouseDeltaX = 0;
        s_MouseDeltaY = 0;
        for (int i = 0; i < 256; ++i)
        {
            s_Pressed[i] = false;
        }
    }

    void Input::SetKeyDown(int key, bool down)
    {
        if (key < 0 || key >= 256)
        {
            return;
        }

        if (down && !s_Keys[key])
        {
            s_Pressed[key] = true;
        }

        s_Keys[key] = down;
    }

    bool Input::IsKeyDown(int key)
    {
        if (key < 0 || key >= 256)
        {
            return false;
        }

        return s_Keys[key];
    }

    bool Input::IsKeyPressed(int key)
    {
        if (key < 0 || key >= 256)
        {
            return false;
        }

        return s_Pressed[key];
    }

    void Input::Reset()
    {
        ResetMouseDelta();
        for (int i = 0; i < 256; ++i)
        {
            s_Keys[i] = false;
            s_Pressed[i] = false;
        }
    }
}

