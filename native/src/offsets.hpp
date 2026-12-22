/*
** Splitscreen
** File description:
** Verified RVAs, vtable offsets, and constants for DisneyInfinity3.exe (Gold Edition Steam 1.0).
**
** Authors: @LucasLhomme
*/

#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>

namespace splitscreen {

    /// @brief Metadata and verified binary layout constants for DisneyInfinity3.exe.
    namespace offsets {

        inline constexpr const char* kPluginVersion = "1.0.0";
        inline constexpr std::uint32_t kExeTimeDateStamp = 0x5851C5D1u;

        // Verified RVAs relative to DisneyInfinity3.exe image base.
        inline constexpr std::uintptr_t kInterceptControls = 0x679910u;
        inline constexpr std::uintptr_t kInput = 0x1D40194u;
        inline constexpr std::uintptr_t kPlayers = 0x1E5F540u;
        inline constexpr std::uintptr_t kFrontend = 0x1E8AA20u;
        inline constexpr std::uintptr_t kFrontendLayer = 0x1E89E88u;
        inline constexpr std::uintptr_t kGetScreenFromScreenHandle = 0x114FED0u;
        inline constexpr std::uintptr_t kMapPositionToLayout = 0x1152900u;
        inline constexpr std::uintptr_t kInFrontend = 0x11E91F0u;
        inline constexpr std::uintptr_t kIsPlayerDropInEnabled = 0xFA40A0u;
        inline constexpr std::uintptr_t kSetSplitScreenVertical = 0xF773C0u;
        inline constexpr std::uintptr_t kPrimaryLocalPlayerId = 0xF80740u;
        inline constexpr std::uintptr_t kFlashGetTranslation = 0x3F5270u;
        inline constexpr std::uintptr_t kTranslatorTranslate = 0x2952D0u;
        inline constexpr std::uintptr_t kTranslator = 0x1E02324u;
        inline constexpr std::uintptr_t kGloballyReturnKeyIfMissing = 0x1E01DC9u;
        inline constexpr std::uintptr_t kKeyWatcherValue = 0xFB2CF0u;
        inline constexpr std::uintptr_t kPointerWatcherValue = 0xFBE5F0u;
        inline constexpr std::uintptr_t kXInputGetStateIat = 0x16E3488u;
        inline constexpr std::uintptr_t kXInputGetCapabilitiesIat = 0x16E348Cu;

        // Verified vtable / struct offsets.
        inline constexpr std::size_t kLoopHandleAddingRuntimePlayer = 0xACu;
        inline constexpr std::size_t kInputControllerCount = 0x70u;
        inline constexpr std::size_t kInputGetController = 0x74u;
        inline constexpr std::size_t kInputIsControllerLocked = 0x88u;
        inline constexpr std::size_t kInputUnlockedController = 0x98u;
        inline constexpr std::size_t kInputUsedPrimaryControllerLast = 0xB4u;
        inline constexpr std::size_t kControllerDeviceName = 0x08u;
        inline constexpr std::size_t kControllerConnected = 0x10u;
        inline constexpr std::size_t kControllerButtonReleased = 0x1Cu;
        inline constexpr std::size_t kPlayersCount = 0x90u;
        inline constexpr std::size_t kScreenNameOffset = 0x0Cu;

        // Gameplay and polling parameters.
        inline constexpr int kStartButton = 13;
        inline constexpr int kMaxControllers = 16;
        inline constexpr unsigned kRequestCooldownFrames = 90u;
        inline constexpr unsigned kPadPollIntervalFrames = 60u;
        inline constexpr int kJoinWaitFrames = 120;
        inline constexpr DWORD kSecondaryPadIndex = 1u;
        inline constexpr DWORD kMaxXInputSlots = 4u;

    } // namespace offsets

    /// @brief Resolves an RVA relative to the host module base.
    template <class T>
    [[nodiscard]] T atRva(std::uintptr_t base, std::uintptr_t rva) noexcept
    {
        return reinterpret_cast<T>(base + rva);
    }

    /// @brief Reads a virtual function pointer from an object's vtable at the given byte offset.
    template <class T>
    [[nodiscard]] T virtualAt(void* object, std::size_t offset) noexcept
    {
        return reinterpret_cast<T>((*reinterpret_cast<void***>(object))[offset / sizeof(void*)]);
    }

} // namespace splitscreen
