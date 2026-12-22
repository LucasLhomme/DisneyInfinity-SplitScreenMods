/*
** Splitscreen
** File description:
** RAII resource wrappers for Win32 memory protection, IAT patches, and CrabeLoader plugin registrations.
**
** Authors: @LucasLhomme
*/

#pragma once

#include <windows.h>

#include <cstddef>
#include <expected>
#include <string>
#include <utility>

#include "crabe_plugin.h"

namespace splitscreen {

    /// @brief Scope guard restoring VirtualProtect page permissions on destruction.
    class MemoryProtectGuard final {
    public:
        MemoryProtectGuard(void* address, std::size_t size, DWORD newProtect) noexcept
            : _address(address), _size(size)
        {
            if (_address && _size > 0)
                _valid = VirtualProtect(_address, _size, newProtect, &_previousProtect) != FALSE;
        }

        ~MemoryProtectGuard() noexcept
        {
            if (_valid) {
                DWORD ignored = 0;
                VirtualProtect(_address, _size, _previousProtect, &ignored);
            }
        }

        MemoryProtectGuard(const MemoryProtectGuard&) = delete;
        MemoryProtectGuard& operator=(const MemoryProtectGuard&) = delete;
        MemoryProtectGuard(MemoryProtectGuard&&) = delete;
        MemoryProtectGuard& operator=(MemoryProtectGuard&&) = delete;

        [[nodiscard]] bool valid() const noexcept { return _valid; }
        [[nodiscard]] explicit operator bool() const noexcept { return _valid; }

    private:
        void* _address = nullptr;
        std::size_t _size = 0;
        DWORD _previousProtect = 0;
        bool _valid = false;
    };

    /// @brief RAII owner for a single patched Import Address Table (IAT) slot.
    /// Restores the original imported function pointer automatically when destroyed or reset.
    class IatPatch final {
    public:
        IatPatch() noexcept = default;

        IatPatch(IatPatch&& other) noexcept
            : _slot(std::exchange(other._slot, nullptr)),
              _original(std::exchange(other._original, nullptr))
        {
        }

        IatPatch& operator=(IatPatch&& other) noexcept
        {
            if (this != &other) {
                restore();
                _slot = std::exchange(other._slot, nullptr);
                _original = std::exchange(other._original, nullptr);
            }
            return *this;
        }

        ~IatPatch() noexcept { restore(); }

        IatPatch(const IatPatch&) = delete;
        IatPatch& operator=(const IatPatch&) = delete;

        /// @brief Installs `replacement` into `slot` and returns an owning RAII patch or a Win32 error code.
        [[nodiscard]] static std::expected<IatPatch, DWORD> install(void** slot, void* replacement) noexcept
        {
            if (!slot || !replacement)
                return std::unexpected(ERROR_INVALID_PARAMETER);

            MemoryProtectGuard protect(slot, sizeof(void*), PAGE_READWRITE);
            if (!protect)
                return std::unexpected(GetLastError());

            IatPatch patch;
            patch._slot = slot;
            patch._original = *slot;
            *slot = replacement;
            return patch;
        }

        /// @brief Restores the original IAT pointer if currently patched.
        void restore() noexcept
        {
            if (!_slot || !_original)
                return;

            MemoryProtectGuard protect(_slot, sizeof(void*), PAGE_READWRITE);
            if (protect)
                *_slot = _original;
            _slot = nullptr;
            _original = nullptr;
        }

        [[nodiscard]] bool active() const noexcept { return _slot != nullptr; }
        [[nodiscard]] void* original() const noexcept { return _original; }

        template <class Fn>
        [[nodiscard]] Fn originalAs() const noexcept
        {
            return reinterpret_cast<Fn>(_original);
        }

    private:
        void** _slot = nullptr;
        void* _original = nullptr;
    };

    /// @brief RAII owner for all detours installed by this plugin through CrabeLoader's hook registry.
    class PluginHooks final {
    public:
        PluginHooks() noexcept = default;

        explicit PluginHooks(const CrabePluginApi* api) noexcept : _api(api) {}

        PluginHooks(PluginHooks&& other) noexcept
            : _api(std::exchange(other._api, nullptr))
        {
        }

        PluginHooks& operator=(PluginHooks&& other) noexcept
        {
            if (this != &other) {
                removeAll();
                _api = std::exchange(other._api, nullptr);
            }
            return *this;
        }

        ~PluginHooks() noexcept { removeAll(); }

        PluginHooks(const PluginHooks&) = delete;
        PluginHooks& operator=(const PluginHooks&) = delete;

        /// @brief Installs one detour through CrabeLoader's hook registry.
        [[nodiscard]] bool install(void* target, void* detour, void** original, const char* name) const noexcept
        {
            if (!_api || !_api->installHook)
                return false;
            return _api->installHook(_api, target, detour, original, name) != 0;
        }

        /// @brief Removes all hooks owned by this plugin.
        void removeAll() noexcept
        {
            if (_api && _api->removeHooks)
                _api->removeHooks(_api);
            _api = nullptr;
        }

    private:
        const CrabePluginApi* _api = nullptr;
    };

    /// @brief RAII subscription to CrabeLoader shared value changes for a key prefix.
    class ValueSubscription final {
    public:
        ValueSubscription() noexcept = default;

        ValueSubscription(const CrabePluginApi* api, std::string prefix, CrabeValueChangedFn callback, void* user)
            : _api(api), _prefix(std::move(prefix))
        {
            if (_api && _api->onValueChanged && callback)
                _active = _api->onValueChanged(_api, _prefix.c_str(), callback, user) != 0;
        }

        ValueSubscription(ValueSubscription&& other) noexcept
            : _api(std::exchange(other._api, nullptr)),
              _prefix(std::move(other._prefix)),
              _active(std::exchange(other._active, false))
        {
        }

        ValueSubscription& operator=(ValueSubscription&& other) noexcept
        {
            if (this != &other) {
                reset();
                _api = std::exchange(other._api, nullptr);
                _prefix = std::move(other._prefix);
                _active = std::exchange(other._active, false);
            }
            return *this;
        }

        ~ValueSubscription() noexcept { reset(); }

        ValueSubscription(const ValueSubscription&) = delete;
        ValueSubscription& operator=(const ValueSubscription&) = delete;

        /// @brief Unsubscribes from the shared value watcher if active.
        void reset() noexcept
        {
            if (_active && _api && _api->onValueChanged)
                _api->onValueChanged(_api, _prefix.c_str(), nullptr, nullptr);
            _active = false;
            _api = nullptr;
        }

        [[nodiscard]] bool active() const noexcept { return _active; }

    private:
        const CrabePluginApi* _api = nullptr;
        std::string _prefix;
        bool _active = false;
    };

} // namespace splitscreen
