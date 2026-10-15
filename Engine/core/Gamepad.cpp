#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Gamepad.h"
#include <windows.h>
#include <Xinput.h>
#include <algorithm>
#include <cmath>

namespace e999
{
    namespace
    {
        float Stick(SHORT value, SHORT deadZone)
        {
            const float magnitude = std::abs(float(value));
            if (magnitude <= deadZone) return 0.0f;
            const float scaled = std::min(1.0f, (magnitude - deadZone) / (32767.0f - deadZone));
            return value < 0 ? -scaled : scaled;
        }
        float Trigger(BYTE value)
        {
            return value <= XINPUT_GAMEPAD_TRIGGER_THRESHOLD ? 0.0f : float(value - XINPUT_GAMEPAD_TRIGGER_THRESHOLD) / float(255 - XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
        }
    }

    GamepadInput::~GamepadInput() { StopAll(); }

    void GamepadInput::Poll(std::array<GamepadState, MaxPads>& pads, bool focus)
    {
        const std::uint64_t now = GetTickCount64();
        for (unsigned pad = 0; pad < MaxPads; ++pad)
        {
            GamepadState state;
            if (m_Connected[pad] || now >= m_NextScan[pad])
            {
                XINPUT_STATE input{};
                m_Connected[pad] = XInputGetState(pad, &input) == ERROR_SUCCESS;
                if (!m_Connected[pad]) m_NextScan[pad] = now + 2000;
                state.connected = m_Connected[pad];
                if (state.connected && focus)
                {
                    const auto& g = input.Gamepad;
                    state.buttons = g.wButtons;
                    state.leftX = Stick(g.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
                    state.leftY = Stick(g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
                    state.rightX = Stick(g.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
                    state.rightY = Stick(g.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
                    state.leftTrigger = Trigger(g.bLeftTrigger);
                    state.rightTrigger = Trigger(g.bRightTrigger);
                }
            }
            pads[pad] = state;
        }
    }

    void GamepadInput::Rumble(unsigned pad, float low, float high)
    {
        if (pad >= MaxPads || !m_Connected[pad]) return;
        const std::array<std::uint16_t, 2> motors{ std::uint16_t(std::clamp(low, 0.0f, 1.0f) * 65535), std::uint16_t(std::clamp(high, 0.0f, 1.0f) * 65535) };
        if (motors == m_Motors[pad]) return;
        XINPUT_VIBRATION vibration{ motors[0], motors[1] };
        if (XInputSetState(pad, &vibration) == ERROR_SUCCESS) m_Motors[pad] = motors;
    }

    void GamepadInput::StopAll()
    {
        for (unsigned pad = 0; pad < MaxPads; ++pad)
            if (m_Motors[pad][0] || m_Motors[pad][1]) { XINPUT_VIBRATION off{}; XInputSetState(pad, &off); m_Motors[pad] = {}; }
    }
}
