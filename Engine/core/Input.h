#pragma once

namespace e999
{
    class Input
    {
    public:
        static void BeginFrame();


        static void SetKeyDown(int key, bool down);

        static bool IsKeyDown(int key);
        static bool IsKeyPressed(int key);

        static void Reset();
        static void SetMousePosition(int x, int y);
        static void ResetMouseDelta();
        static int MouseDeltaX();
        static int MouseDeltaY();

    private:
        static int s_MouseX;
        static int s_MouseY;
        static int s_MouseDeltaX;
        static int s_MouseDeltaY;
        static bool s_HasMousePosition;
        static bool s_Keys[256];
        static bool s_Pressed[256];
    };
}
