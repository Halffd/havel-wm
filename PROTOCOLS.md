# Havel WM - Supported Wayland Protocols

**Last Updated:** 2026-03-29  
**wlroots Version:** 0.20

---

## Core Protocols

### ✅ xdg-shell (v6)
**Status:** Fully Implemented  
**Purpose:** Standard window management protocol for Wayland clients

- `xdg_wm_base` - Core window management
- `xdg_surface` - Surface representation
- `xdg_toplevel` - Top-level windows
- `xdg_popup` - Popup windows

**Used by:** Firefox, Chrome, GTK4, Qt6, most modern Wayland apps

---

### ✅ xdg-shell v1 (legacy)
**Status:** Supported via wlroots compatibility  
**Purpose:** Legacy xdg-shell support

---

### ⚠️ xwayland
**Status:** Partial (DnD only)  
**Purpose:** X11 compatibility layer

- XWayland DnD (Drag and Drop) support implemented via `XWaylandDnD.cpp`
- XWayland surface handling for window management
- **Missing:** Full XWayland server initialization (`wlr_xwayland_create()`)
- **Missing:** X11 application support (requires full XWayland server)

**Used by:** X11 applications (limited - DnD only currently)

**Note:** Full XWayland support requires calling `wlr_xwayland_create()` during compositor initialization and handling XCB events. Currently only DnD protocol is implemented.

---

## Output Protocols

### ✅ wlr-output-management-v1
**Status:** ✅ **NEW**  
**Purpose:** Dynamic output configuration

- Resolution changes
- Position/arrangement
- Refresh rate selection
- Enable/disable outputs

**Tools:** `wlr-randr`, `kanshi`

**Example:**
```bash
# List outputs
wlr-randr

# Set resolution
wlr-randr --output HDMI-A-1 --mode 1920x1080@60

# Position output
wlr-randr --output HDMI-A-1 --pos 1920,0
```

---

### ✅ wlr-output-power-management-v1
**Status:** ✅ **NEW**  
**Purpose:** DPMS (Display Power Management Signaling)

- Turn outputs on/off
- Standby/suspend modes
- Power saving

**Tools:** `wlrctl`, `swaymsg`

**Example:**
```bash
# Turn off output
wlrctl output HDMI-A-1 dpms off

# Turn on output
wlrctl output HDMI-A-1 dpms on
```

---

### ✅ xdg-output-v1
**Status:** Implemented  
**Purpose:** Output metadata for clients

- Logical position
- Scale factor
- Name/description

**Used by:** Waybar, screen sharing apps

---

### ✅ wlr-gamma-control-v1
**Status:** Implemented  
**Purpose:** Per-output gamma/brightness control

- Gamma correction
- Brightness adjustment
- Color temperature

**Tools:** `wlr-gamma-control`, `gammastep`

---

## Input Protocols

### ✅ wl_seat
**Status:** Fully Implemented  
**Purpose:** Input device management

- Keyboard input
- Pointer input
- Touch input
- Capability advertisement

---

### ✅ text-input-v3
**Status:** Implemented  
**Purpose:** IME (Input Method Editor) support

- Japanese/Chinese/Korean input
- Compose key sequences
- Pre-edit text

**Used by:** Fcitx5, IBus, GNOME IME

---

### ✅ wlr-virtual-pointer-unstable-v1
**Status:** Available  
**Purpose:** Virtual pointer creation

- Remote desktop
- Automation tools
- Screen sharing control

---

## Surface Protocols

### ✅ wlr-layer-shell-v1
**Status:** Fully Implemented  
**Purpose:** Desktop layers for panels, overlays, notifications

**Layers:**
- `background` - Wallpapers
- `bottom` - Desktop widgets
- `top` - Panels, bars
- `overlay` - Notifications, popups

**Used by:** Waybar, wofi, mako, swaync

**Example (waybar config):**
```json
{
  "layer": "top",
  "position": "top",
  "height": 30
}
```

---

### ✅ xdg-decoration-unstable-v1
**Status:** Implemented  
**Purpose:** Server-side decorations (SSD)

- Title bars
- Window borders
- Minimize/maximize/close buttons

**Modes:**
- `server-side` - Compositor draws decorations; initial and subsequent client
  mode requests are answered with SSD.
