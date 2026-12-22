/*
** Splitscreen
** File description:
** Thread-safe virtual XInput pad and slot-0-to-slot-1 routing state for local splitscreen.
**
** Authors: @LucasLhomme
*/

#pragma once

#include <windows.h>
#include <Xinput.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include "offsets.hpp"

namespace splitscreen {

    /// @brief Encapsulates both the virtual test pad on XInput slot 1 and optional pad 0 -> slot 1 routing.
    class VirtualPad final {
    public:
        using GetStateFn = DWORD(WINAPI*)(DWORD index, XINPUT_STATE* state);
        using GetCapabilitiesFn = DWORD(WINAPI*)(DWORD index, DWORD flags, XINPUT_CAPABILITIES* caps);

        /// @brief Enables or disables routing physical XInput slot 0 to Player 2's slot.
        /// Enabling routing turns off the virtual test pad so the two modes never conflict.
        void setRoutePad0(bool enable) noexcept
        {
            _routePad0ToP2.store(enable);
            if (enable)
                clearTestPad();
        }

        [[nodiscard]] bool routingPad0() const noexcept { return _routePad0ToP2.load(); }

        /// @brief Parses "off", "on", or "<buttons hex> [lx ly [polls]]" into the virtual pad state.
        void applyCommand(std::string_view text) noexcept
        {
            if (text.empty() || text == "off") {
                clearTestPad();
                return;
            }
            unsigned buttons = 0;
            int lx = 0;
            int ly = 0;
            int polls = 0;
            if (text != "on") {
                const std::string copy(text);
                sscanf_s(copy.c_str(), "%x %d %d %d", &buttons, &lx, &ly, &polls);
            }
            const auto packedSticks = (static_cast<std::int32_t>(static_cast<std::uint16_t>(ly)) << 16) |
                                      static_cast<std::uint16_t>(lx);
            _sticks.store(packedSticks);
            _buttons.store(buttons);
            _holdPolls.store(polls);
            _enabled.store(true);
        }

        /// @brief Returns a bitmask of physically connected XInput slots (0..3).
        [[nodiscard]] unsigned connectedMask(GetStateFn original) const noexcept
        {
            if (!original)
                return 0u;
            unsigned mask = 0u;
            XINPUT_STATE state{};
            for (DWORD slot = 0u; slot < offsets::kMaxXInputSlots; ++slot) {
                if (original(slot, &state) == ERROR_SUCCESS)
                    mask |= (1u << slot);
            }
            return mask;
        }

        /// @brief Handles XInputGetState according to the active routing or virtual pad mode.
        [[nodiscard]] DWORD getState(DWORD index, XINPUT_STATE* state, GetStateFn original) noexcept
        {
            if (!original)
                return ERROR_DEVICE_NOT_CONNECTED;

            if (_routePad0ToP2.load()) {
                if (index == 0u)
                    return ERROR_DEVICE_NOT_CONNECTED;
                if (index == offsets::kSecondaryPadIndex) {
                    const DWORD res = original(0u, state);
                    return (res == ERROR_DEVICE_NOT_CONNECTED) ? original(index, state) : res;
                }
            }

            if (index != offsets::kSecondaryPadIndex || !_enabled.load() || !state)
                return original(index, state);

            std::memset(state, 0, sizeof(*state));
            state->dwPacketNumber = ++_packet;
            const int hold = _holdPolls.load();
            if (hold > 0 && _holdPolls.fetch_sub(1) == 1)
                _buttons.store(0u);
            state->Gamepad.wButtons = static_cast<WORD>(_buttons.load());
            const std::int32_t sticks = _sticks.load();
            state->Gamepad.sThumbLX = static_cast<SHORT>(sticks & 0xFFFF);
            state->Gamepad.sThumbLY = static_cast<SHORT>((sticks >> 16) & 0xFFFF);
            return ERROR_SUCCESS;
        }

        /// @brief Handles XInputGetCapabilities mirroring getState routing.
        [[nodiscard]] DWORD getCapabilities(DWORD index, DWORD flags, XINPUT_CAPABILITIES* caps,
                                            GetCapabilitiesFn original) const noexcept
        {
            if (!original)
                return ERROR_DEVICE_NOT_CONNECTED;

            if (_routePad0ToP2.load()) {
                if (index == 0u)
                    return ERROR_DEVICE_NOT_CONNECTED;
                if (index == offsets::kSecondaryPadIndex) {
                    const DWORD res = original(0u, flags, caps);
                    return (res == ERROR_DEVICE_NOT_CONNECTED) ? original(index, flags, caps) : res;
                }
            }

            if (index != offsets::kSecondaryPadIndex || !_enabled.load() || !caps)
                return original(index, flags, caps);

            std::memset(caps, 0, sizeof(*caps));
            caps->Type = XINPUT_DEVTYPE_GAMEPAD;
            caps->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
            return ERROR_SUCCESS;
        }

        /// @brief Disables both routing and the virtual test pad.
        void reset() noexcept
        {
            _routePad0ToP2.store(false);
            clearTestPad();
        }

    private:
        void clearTestPad() noexcept
        {
            _enabled.store(false);
            _buttons.store(0u);
            _sticks.store(0);
            _holdPolls.store(0);
        }

        std::atomic<bool> _routePad0ToP2{false};
        std::atomic<bool> _enabled{false};
        std::atomic<std::uint32_t> _buttons{0u};
        std::atomic<std::int32_t> _sticks{0};
        std::atomic<int> _holdPolls{0};
        std::atomic<DWORD> _packet{0u};
    };

} // namespace splitscreen
