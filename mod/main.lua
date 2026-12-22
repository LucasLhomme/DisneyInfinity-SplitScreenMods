local G = getfenv(0)
local P2_ANTENNA, P2_OWNER = 1, 0
local FRANCHISES = { "starwars", "marvel", "disney", "custom" }

local p1Sku, p2Sku, p1PendingSku, p2PendingSku, vrPlayer, patched
local patchedController = {}
local patchedBuild = {}
local patchedGridChar
local origGetCurrentCharacter, origSetCurrentCharacter, origActivateChanges
local wrappedGet, wrappedSet, wrappedActivate
local buildCallDepthP2 = 0
local wrappedToggleState, wrappedBtnDown, wrappedBtnUp, wrappedBtnQueue
local origToggleState, origBtnDown, origBtnUp, origBtnQueue
local lastSplit = false
local routePad0 = false
local padCount = 0
local padMask = 0
local player2Item

local function log(text)
    Crabe.write("[splitscreen] " .. text)
end

-- Uses NumLocalPlayers instead of GetViewportCount (which is 0 in solo and 1 in 2P).
local function isSplit()
    return Game.NumLocalPlayers() >= 2
end

local function hasBit(mask, slot)
    return math.floor(mask / (2 ^ slot)) % 2 == 1
end

local function parsePads(value)
    if type(value) ~= "string" then return end
    local count, mask = string.match(value, "^(%d+)%s+(%d+)$")
    if count and mask then
        padCount = tonumber(count) or 0
        padMask = tonumber(mask) or 0
    end
end

local function setRoutePad0(enable)
    routePad0 = enable
    Crabe.Plugins.set("splitscreen.routePad0", enable and "on" or "off")
end

-- Returns the XInput slot to join for Player 2 under the selected control mode, or nil with a player-facing hint.
local function findJoinSlot()
    if routePad0 then
        if hasBit(padMask, 0) or hasBit(padMask, 1) then
            return 1
        end
        return nil, "Connect a controller for Player 2"
    end
    for slot = 1, 3 do
        if hasBit(padMask, slot) then
            return slot
        end
    end
    if padCount == 1 then
        return nil, "1 controller found: switch Controls to KB + Controller"
    end
    return nil, "Connect 2 controllers, or use KB + Controller"
end

local function syncMenuState()
    if not player2Item then return end
    local target = isSplit() and "Remove Player 2" or "Join Player 2"
    if player2Item.label ~= target then
        player2Item.label = target
    end
end

-- Player 2 tag UID: distinct from the virtual reader's own UID, which equals the character id.
local function p2Uid(sku)
    return "02" .. string.format("%012x", sku)
end

