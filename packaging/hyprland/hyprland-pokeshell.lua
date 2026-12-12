-- =============================================================================
-- HYPRLAND + POKESHELL  (Hyprland 0.55+ Lua config)
-- Standalone test config: does NOT touch your main hyprland.lua and does NOT
-- start Noctalia (or any other shell). Launch it with:
--     Hyprland -c ~/.config/hypr/hyprland-pokeshell.lua
-- from a TTY, or from inside another Wayland session (it opens as a nested window).
-- Only constructs known to work on 0.55 are used (same style as a working Noctalia config).
-- =============================================================================

local terminal    = "kitty"
local fileManager = "thunar"
local browser     = "firefox"
local mainMod     = "SUPER"

-- PokeShell control CLI:  pokeshell ctl <group> <action> [key=value ...]
local ps = "pokeshell ctl"

-- ============================================================================
-- ENVIRONMENT
-- ============================================================================
hl.env("XDG_CURRENT_DESKTOP", "Hyprland")
hl.env("XDG_SESSION_TYPE", "wayland")
hl.env("XDG_SESSION_DESKTOP", "Hyprland")
hl.env("QT_QPA_PLATFORM", "wayland;xcb")
hl.env("GDK_BACKEND", "wayland,x11")
hl.env("MOZ_ENABLE_WAYLAND", "1")

-- ============================================================================
-- MONITOR
-- ============================================================================
hl.monitor({ output = "", mode = "preferred", position = "auto", scale = 1 })

-- ============================================================================
-- CURVES
-- ============================================================================
hl.curve("easeOutQuint",   { type = "bezier", points = { { 0.23, 1.0 }, { 0.32, 1.0 } } })
hl.curve("easeInOutCubic", { type = "bezier", points = { { 0.65, 0.0 }, { 0.35, 1.0 } } })

-- ============================================================================
-- GENERAL / DECORATION / INPUT / MISC
-- ============================================================================
hl.config({
    general = {
        gaps_in  = 5,
        gaps_out = 10,
        border_size = 3,
        layout = "dwindle",
        resize_on_border = true,
        allow_tearing = false,
        ["col.active_border"]   = { colors = { "rgba(ff8a3dee)", "rgba(ffb36bee)" }, angle = 45 },
        ["col.inactive_border"] = "rgba(3a3f55aa)",
    },

    decoration = {
        rounding = 14,
        rounding_power = 2,
        active_opacity = 1.0,
        inactive_opacity = 0.95,
        blur = { enabled = true, size = 3, passes = 2, new_optimizations = true, ignore_opacity = true },
        shadow = { enabled = true, range = 8, render_power = 3, color = "rgba(00000055)" },
    },

    dwindle = {
        preserve_split = true,
        special_scale_factor = 0.8,
    },

    input = {
        kb_layout = "us",
        follow_mouse = 1,
        sensitivity = 0,
        touchpad = { natural_scroll = true, tap_to_click = true, drag_lock = true },
    },

    misc = {
        disable_hyprland_logo = true,
        disable_splash_rendering = true,
        force_default_wallpaper = 0,
        -- If the lock client ever crashes, Hyprland lets you start a new one
        -- instead of leaving you stuck on a red screen.
        allow_session_lock_restore = true,
    },

    debug = { vfr = true },

    animations = { enabled = true },
})

hl.animation({ leaf = "windows",    enabled = true, speed = 4, bezier = "easeOutQuint",   style = "popin 80%" })
hl.animation({ leaf = "windowsOut", enabled = true, speed = 3, bezier = "easeInOutCubic", style = "popin 80%" })
hl.animation({ leaf = "border",     enabled = true, speed = 5, bezier = "default" })
hl.animation({ leaf = "fade",       enabled = true, speed = 4, bezier = "default" })
hl.animation({ leaf = "workspaces", enabled = true, speed = 4, bezier = "easeOutQuint", style = "slide" })

-- ============================================================================
-- POKESHELL AUTOSTART
-- ============================================================================
-- NOTE: run only ONE notification daemon. If Noctalia/mako/dunst is running in the
-- same session, PokeShell logs a warning and runs without notifications.
hl.on("hyprland.start", function()
    hl.exec_cmd("pokeshell")
end)

-- ============================================================================
-- POKESHELL LAYER RULES (blur behind bar / panels / launcher)
-- ============================================================================
hl.layer_rule({
    name = "pokeshell-effects",
    match = { namespace = "^pokeshell-(bar|dock|panel|launcher|osd|toast)$" },
    no_anim = true,
    ignore_alpha = 0.3,
    blur = true,
    blur_popups = true,
})

-- ============================================================================
-- APPS
-- ============================================================================
hl.bind(mainMod .. " + RETURN", hl.dsp.exec_cmd(terminal),    { description = "Open Terminal" })
hl.bind(mainMod .. " + E",      hl.dsp.exec_cmd(fileManager), { description = "Open File Manager" })
hl.bind(mainMod .. " + B",      hl.dsp.exec_cmd(browser),     { description = "Open Web Browser" })

