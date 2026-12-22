/*
** Splitscreen
** File description:
** splitscreen.asi: brings back the console drop-in the PC build compiled out (Start on a free pad adds Player 2).
** Talks to the mod's Lua through CrabeLoader shared values; holds every DisneyInfinity3.exe address the mod needs.
**
** Authors: @LucasLhomme
*/

#include <windows.h>
#include <Xinput.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string_view>

#include "crabe_plugin.h"
#include "offsets.hpp"
#include "raii_guards.hpp"
#include "virtual_pad.hpp"

namespace splitscreen {

    namespace {

        using InterceptControlsFn = bool(__thiscall*)(void* loop);
        using HandleAddingFn = void(__thiscall*)(void* loop, int pad);
        using CountFn = unsigned(__thiscall*)(void* self);
        using IndexBoolFn = bool(__thiscall*)(void* self, int index);
        using IndexPtrFn = void*(__thiscall*)(void* self, int index);
        using NameFn = const char*(__thiscall*)(void* self);
        using BoolFn = bool(__thiscall*)(void* self);
        using SetBoolFn = void(__thiscall*)(void* self, bool value);
        using ButtonFn = bool(__thiscall*)(void* self, int button, int shared);
        using PlayerIdFn = int(__thiscall*)(void* players);
        using WatcherValueFn = void*(__thiscall*)(void* watcher, void* out, float dt, int* mapper);
        using GetScreenFn = void*(__thiscall*)(void* frontendLayer, int handle);
        using MapPositionToLayoutFn = void(__thiscall*)(void* screen, const float* screenPos, float* viewportPos,
                                                        const int* screenHandle);
        using FlashGetTranslationFn = const char*(__cdecl*)(const char* const* originalKey,
                                                            const char* const* mainKey,
                                                            const char* const* ctrlKey,
                                                            bool hasCtrlKey, int playerId);
        using TranslatorTranslateFn = const char*(__thiscall*)(void* translator, const char* key,
                                                               bool returnKeyIfMissing, bool isAltController);

        /// @brief Restores a plain flag byte on scope exit.
        class ScopedFlagReset final {
        public:
            explicit ScopedFlagReset(bool* flag) noexcept
                : _flag(flag), _previous(flag ? *flag : false)
            {
                if (_flag)
                    *_flag = false;
            }

            ~ScopedFlagReset() noexcept
            {
                if (_flag)
                    *_flag = _previous;
            }

            ScopedFlagReset(const ScopedFlagReset&) = delete;
            ScopedFlagReset& operator=(const ScopedFlagReset&) = delete;
            ScopedFlagReset(ScopedFlagReset&&) = delete;
            ScopedFlagReset& operator=(ScopedFlagReset&&) = delete;

        private:
            bool* _flag = nullptr;
            bool _previous = false;
        };

        /// @brief Plain POD payload passed through CrabeLoader's SEH guardedCall boundary.
        struct TickResult {
            void* loop = nullptr;
            int joinRequest = -1;
            int joinedPad = -1;
            int dropInEnabled = 0;
            unsigned playerCount = 0u;
        };

        [[nodiscard]] bool isTruthy(std::string_view value) noexcept
        {
            return value == "on" || value == "1" || value == "true";
        }

        [[nodiscard]] bool isVirtualReaderScreen(const void* screen) noexcept
        {
            if (!screen)
                return false;
            const char* name = *reinterpret_cast<const char* const*>(static_cast<const char*>(screen)
                                                                     + offsets::kScreenNameOffset);
            if (!name)
                return false;
            constexpr std::string_view kPrefix = "VirtualReaderPC_";
            for (std::size_t i = 0u; i < kPrefix.size(); ++i) {
                const unsigned char ch = static_cast<unsigned char>(name[i]);
                if (ch == '\0')
                    return false;
                const unsigned char lowerA = (ch >= 'A' && ch <= 'Z') ? static_cast<unsigned char>(ch + 32) : ch;
                const unsigned char ref = static_cast<unsigned char>(kPrefix[i]);
                const unsigned char lowerB = (ref >= 'A' && ref <= 'Z') ? static_cast<unsigned char>(ref + 32) : ref;
                if (lowerA != lowerB)
                    return false;
            }
            return true;
        }

