#include "Time.h"

#include <chrono>

namespace e999
{
    using Clock = std::chrono::steady_clock;

    static Clock::time_point s_StartTime = Clock::now();
    static Clock::time_point s_LastFrame = s_StartTime;

    double Time::s_DeltaTime = 0.0;
    double Time::s_ElapsedTime = 0.0;

    void Time::Update()
    {
        const auto now = Clock::now();

        s_DeltaTime =
            std::chrono::duration<double>(now - s_LastFrame).count();

        s_ElapsedTime =
            std::chrono::duration<double>(now - s_StartTime).count();

        s_LastFrame = now;
    }

    double Time::DeltaTime()
    {
        return s_DeltaTime;
    }

    double Time::ElapsedTime()
    {
        return s_ElapsedTime;
    }
}