-- ============================================================================
-- POKESHELL KEYBINDS
-- ============================================================================
hl.bind(mainMod .. " + SPACE",         hl.dsp.exec_cmd(ps .. " launcher toggle"),       { description = "Application Launcher" })
hl.bind(mainMod .. " + N",             hl.dsp.exec_cmd(ps .. " panel toggle"),          { description = "Control Center" })
hl.bind(mainMod .. " + SHIFT + W",     hl.dsp.exec_cmd(ps .. " wallpaper next"),        { description = "Next Wallpaper" })
hl.bind(mainMod .. " + SHIFT + T",     hl.dsp.exec_cmd(ps .. " theme set name=catppuccin-mocha"), { description = "Theme: Catppuccin Mocha" })
hl.bind(mainMod .. " + CTRL + T",      hl.dsp.exec_cmd(ps .. " theme set name=tokyo-night"),      { description = "Theme: Tokyo Night" })
hl.bind(mainMod .. " + ALT + T",       hl.dsp.exec_cmd(ps .. " theme set name=catppuccin-latte"), { description = "Theme: Catppuccin Latte" })
hl.bind(mainMod .. " + I",             hl.dsp.exec_cmd(ps .. " settings toggle"),               { description = "PokeShell settings" })
hl.bind(mainMod .. " + ALT + 1",       hl.dsp.exec_cmd(ps .. " layout set name=island"),  { description = "Layout: Floating Island" })
hl.bind(mainMod .. " + ALT + 2",       hl.dsp.exec_cmd(ps .. " layout set name=dock"),    { description = "Layout: Classic Dock" })
hl.bind(mainMod .. " + ALT + 3",       hl.dsp.exec_cmd(ps .. " layout set name=sidebar"), { description = "Layout: Sidebar" })
hl.bind(mainMod .. " + ALT + 4",       hl.dsp.exec_cmd(ps .. " layout set name=minimal"), { description = "Layout: Minimal" })
hl.bind(mainMod .. " + D",             hl.dsp.exec_cmd(ps .. " dnd toggle"),            { description = "Do Not Disturb" })
hl.bind(mainMod .. " + SHIFT + L",     hl.dsp.exec_cmd(ps .. " lock"),                  { description = "Lock Screen" })
hl.bind(mainMod .. " + ALT + R",       hl.dsp.exec_cmd(ps .. " reload"),                { description = "Reload PokeShell config" })

hl.bind("XF86AudioRaiseVolume",  hl.dsp.exec_cmd(ps .. " volume up"),       { repeating = true })
hl.bind("XF86AudioLowerVolume",  hl.dsp.exec_cmd(ps .. " volume down"),     { repeating = true })
hl.bind("XF86AudioMute",         hl.dsp.exec_cmd(ps .. " volume mute"))
hl.bind("XF86MonBrightnessUp",   hl.dsp.exec_cmd(ps .. " brightness up"),   { repeating = true })
hl.bind("XF86MonBrightnessDown", hl.dsp.exec_cmd(ps .. " brightness down"), { repeating = true })

-- ============================================================================
-- WINDOW MANAGEMENT
-- ============================================================================
hl.bind(mainMod .. " + Q",         hl.dsp.window.close(),                         { description = "Close Window" })
hl.bind(mainMod .. " + SHIFT + F", hl.dsp.window.float({ action = "toggle" }),    { description = "Toggle Floating" })
hl.bind(mainMod .. " + F",         hl.dsp.window.fullscreen({ state = 0 }),       { description = "Fullscreen" })
hl.bind(mainMod .. " + P",         hl.dsp.window.pseudo(),                        { description = "Pseudotile" })
hl.bind(mainMod .. " + ALT + J",   hl.dsp.layout("togglesplit"),                  { description = "Toggle Split" })

-- Focus
hl.bind(mainMod .. " + H", hl.dsp.focus({ direction = "l" }))
hl.bind(mainMod .. " + L", hl.dsp.focus({ direction = "r" }))
hl.bind(mainMod .. " + K", hl.dsp.focus({ direction = "u" }))
hl.bind(mainMod .. " + J", hl.dsp.focus({ direction = "d" }))

-- Move windows
hl.bind(mainMod .. " + SHIFT + H", hl.dsp.window.move({ direction = "l" }))
hl.bind(mainMod .. " + SHIFT + K", hl.dsp.window.move({ direction = "u" }))
hl.bind(mainMod .. " + SHIFT + J", hl.dsp.window.move({ direction = "d" }))
-- (SUPER+SHIFT+L is the lock screen above; move-right lives on SUPER+ALT+L)
hl.bind(mainMod .. " + ALT + L",   hl.dsp.window.move({ direction = "r" }))

-- ============================================================================
-- WORKSPACES 1-5 (key "0" is workspace 5, like the reference config)
-- ============================================================================
for i = 1, 5 do
    local ws  = tostring(i)
    local key = (i == 5) and "0" or ws
    hl.bind(mainMod .. " + " .. key,             hl.dsp.focus({ workspace = ws }))
    hl.bind(mainMod .. " + SHIFT + " .. key,     hl.dsp.window.move({ workspace = ws }))
    hl.workspace_rule({ workspace = ws, persistent = true })
end

hl.bind(mainMod .. " + mouse_down", hl.dsp.focus({ workspace = "e+1" }))
hl.bind(mainMod .. " + mouse_up",   hl.dsp.focus({ workspace = "e-1" }))

-- Scratchpad
hl.bind(mainMod .. " + S",         hl.dsp.workspace.toggle_special("scratch"))
hl.bind(mainMod .. " + SHIFT + S", hl.dsp.window.move({ workspace = "special:scratch" }))

-- Mouse move / resize
hl.bind(mainMod .. " + mouse:272", hl.dsp.window.drag(),   { mouse = true })
hl.bind(mainMod .. " + mouse:273", hl.dsp.window.resize(), { mouse = true })

-- ============================================================================
-- POLKIT (same as the reference config; adjust the path for your distro)
-- ============================================================================
hl.exec_cmd("dbus-update-activation-environment --systemd WAYLAND_DISPLAY XDG_CURRENT_DESKTOP")
hl.exec_cmd("/usr/libexec/polkit-gnome-authentication-agent-1")