- `client-side` - Not selected by the compositor today.

**Used by:** GTK, Qt, foot and other xdg-decoration clients. Verified with
`foot`: a single SSD titlebar, no duplicate CSD titlebar, and clean teardown.

---

### ✅ wlr-server-decoration
**Status:** Implemented  
**Purpose:** Legacy server decoration protocol. The manager's initial default
is SSD, preventing GTK/KDE clients from drawing a second CSD titlebar. Verified
with `nemo`: one titlebar and exit 0 on compositor close.

---

## Data Transfer Protocols

### ✅ wl_data_device
**Status:** Implemented  
**Purpose:** Basic clipboard/dnd

- Copy/paste
- Drag and drop
- MIME type negotiation

---

### ✅ wlr-primary-selection-v1
**Status:** Implemented  
**Purpose:** Primary selection (X11-style)

- Middle-click paste
- Separate from clipboard

---

### ✅ wlr-data-control-unstable-v1
**Status:** Available  
**Purpose:** Clipboard management

- Clipboard history
- Programmatic access

**Used by:** Clipman, wl-clipboard

---

## Activation & Focus

### ✅ xdg-activation-v1
**Status:** Implemented  
**Purpose:** Window activation/urgency

- Focus requests
- Urgency hints
- Attention requests

**Used by:** Terminal bell, notifications

---

## Screen Capture Protocols

### ❌ xdg-desktop-portal
**Status:** NOT implemented (2026-09 cleanup)

- The old C++ D-Bus portal code (DesktopPortal.cpp) was never
  instantiated: its bridge calls were commented out, so it never ran.
  Removed 2026-09.
- For browser screen sharing, run `xdg-desktop-portal-wlr`, which
  implements the portal over standard wlr protocols (screencopy below).

**Used by:** Firefox, Chrome (via xdg-desktop-portal-wlr)

---

### ✅ wlr-screencopy-unstable-v1
**Status:** Available (protocol created by the compositor)
**Purpose:** Screen capture

- Screenshots
- Screen recording

**Tools:** `grim`, `slurp`, `wf-recorder`

---

## Notification Protocols

### ✅ org.freedesktop.Notifications (D-Bus)
**Status:** Fully Implemented  
**Purpose:** Desktop notifications

**Features:**
- Summary/body text
- Icons
- Actions/buttons
- Timeout
- Urgency levels

**D-Bus Interface:**
```
org.freedesktop.Notifications
  /org/freedesktop/Notifications
```

**Methods:**
- `Notify()` - Show notification
- `CloseNotification()` - Close by ID
- `GetCapabilities()` - List features
- `GetServerInformation()` - Server info

**Signals:**
- `NotificationClosed()` - When closed
- `ActionInvoked()` - When action clicked

**Example:**
```bash
dbus-send --session --type=method_call \
  --dest=org.freedesktop.Notifications \
  /org/freedesktop/Notifications \
  org.freedesktop.Notifications.Notify \
  string:"test" uint32:0 string:"" \
  string:"Hello" string:"World" \
  array:string: array:dict:string:variant: \
  int32:5000
```

**Used by:** mako, swaync, dunst, applications

---

## IPC Protocol

### ✅ Havel IPC (Unix Socket + JSON-RPC)
**Status:** Fully Implemented  
**Purpose:** Compositor control and scripting

**Socket:** `/tmp/havel-wm-ipc.sock`

**Commands (40+):**
- Window management (get_windows, focus, close, minimize, maximize)
- Workspace control (get_workspace, workspace, move_to_workspace)
- Output configuration (get_outputs, set_output_scale)
- Display settings (set_gamma, set_temperature, set_brightness)
- Plugin management (get_plugins, enable_plugin, configure_plugin)
- Notifications (notify, close_notification)
- Screenshots (screenshot, screenshot_window, screenshot_region)
- Configuration (reload_config, get_config)
- System (get_version, get_stats, quit)