        // Trampolines filled by CrabeLoader's hook registry; kept outside the class because detours are C callbacks.
        InterceptControlsFn g_interceptOriginal = nullptr;
        WatcherValueFn g_keyWatcherOriginal = nullptr;
        WatcherValueFn g_pointerWatcherOriginal = nullptr;
        MapPositionToLayoutFn g_mapPositionOriginal = nullptr;
        FlashGetTranslationFn g_flashGetTranslationOriginal = nullptr;

    } // namespace

    class SplitscreenPlugin;
    extern std::unique_ptr<SplitscreenPlugin> g_plugin;

    /// @brief Owns all hooks, IAT patches, input routing state, and shared-value subscriptions (Rule of 0).
    class SplitscreenPlugin final {
    public:
        explicit SplitscreenPlugin(const CrabePluginApi* api) noexcept
            : _api(api),
              _base(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)))
        {
        }

        /// @brief Validates the target executable and installs hooks, IAT patches, and command watchers.
        [[nodiscard]] bool start()
        {
            CrabeEnvInfo env{};
            env.size = sizeof(env);
            if (!_api->getEnvInfo(_api, &env) || env.exeTimeDateStamp != offsets::kExeTimeDateStamp) {
                log(CRABE_LOG_ERROR, "Unsupported DisneyInfinity3.exe build; splitscreen stays off.");
                return false;
            }

            _hooks = PluginHooks(_api);
            if (!_hooks.install(atRva<void*>(_base, offsets::kInterceptControls),
                                reinterpret_cast<void*>(&interceptControlsDetour),
                                reinterpret_cast<void**>(&g_interceptOriginal),
                                "GameStandAloneLoop::InterceptControls")) {
                log(CRABE_LOG_ERROR, "Could not hook InterceptControls; splitscreen stays off.");
                return false;
            }

            const bool keyOk = _hooks.install(atRva<void*>(_base, offsets::kKeyWatcherValue),
                                              reinterpret_cast<void*>(&keyWatcherDetour),
                                              reinterpret_cast<void**>(&g_keyWatcherOriginal),
                                              "KeyWatcher::getWatcherValue");
            const bool ptrOk = _hooks.install(atRva<void*>(_base, offsets::kPointerWatcherValue),
                                              reinterpret_cast<void*>(&pointerWatcherDetour),
                                              reinterpret_cast<void**>(&g_pointerWatcherOriginal),
                                              "PointerWatcher::getWatcherValue");
            if (!keyOk || !ptrOk)
                log(CRABE_LOG_WARNING, "Could not hook the keyboard/mouse watchers; the keyboard also drives Player 2.");

            if (!_hooks.install(atRva<void*>(_base, offsets::kMapPositionToLayout),
                                reinterpret_cast<void*>(&mapPositionToLayoutDetour),
                                reinterpret_cast<void**>(&g_mapPositionOriginal),
                                "Flash::Screen::MapPositionToLayout")) {
                log(CRABE_LOG_WARNING,
                    "Could not hook Screen::MapPositionToLayout; VirtualReader stays offset in splitscreen.");
            }

            if (!_hooks.install(atRva<void*>(_base, offsets::kFlashGetTranslation),
                                reinterpret_cast<void*>(&flashGetTranslationDetour),
                                reinterpret_cast<void**>(&g_flashGetTranslationOriginal),
                                "Flash::FlashToDevon::GetTranslation")) {
                log(CRABE_LOG_WARNING,
                    "Could not hook FlashToDevon::GetTranslation; P2 glyphs follow the last global input device.");
            }

            auto statePatch = IatPatch::install(atRva<void**>(_base, offsets::kXInputGetStateIat),
                                                reinterpret_cast<void*>(&getStateDetour));
            auto capsPatch = IatPatch::install(atRva<void**>(_base, offsets::kXInputGetCapabilitiesIat),
                                               reinterpret_cast<void*>(&getCapabilitiesDetour));
            if (statePatch && capsPatch) {
                _xinputStatePatch = std::move(*statePatch);
                _xinputCapsPatch = std::move(*capsPatch);
            } else {
                log(CRABE_LOG_WARNING, "Could not patch the XInput imports; pad routing and test pad are unavailable.");
            }

            _valueSubscription = ValueSubscription(_api, "splitscreen.", &onCommandCallback, this);
            _api->setValue(_api, "splitscreen.native", offsets::kPluginVersion);

            std::array<char, 128> message{};
            std::snprintf(message.data(), message.size(), "Splitscreen native plugin %s started (CrabeLoader %s).",
                          offsets::kPluginVersion, _api->loaderVersion);
            log(CRABE_LOG_INFO, message.data());
            return true;
        }

        /// @brief Returns true when a control mapper belongs to a non-primary player.
        [[nodiscard]] bool isSecondaryMapper(const int* mapper) const noexcept
        {
            const int primary = _primaryPlayer.load();
            return mapper && primary >= 0 && *mapper != primary;
        }

        /// @brief Keeps VirtualReaderPC screens centered full-screen instead of remapped into one split viewport.
        [[nodiscard]] bool bypassVirtualReaderLayout(void* screen, const float* screenPos, float* viewportPos,
                                                       const int* screenHandle) const noexcept
        {
            if (!screenPos || !viewportPos)
                return false;
            const void* target = screen;
            if (screenHandle) {
                void* frontendLayer = *atRva<void**>(_base, offsets::kFrontendLayer);
                if (frontendLayer) {
                    if (void* resolved = atRva<GetScreenFn>(_base, offsets::kGetScreenFromScreenHandle)(
                            frontendLayer, *screenHandle)) {
                        target = resolved;
                    }
                }
            }
            if (!isVirtualReaderScreen(target))
                return false;
            viewportPos[0] = screenPos[0];
            viewportPos[1] = screenPos[1];
            return true;
        }

        /// @brief Resolves localized Flash strings using per-player controller vs keyboard glyph dictionaries.
        [[nodiscard]] const char* translateForPlayer(const char* const* mainKey, const char* const* ctrlKey,
                                                     bool hasCtrlKey, int playerId) const noexcept
        {
            if (!mainKey || !*mainKey)
                return nullptr;

            auto* returnKeyFlag = atRva<bool*>(_base, offsets::kGloballyReturnKeyIfMissing);
            ScopedFlagReset flagGuard(returnKeyFlag);

            const bool isAltController = resolveIsAltController(playerId);
            void* translator = atRva<void*>(_base, offsets::kTranslator);
            const auto translate = atRva<TranslatorTranslateFn>(_base, offsets::kTranslatorTranslate);

            if (hasCtrlKey && ctrlKey && *ctrlKey)
                (void)translate(translator, *ctrlKey, false, isAltController);

            return translate(translator, *mainKey, false, isAltController);
        }

        /// @brief Handles XInputGetState via the owned VirtualPad.
        [[nodiscard]] DWORD handleGetState(DWORD index, XINPUT_STATE* state) noexcept
        {
            return _virtualPad.getState(index, state, _xinputStatePatch.originalAs<VirtualPad::GetStateFn>());
        }

        /// @brief Handles XInputGetCapabilities via the owned VirtualPad.
        [[nodiscard]] DWORD handleGetCapabilities(DWORD index, DWORD flags, XINPUT_CAPABILITIES* caps) const noexcept
        {
            return _virtualPad.getCapabilities(index, flags, caps,
                                               _xinputCapsPatch.originalAs<VirtualPad::GetCapabilitiesFn>());
        }

        /// @brief Runs per-frame drop-in polling and pending join execution inside CrabeLoader's SEH guard.
        void onInterceptControls(void* loop)
        {
            ++_frame;
            TickResult result{};
            result.loop = loop;
            CrabeFaultInfo fault{};
            if (!_api->guardedCall(_api, &tickGuardedCallback, &result, "splitscreen tick", &fault)) {
                std::array<char, 128> message{};
                std::snprintf(message.data(), message.size(), "Tick faulted (code 0x%08X at %p); pending join dropped.",
                              fault.code, fault.address);
                log(CRABE_LOG_ERROR, message.data());
                _pendingJoin.store(-1);
                return;
            }

            std::array<char, 64> value{};
            if (_frame == 1u || (_frame % offsets::kPadPollIntervalFrames) == 0u) {
                const unsigned mask = _virtualPad.connectedMask(_xinputStatePatch.originalAs<VirtualPad::GetStateFn>());
                if (mask != _lastPadMask) {
                    _lastPadMask = mask;
                    unsigned count = 0u;
                    for (DWORD slot = 0u; slot < offsets::kMaxXInputSlots; ++slot) {
                        if ((mask & (1u << slot)) != 0u)
                            ++count;
                    }
                    std::snprintf(value.data(), value.size(), "%u %u", count, mask);
                    _api->setValue(_api, "splitscreen.pads", value.data());
                }
            }
            if (result.joinRequest >= 0) {
                std::snprintf(value.data(), value.size(), "%d", result.joinRequest);
                _api->setValue(_api, "splitscreen.joinRequest", value.data());
            }
            if (result.joinedPad >= 0) {
                std::snprintf(value.data(), value.size(), "%d %d %u", result.joinedPad, result.dropInEnabled,
                              result.playerCount);
                _api->setValue(_api, "splitscreen.joinCalled", value.data());
                std::array<char, 128> message{};
                std::snprintf(message.data(), message.size(),
                              "HandleAddingRuntimePlayer(%d) called (drop-in enabled %d, players %u).",
                              result.joinedPad, result.dropInEnabled, result.playerCount);
                log(CRABE_LOG_INFO, message.data());
            }
        }

    private:
        void log(int level, const char* message) const noexcept
        {
            if (_api && _api->log)
                _api->log(_api, level, message);
        }

        void handleCommand(std::string_view key, const char* value) noexcept
        {
            const std::string_view val = value ? std::string_view(value) : std::string_view{};
            if (key == "splitscreen.routePad0") {
                const bool enable = isTruthy(val);
                _virtualPad.setRoutePad0(enable);
                log(CRABE_LOG_INFO, enable ? "Pad 0 routed to slot 1 (P1 = keyboard/mouse, P2 = pad 0)."
                                           : "Pad 0 routing disabled (normal XInput mapping).");
                return;
            }
            if (key == "splitscreen.testpad") {
                _virtualPad.applyCommand(val);
                return;
            }
            if (key == "splitscreen.split") {
                if (val == "vertical" || val == "2")
                    _pendingSplit.store(1);
                else if (val == "horizontal" || val == "1")
                    _pendingSplit.store(0);
                return;
            }
            if (key != "splitscreen.cmd" || !value)
                return;

            int pad = -1;
            if (sscanf_s(value, "join %d", &pad) == 1 && pad >= 0 && pad < offsets::kMaxControllers) {
                _pendingFrames = 0;
                _pendingJoin.store(pad);
            } else if (val == "cancel") {
                _pendingJoin.store(-1);
            }
        }

        [[nodiscard]] bool resolveIsAltController(int playerId) const noexcept
        {
            const int primary = _primaryPlayer.load();
            const bool isSecondary = (primary >= 0) ? (playerId != primary) : (playerId > 0);

            if (_virtualPad.routingPad0())
                return isSecondary;

            if (_playerCount.load() >= 2u && isSecondary)
                return true;

            void* input = *atRva<void**>(_base, offsets::kInput);
            if (!input)
                return false;

            if (!virtualAt<IndexPtrFn>(input, offsets::kInputGetController)(input, playerId))
                return false;

            return !virtualAt<BoolFn>(input, offsets::kInputUsedPrimaryControllerLast)(input);
        }

        // Executed under CrabeLoader's SEH guardedCall: holds no objects with non-trivial destructors.
        void tickGuarded(TickResult* result) noexcept
        {
            void* players = *atRva<void**>(_base, offsets::kPlayers);
            if (!players)
                return;
            result->playerCount = *reinterpret_cast<unsigned*>(static_cast<char*>(players) + offsets::kPlayersCount);
            _playerCount.store(result->playerCount);
            _primaryPlayer.store(atRva<PlayerIdFn>(_base, offsets::kPrimaryLocalPlayerId)(players));

            const int split = _pendingSplit.exchange(-1);
            if (split >= 0)
                atRva<SetBoolFn>(_base, offsets::kSetSplitScreenVertical)(players, split != 0);

            const int pad = _pendingJoin.load();
            if (pad >= 0) {
                const bool enabled = atRva<IndexBoolFn>(_base, offsets::kIsPlayerDropInEnabled)(players, 0);
                if (enabled || ++_pendingFrames > offsets::kJoinWaitFrames) {
                    _pendingJoin.store(-1);
                    _pendingFrames = 0;
                    result->joinedPad = pad;
                    result->dropInEnabled = enabled ? 1 : 0;
                    virtualAt<HandleAddingFn>(result->loop, offsets::kLoopHandleAddingRuntimePlayer)(result->loop, pad);
                }
                return;
            }

            if (_frame < _requestAllowedFrame)
                return;
            void* frontend = *atRva<void**>(_base, offsets::kFrontend);
            if (frontend && atRva<BoolFn>(_base, offsets::kInFrontend)(frontend))
                return;
            void* input = *atRva<void**>(_base, offsets::kInput);
            if (!input)
                return;

            unsigned count = virtualAt<CountFn>(input, offsets::kInputControllerCount)(input);
            if (count > static_cast<unsigned>(offsets::kMaxControllers))
                count = static_cast<unsigned>(offsets::kMaxControllers);

            for (unsigned index = 0u; index < count; ++index) {
                const int i = static_cast<int>(index);
                if (virtualAt<IndexBoolFn>(input, offsets::kInputIsControllerLocked)(input, i))
                    continue;
                void* controller = virtualAt<IndexPtrFn>(input, offsets::kInputUnlockedController)(input, i);
                if (!controller || !virtualAt<BoolFn>(controller, offsets::kControllerConnected)(controller))
                    continue;
                const char* name = virtualAt<NameFn>(controller, offsets::kControllerDeviceName)(controller);
                if (name && std::strcmp(name, "Keyboard") == 0)
                    continue;
                if (virtualAt<ButtonFn>(controller, offsets::kControllerButtonReleased)(controller,
                                                                                        offsets::kStartButton, 1)) {
                    result->joinRequest = i;
                    _requestAllowedFrame = _frame + offsets::kRequestCooldownFrames;
                    return;
                }
            }
        }

        static void __cdecl tickGuardedCallback(void* user) noexcept
        {
            if (g_plugin)
                g_plugin->tickGuarded(static_cast<TickResult*>(user));
        }

        static void __cdecl onCommandCallback(const char* key, const char* value, void* user) noexcept
        {
            auto* self = static_cast<SplitscreenPlugin*>(user);
            if (self && key)
                self->handleCommand(key, value);
        }

        static bool __fastcall interceptControlsDetour(void* loop, void* /*edx*/)
        {
            const bool handled = g_interceptOriginal ? g_interceptOriginal(loop) : false;
            if (g_plugin)
                g_plugin->onInterceptControls(loop);
            return handled;
        }

        static void* __fastcall keyWatcherDetour(void* watcher, void* /*edx*/, void* out, float dt, int* mapper)
        {
            if (!g_plugin || !g_plugin->isSecondaryMapper(mapper))
                return g_keyWatcherOriginal(watcher, out, dt, mapper);
            *static_cast<bool*>(out) = false;
            *reinterpret_cast<float*>(static_cast<char*>(out) + 4) = 0.0f;
            return out;
        }

        static void* __fastcall pointerWatcherDetour(void* watcher, void* /*edx*/, void* out, float dt, int* mapper)
        {
            if (!g_plugin || !g_plugin->isSecondaryMapper(mapper))
                return g_pointerWatcherOriginal(watcher, out, dt, mapper);
            *static_cast<bool*>(out) = true;
            *reinterpret_cast<float*>(static_cast<char*>(out) + 4) = 0.0f;
            return out;
        }

        static void __fastcall mapPositionToLayoutDetour(void* screen, void* /*edx*/, const float* screenPos,
                                                         float* viewportPos, const int* screenHandle)
        {
            if (g_plugin && g_plugin->bypassVirtualReaderLayout(screen, screenPos, viewportPos, screenHandle))
                return;
            if (g_mapPositionOriginal)
                g_mapPositionOriginal(screen, screenPos, viewportPos, screenHandle);
        }

        static const char* __cdecl flashGetTranslationDetour(const char* const* originalKey,
                                                             const char* const* mainKey,
                                                             const char* const* ctrlKey,
                                                             bool hasCtrlKey, int playerId)
        {
            if (g_plugin)
                return g_plugin->translateForPlayer(mainKey, ctrlKey, hasCtrlKey, playerId);
            return g_flashGetTranslationOriginal
                ? g_flashGetTranslationOriginal(originalKey, mainKey, ctrlKey, hasCtrlKey, playerId)
                : nullptr;
        }

        static DWORD WINAPI getStateDetour(DWORD index, XINPUT_STATE* state)
        {
            return g_plugin ? g_plugin->handleGetState(index, state) : ERROR_DEVICE_NOT_CONNECTED;
        }

        static DWORD WINAPI getCapabilitiesDetour(DWORD index, DWORD flags, XINPUT_CAPABILITIES* caps)
        {
            return g_plugin ? g_plugin->handleGetCapabilities(index, flags, caps) : ERROR_DEVICE_NOT_CONNECTED;
        }

        const CrabePluginApi* _api = nullptr;
        std::uintptr_t _base = 0;

        std::atomic<int> _primaryPlayer{0};
        std::atomic<unsigned> _playerCount{0u};
        std::atomic<int> _pendingJoin{-1};
        std::atomic<int> _pendingSplit{-1};
        int _pendingFrames = 0;
        unsigned _frame = 0u;
        unsigned _requestAllowedFrame = 0u;
        unsigned _lastPadMask = 0xFFu;

        VirtualPad _virtualPad;

        // Teardown order (bottom-to-top): unsubscribe commands -> remove detours -> restore IAT slots.
        IatPatch _xinputStatePatch;
        IatPatch _xinputCapsPatch;
        PluginHooks _hooks;
        ValueSubscription _valueSubscription;
    };

    std::unique_ptr<SplitscreenPlugin> g_plugin;

} // namespace splitscreen

/// Accepts the load; all initialization happens in CrabePluginInit.
BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(module);
    return TRUE;
}

/// Validates the exe build, installs hooks and IAT patches via RAII guards, and listens to the Lua side.
extern "C" __declspec(dllexport) void __cdecl CrabePluginInit(const CrabePluginApi* api)
{
    if (!api || api->version < CRABE_PLUGIN_API_VERSION || api->size < sizeof(CrabePluginApi))
        return;

    auto plugin = std::make_unique<splitscreen::SplitscreenPlugin>(api);
    if (!plugin->start())
        return;

    splitscreen::g_plugin = std::move(plugin);
}

/// Deterministic RAII teardown called by CrabeLoader before unloading the plugin.
extern "C" __declspec(dllexport) void __cdecl CrabePluginShutdown(const CrabePluginApi* /*api*/)
{
    splitscreen::g_plugin.reset();
}
