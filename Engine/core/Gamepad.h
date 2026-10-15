#pragma once
#include <array>
#include <cstdint>

namespace e999
{
    // XInput controller state for scripts (B-1). Sticks are -1..1 with the XInput dead zones
    // removed, triggers 0..1. Buttons use the XINPUT_GAMEPAD_* bit values.
    struct GamepadState
    {
        bool connected = false;
        std::uint16_t buttons = 0;
        float leftX = 0, leftY = 0, rightX = 0, rightY = 0, leftTrigger = 0, rightTrigger = 0;
    };

    class GamepadInput
    {
    public:
        static constexpr unsigned MaxPads = 4;
        ~GamepadInput();
        // Polls connected pads every call; empty slots are rescanned every 2 s because
        // XInputGetState on a missing pad costs milliseconds. Without focus all input is neutral.
        void Poll(std::array<GamepadState, MaxPads>& pads, bool focus);
        // Motor speeds 0..1 (low-frequency left, high-frequency right). Applied only on change.
        void Rumble(unsigned pad, float low, float high);
        void StopAll();

    private:
        std::array<std::uint64_t, MaxPads> m_NextScan{};
        std::array<bool, MaxPads> m_Connected{};
        std::array<std::array<std::uint16_t, 2>, MaxPads> m_Motors{};
    };
}