-- Places a character on antenna 1 (Player 2's slot on the base), replacing the previous one.
local function placeP2(sku, force)
    if not sku or (sku == p2Sku and not force) then return false end
    if Crabe.Gateway.addTag(p2Uid(sku), sku, P2_ANTENNA, { owner = P2_OWNER }) then
        p2Sku = sku
        log("Player 2 character " .. sku)
        return true
    end
    log("could not place Player 2 character " .. sku)
    return false
end

-- Clears the Player 2 tag from antenna 1 if present.
local function clearP2()
    if not p2Sku then return false end
    Crabe.Gateway.removeTag(p2Uid(p2Sku))
    log("Player 2 left")
    p2Sku = nil
    return true
end

-- Returns true while Player 2's VirtualReaderPC_Loadout screen is open.
local function isP2LoadoutOpen()
    if vrPlayer == 1 then return true end
    local ui = rawget(G, "UI")
    if ui and ui.GetHandleFromName and ui.INVALID_UI_HANDLE ~= nil then
        return ui.GetHandleFromName("VirtualReaderPC_Loadout", 1) ~= ui.INVALID_UI_HANDLE
    end
    return false
end

-- Isolates VirtualReaderPC's single C++ m_CurrentCharacter and ChangeAvatar globals per player.
local function patchVirtualReaderGlobals()
    local curGet = rawget(G, "VirtualReaderPC_GetCurrentCharacter")
    if type(curGet) == "function" and curGet ~= wrappedGet then
        origGetCurrentCharacter = curGet
        wrappedGet = function(playerNum)
            local p = tonumber(playerNum) or 0
            if p == 1 and origSetCurrentCharacter then
                local target = p2PendingSku or p2Sku
                if target then
                    local saved = Crabe.Gateway.virtualAvatar() or p1Sku or p1PendingSku
                    origSetCurrentCharacter(target)
                    local info = origGetCurrentCharacter(1)
                    if saved then origSetCurrentCharacter(saved) end
                    return info
                end
            end
            return origGetCurrentCharacter(playerNum)
        end
        G.VirtualReaderPC_GetCurrentCharacter = wrappedGet
    end

    local curSet = rawget(G, "VirtualReaderPC_SetCurrentCharacter")
    if type(curSet) == "function" and curSet ~= wrappedSet then
        origSetCurrentCharacter = curSet
        wrappedSet = function(sku)
            local id = tonumber(sku)
            if isP2LoadoutOpen() then
                if id and id > 0 then
                    p2PendingSku = id
                    log("VR select P2: " .. id)
                end
                return
            end
            if id and id > 0 then
                p1PendingSku = id
            end
            return origSetCurrentCharacter(sku)
        end
        G.VirtualReaderPC_SetCurrentCharacter = wrappedSet
    end

    local curActivate = rawget(G, "VirtualReaderPC_ActivateChanges")
    if type(curActivate) == "function" and curActivate ~= wrappedActivate then
        origActivateChanges = curActivate
        wrappedActivate = function(playerId, force)
            local p = tonumber(playerId) or 0
            if p == 1 then
                local sku = p2PendingSku or p2Sku
                log("VR activate P2: sku=" .. tostring(sku) .. " p1=" .. tostring(p1Sku) .. " force=" .. tostring(force))
                p2PendingSku = nil
                vrPlayer = nil
                if p1Sku and origSetCurrentCharacter then
                    origSetCurrentCharacter(p1Sku)
                end
                placeP2(sku, force)
                return
            end
            log("VR activate P1: pending=" .. tostring(p1PendingSku) .. " p1=" .. tostring(p1Sku) .. " force=" .. tostring(force))
            if not p1PendingSku and p1Sku and origSetCurrentCharacter then
                origSetCurrentCharacter(p1Sku)
            end
            origActivateChanges(0, force)
            p1Sku = Crabe.Gateway.virtualAvatar() or p1Sku
            p1PendingSku = p1Sku
            vrPlayer = nil
        end
        G.VirtualReaderPC_ActivateChanges = wrappedActivate
    end
end

local CONTROLLER_SCREENS = {
    "Screen",
    "VirtualReaderPC_Loadout",
    "VirtualReaderPC_Tabs",
    "VirtualReaderPC_GridCharacter",
    "VirtualReaderPC_GridHexCoin",
    "VirtualReaderPC_GridRoundCoin",
    "VirtualReaderPC_CharacterInspect",
    "RibbonToyBox",
    "SplineEditor",
    "CustomizeBase",
}

local BUILD_SCREENS = {
    "RibbonToyBox",
    "SplineEditor",
    "CustomizeBase",
}

local BUILD_METHODS = {
    "onEnter",
    "onExit",
    "ButtonDown",
    "ButtonUp",
    "ButtonQueue",
}

-- Prevents Player 2's Toy Box editor screens from driving ToyboxController_*, which is hardcoded to Player 1 on PC.
local function patchToyBoxBuild()
    local function wrapGlobal(name, orig, wrapped)
        local cur = rawget(G, name)
        if type(cur) == "function" and cur ~= wrapped then
            orig = cur
            wrapped = function(...)
                if buildCallDepthP2 > 0 then
                    return
                end
                return orig(...)
            end
            G[name] = wrapped
        end
        return orig, wrapped
    end

    origToggleState, wrappedToggleState = wrapGlobal("ToyboxController_ToggleState", origToggleState, wrappedToggleState)
    origBtnDown, wrappedBtnDown = wrapGlobal("ToyboxController_ButtonDown", origBtnDown, wrappedBtnDown)
    origBtnUp, wrappedBtnUp = wrapGlobal("ToyboxController_ButtonUp", origBtnUp, wrappedBtnUp)
    origBtnQueue, wrappedBtnQueue = wrapGlobal("ToyboxController_ButtonQueue", origBtnQueue, wrappedBtnQueue)

    for i = 1, #BUILD_SCREENS do
        local cls = rawget(G, BUILD_SCREENS[i])
        if type(cls) == "table" and not patchedBuild[cls] then
            patchedBuild[cls] = true
            for j = 1, #BUILD_METHODS do
                local methodName = BUILD_METHODS[j]
                local origMethod = cls[methodName]
                if type(origMethod) == "function" then
                    cls[methodName] = function(self, ...)
                        local isP2 = self and self.InstanceData and tonumber(self.InstanceData.playerNum) == 1
                        if not isP2 then
                            return origMethod(self, ...)
                        end
                        buildCallDepthP2 = buildCallDepthP2 + 1
                        local ok, res = pcall(origMethod, self, ...)
                        buildCallDepthP2 = buildCallDepthP2 - 1
                        if not ok then
                            error(res, 0)
                        end
                        return res
                    end
                end
            end
        end
    end
end

-- Forces controller input mode for Player 2 UI screens (P2 never uses keyboard/mouse, even if P1 did).
local function patchControllerMode()
    for i = 1, #CONTROLLER_SCREENS do
        local name = CONTROLLER_SCREENS[i]
        local cls = rawget(G, name)
        if type(cls) == "table" and not patchedController[cls] and type(cls.GetControllerBeingUsed) == "function" then
            -- Only override directly on Screen or classes that define their own GetControllerBeingUsed.
            if name == "Screen" or rawget(cls, "GetControllerBeingUsed") ~= nil then
                patchedController[cls] = true
                local orig = cls.GetControllerBeingUsed
                cls.GetControllerBeingUsed = function(self)
                    if self.InstanceData and tonumber(self.InstanceData.playerNum) == 1 then
                        return true
                    end
                    return orig(self)
                end
            end
        end
    end

    local grid = rawget(G, "VirtualReaderPC_GridCharacter")
    if type(grid) == "table" and grid ~= patchedGridChar and type(grid.onKeyDown) == "function" then
        patchedGridChar = grid
        local origKeyDown = grid.onKeyDown
        grid.onKeyDown = function(self, t)
            local isP2 = self.InstanceData and tonumber(self.InstanceData.playerNum) == 1
            local keyMap = rawget(G, "KeyMap")
            if isP2 and t and keyMap and t.action == keyMap.GN_LST_SELECT
                and self.movieLoadedAndFocused
                and self.IsTypingFilter == false
                and self.bSelectingFilterCategories == false
                and self.bIsFilterPanelOpen ~= true
                and self.bIsSortPanelOpen ~= true
                and self.bIsMainGridInactive ~= true
            then
                local option = self:CallFlashFunction("_root.GetCurrentElement", self:GetCurrentGrid())
                if option ~= nil and option ~= "" then
                    self.selectedCharacter = option
                end
                local id = tonumber(self.selectedCharacter)
                local locked = id and self:GetItemData(id, "locked")
                local sku = id and self:GetItemData(id, "skuId")
                log("VR grid A (P2): opt=" .. tostring(option) .. " locked=" .. tostring(locked) .. " sku=" .. tostring(sku))
                -- Bypass lock/upsell check for P2 even if the grid class loaded before CrabeLoader's unlock tick.
                if locked and sku then
                    G.VirtualReaderPC_SetCurrentCharacter(sku)
                    self:ExitScreen()
                    self:ReturnToLoadout()
                    return
                end
            end
            return origKeyDown(self, t)
        end
    end
end

-- Routes the virtual reader opened by Player 2 to antenna 1 and keeps Player 1's pick intact.
local function patchLoadout()
    patchVirtualReaderGlobals()
    patchControllerMode()
    patchToyBoxBuild()
    local L = rawget(G, "VirtualReaderPC_Loadout")
    if type(L) ~= "table" or L == patched then return end
    patched = L
    local onEnter, onExit = L.onEnter, L.onExit
    L.onEnter = function(self)
        local p = (self.InstanceData and tonumber(self.InstanceData.playerNum)) or 0
        vrPlayer = p
        p1Sku = Crabe.Gateway.virtualAvatar() or p1Sku
        if p == 1 then
            p2PendingSku = p2Sku
            log("VR open P2: p1=" .. tostring(p1Sku) .. " p2=" .. tostring(p2Sku))
        else
            p1PendingSku = p1Sku
            if p1Sku and origSetCurrentCharacter then
                origSetCurrentCharacter(p1Sku)
            end
            log("VR open P1: p1=" .. tostring(p1Sku))
        end
        return onEnter(self)
    end
    L.onExit = function(self)
        local p = (self.InstanceData and tonumber(self.InstanceData.playerNum)) or 0
        local res = onExit(self)
        if p == 1 then
            p2PendingSku = nil
            self.forceAvatarChange = false
        else
            p1Sku = Crabe.Gateway.virtualAvatar() or p1Sku
            p1PendingSku = p1Sku
        end
        vrPlayer = nil
        return res
    end
end

-- Clears the Player 2 tag once the game returns to one local player after a drop out.
local function watchDropOut()
    local active = isSplit()
    if lastSplit and not active then
        clearP2()
    end
    lastSplit = active
end

-- Collects unique playable characters from CrabeLoader's roster, falling back to VirtualReaderPC_Data.
local function collectCharacters()
    local sorted, seen = {}, {}
    local function add(name, sku)
        sku = tonumber(sku)
        if not sku or seen[sku] then return end
        seen[sku] = true
        sorted[#sorted + 1] = { name = tostring(name or sku), sku = sku }
    end

    if Game.ListCharacters then
        for i = 1, #FRANCHISES do
            local list = Game.ListCharacters(FRANCHISES[i])
            if type(list) == "table" then
                for j = 1, #list do
                    local c = list[j]
                    if c then add(c.name, c.sku) end
                end
            end
        end
    end

    if #sorted == 0 then
        local data = rawget(G, "VirtualReaderPC_Data")
        local avatars = data and data.AvatarData
        if type(avatars) == "table" then
            for i = 1, #avatars do
                local row = avatars[i]
                if row then add(row.Name, row.sku_id) end
            end
        end
    end

    table.sort(sorted, function(a, b) return a.name < b.name end)
    return sorted
end

-- Builds the Player 2 character picker submenu items.
local function buildCharacterItems()
    local sorted = collectCharacters()
    if #sorted == 0 then
        return nil, "No characters available yet"
    end
    local items = {}
    for i = 1, #sorted do
        local entry = sorted[i]
        local mark = (p2Sku == entry.sku) and " *" or ""
        items[#items + 1] = {
            label = entry.name .. mark,
            action = function()
                if placeP2(entry.sku, true) then
                    return "P2 character: " .. entry.name
                end
                return "Could not place " .. entry.name
            end,
        }
    end
    return items
end

-- Registers the public Splitscreen submenu under CrabeMenu -> Mods.
local function registerMenu()
    if not (Crabe.Menu and Crabe.Menu.register) then return end

    player2Item = {
        label = isSplit() and "Remove Player 2" or "Join Player 2",
        action = function()
            if isSplit() then
                Game.RemoveLocalPlayer(1)
                clearP2()
                player2Item.label = "Join Player 2"
                return "Player 2 left"
            end
            local sku = p2Sku or Crabe.Gateway.virtualAvatar()
            if not sku then
                return "Pick a character for Player 1 first"
            end
            local slot, hint = findJoinSlot()
            if not slot then
                return hint
            end
            placeP2(sku, false)
            Crabe.Plugins.set("splitscreen.cmd", "join " .. slot)
            return "Joining Player 2..."
        end,
    }

    Crabe.Menu.register({
        label = "Splitscreen",
        submenu = {
            title = "SPLITSCREEN",
            items = {
                player2Item,
                {
                    label = "Controls",
                    cycle = { "2 Controllers", "KB + Controller" },
                    index = routePad0 and 2 or 1,
                    onCycle = function(_, index)
                        local kbMode = (index == 2)
                        setRoutePad0(kbMode)
                        if kbMode then
                            if padCount == 0 then
                                return "Connect a controller for Player 2"
                            end
                            if padCount >= 2 then
                                return "2 controllers found: use 2 Controllers for Pad vs Pad"
                            end
                            return "P1: Keyboard & Mouse | P2: Controller (press Start)"
                        end
                        if padCount == 1 then
                            return "1 controller found: use KB + Controller for KB + Pad"
                        end
                        return "P1: Controller 1 | P2: Controller 2 (press Start)"
                    end,
                },
                {
                    label = "Player 2 character",
                    submenu = {
                        title = "P2 CHARACTER",
                        items = {},
                        build = buildCharacterItems,
                    },
                },
                {
                    label = "Split layout",
                    cycle = { "Horizontal", "Vertical" },
                    index = Game.IsVerticalSplit() and 2 or 1,
                    onCycle = function(label, index)
                        Crabe.Plugins.set("splitscreen.split", index == 2 and "vertical" or "horizontal")
                        return "Split layout: " .. tostring(label)
                    end,
                },
            },
        },
    })
end

if not Crabe.Plugins.isLoaded("splitscreen.asi") then
    log("splitscreen.asi is not loaded: Player 2 cannot join")
    return
end

-- Restore state across Lua hot-reloads.
routePad0 = (Crabe.Plugins.get("splitscreen.routePad0") == "on")
parsePads(Crabe.Plugins.get("splitscreen.pads"))

Crabe.Plugins.watch("splitscreen.pads", function(_, value)
    parsePads(value)
end)

Crabe.Plugins.watch("splitscreen.joinRequest", function(_, value)
    local pad = tonumber(value)
    if not pad or isSplit() then return end
    if not p2Sku then
        placeP2(Crabe.Gateway.virtualAvatar(), true)
    end
    if not p2Sku then
        log("no character for Player 2: pick one in the virtual reader first")
        return
    end
    Crabe.Plugins.set("splitscreen.cmd", "join " .. pad)
end)

Crabe.Plugins.watch("splitscreen.joinCalled", function(_, value)
    log("join called (pad enabled players): " .. tostring(value))
end)

registerMenu()
patchVirtualReaderGlobals()
patchControllerMode()
patchToyBoxBuild()

Game.onTick(function()
    patchLoadout()
    watchDropOut()
    syncMenuState()
end)

log("ready: press Start on Player 2's controller or open CrabeMenu -> Mods -> Splitscreen")