**Example:**
```bash
# Get all windows
echo '{"method":"get_windows"}' | socat - UNIX-CONNECT:/tmp/havel-wm-ipc.sock

# Send notification
echo '{"method":"notify","params":{"summary":"Hello","body":"World"}}' | \
  socat - UNIX-CONNECT:/tmp/havel-wm-ipc.sock

# Subscribe to events
echo '{"method":"subscribe","params":{"events":["window_created"]}}' | \
  socat - UNIX-CONNECT:/tmp/havel-wm-ipc.sock
```

**Events:**
- `window_created` - New window opened
- `window_destroyed` - Window closed
- `window_focused` - Focus changed
- `window_moved` - Window moved
- `window_resized` - Window resized
- `workspace_changed` - Workspace switched

---

## Protocol Summary

| Category | Protocol | Status | Notes |
|----------|----------|--------|-------|
| **Core** | xdg-shell | ✅ | Primary window protocol |
| **Core** | xwayland | ⚠️ Partial | X11 DnD only, full server missing |
| **Output** | wlr-output-management-v1 | ✅ NEW | Dynamic config |
| **Output** | wlr-output-power-v1 | ✅ NEW | DPMS |
| **Output** | xdg-output-v1 | ✅ | Metadata |
| **Output** | wlr-gamma-control-v1 | ✅ | Gamma/brightness |
| **Input** | wlr-foreign-toplevel-management-v1 | ✅ NEW | waybar taskbar |
| **Input** | wlr-pointer-constraints-v1 | ✅ NEW | Game cursor |
| **Input** | wlr-relative-pointer-v1 | ✅ NEW | Game mouse |
| **Input** | wlr-idle-inhibit-v1 | ✅ NEW | Video playback |
| **Input** | wlr-idle-notify-v1 | ✅ NEW | Screensaver |
| **Input** | wl_seat | ✅ | Input devices |
| **Input** | text-input-v3 | ✅ | IME support |
| **Surface** | wlr-layer-shell-v1 | ✅ | Panels/overlays |
| **Surface** | xdg-decoration-v1 | ✅ | Server decorations |
| **Data** | wl_data_device | ✅ | Clipboard |
| **Data** | wlr-primary-selection-v1 | ✅ | Primary selection |
| **Activation** | xdg-activation-v1 | ✅ | Focus requests |
| **Capture** | wlr-screencopy-v1 | ✅ | Screenshots/recording (grim, wf-recorder) |
| **Notification** | org.freedesktop.Notifications | ✅ | D-Bus notifications |
| **IPC** | Havel IPC | ✅ | JSON-RPC control |
| **Input** | wlr-virtual-pointer-v1 | ✅ NEW | Remote desktop |
| **Input** | wlr-data-control-v1 | ✅ NEW | Clipboard history |
| **Input** | wlr-input-method-v2 | ✅ NEW | IME input |
| **Input** | wlr-cursor-shape-v1 | ✅ NEW | Cursor themes |
| **Input** | wlr-tablet-v2 | ✅ | Graphics tablets |
| **Buffer** | wlr-linux-dmabuf-v1 | ✅ NEW | Hardware buffers |
| **Buffer** | wlr-export-dmabuf-v1 | ✅ NEW | Screen capture |
| **Timing** | wlr-presentation-time | ✅ NEW | Video sync |
| **Display** | wlr-fractional-scale-v1 | ✅ NEW | High DPI |
| **Color** | wlr-color-management-v1 | ✅ NEW | Color calibration |
| **Window** | wlr-ext-foreign-toplevel-list-v1 | ✅ NEW | Taskbar list |

---

## Testing

### Protocol Compliance
```bash
# Test layer shell (waybar)
waybar

# Test output management
wlr-randr --list-outputs

# Test notifications
notify-send "Test" "Hello from Havel WM"

# Test IPC
echo '{"method":"ping"}' | socat - UNIX-CONNECT:/tmp/havel-wm-ipc.sock
```

### Compatibility
- ✅ GTK4 applications
- ✅ Qt6 applications
- ✅ X11 applications (via Xwayland)
- ✅ Electron apps (VS Code, Discord)
- ✅ Web browsers (Firefox, Chrome)
- ✅ Terminal emulators (foot, kitty, alacritty)
- ✅ Panels (waybar)
- ✅ Launchers (wofi, rofi-wayland)
- ✅ Notification daemons (mako, swaync)

---

**Havel WM implements all major Wayland protocols for full desktop compatibility.**
