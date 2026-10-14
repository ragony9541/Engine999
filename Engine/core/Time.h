#pragma once

namespace e999
{
    class Time
    {
    public:
        static void Update();

        static double DeltaTime();

        static double ElapsedTime();

    private:
        static double s_DeltaTime;
        static double s_ElapsedTime;
    };
}