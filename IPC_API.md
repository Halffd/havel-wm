# Havel WM IPC API Reference

**Socket Path:** `$XDG_RUNTIME_DIR/havel-wm.sock` (or `/tmp/havel-wm.sock`)  
**Protocol:** JSON-RPC 2.0 over Unix domain socket  
**Encoding:** UTF-8 JSON with newline delimiter

---

## Connection

### Using socat
```bash
echo '{"method":"ping"}' | socat - UNIX-CONNECT:$XDG_RUNTIME_DIR/havel-wm.sock
```

### Using Python
```python
import socket, json
client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
client.connect('/tmp/havel-wm.sock')
client.send(b'{"method":"ping"}\n')
response = client.recv(4096)
```

### Using netcat
```bash
echo '{"method":"ping"}' | nc -U $XDG_RUNTIME_DIR/havel-wm.sock
```

---

## Request Format

```json
{
  "method": "<command_name>",
  "params": {
    "key": "value"
  }
}
```

---

## Response Format

### Success
```json
{
  "success": true,
  "result": { ... }
}
```

### Error
```json
{
  "success": false,
  "error": {
    "code": -1,
    "message": "Error description"
  }
}
```

---

## System Commands

### ping
Health check.

**Request:**
```json
{"method":"ping"}
```

**Response:**
```json
{"pong": true}
```

---

### get_version
Get compositor version information.

**Request:**
```json
{"method":"get_version"}
```

**Response:**
```json
{
  "name": "Havel WM",
  "version": "0.1.0",
  "wlroots": "0.20"
}
```

---

### get_stats
Get runtime statistics.

**Request:**
```json
{"method":"get_stats"}
```

**Response:**
```json
{
  "uptime_ms": 123456,
  "window_count": 5,
  "workspace_count": 10
}
```

---

### debug_info
Get debug information.

**Request:**
```json
{"method":"debug_info"}
```

**Response:**
```json
{
  "version": "0.1.0",
  "socket": "/tmp/havel-wm.sock",
  "clients": 2
}
```

---

### quit
Quit the compositor.

**Request:**
```json
{"method":"quit"}
```

---

### spawn
Spawn an application.

**Parameters:**
- `command` (string): Command to execute

**Request:**
```json
{"method":"spawn","params":{"command":"foot"}}
```

**Response:**
```json
{"success": true, "message": "Spawned: foot"}
```

---

## Window Commands

### get_windows
List all windows.

**Request:**
```json
{"method":"get_windows"}
```

**Response:**
```json
[
  {
    "id": 1,
    "app_id": "firefox",
    "title": "Mozilla Firefox",
    "workspace": 0,
    "x": 100,
    "y": 100,
    "width": 800,
    "height": 600,
    "floating": false,
    "fullscreen": false,
    "maximized": false,
    "minimized": false
  }
]
```

---

### get_window
Get specific window by ID.

**Parameters:**
- `id` (integer): Window ID

**Request:**
```json
{"method":"get_window","params":{"id":1}}
```

---

### get_focused
Get currently focused window.

**Request:**
```json
{"method":"get_focused"}
```

**Response:**
```json
{
  "id": 1,
  "app_id": "firefox",
  "title": "Mozilla Firefox"
}
```

---

### get_windows_by_app
Filter windows by app_id.

**Parameters:**
- `app_id` (string): Application ID

**Request:**
```json
{"method":"get_windows_by_app","params":{"app_id":"firefox"}}
```

---

### focus
Focus a specific window.

**Parameters:**
- `id` (integer): Window ID

**Request:**
```json
{"method":"focus","params":{"id":1}}
```

---

### close
Close a window.

**Parameters:**
- `id` (integer): Window ID

**Request:**
```json
{"method":"close","params":{"id":1}}
```

---

### minimize
Minimize a window.

**Parameters:**
- `id` (integer): Window ID

**Request:**
```json
{"method":"minimize","params":{"id":1}}
```

---

### maximize
Maximize a window.

**Parameters:**
- `id` (integer): Window ID

**Request:**
```json
{"method":"maximize","params":{"id":1}}
```

---

### restore
Restore a minimized/maximized window.

**Parameters:**
- `id` (integer): Window ID

**Request:**
```json
{"method":"restore","params":{"id":1}}
```

---

### move
Move a window.

**Parameters:**
- `id` (integer): Window ID
- `x` (integer): X position
- `y` (integer): Y position

**Request:**
```json
{"method":"move","params":{"id":1,"x":100,"y":100}}
```

---

### resize
Resize a window.

**Parameters:**
- `id` (integer): Window ID
- `width` (integer): New width
- `height` (integer): New height

**Request:**
```json
{"method":"resize","params":{"id":1,"width":800,"height":600}}
```

---

### set_floating
Toggle floating state.

**Parameters:**
- `id` (integer): Window ID
- `floating` (boolean): Floating state

**Request:**
```json
{"method":"set_floating","params":{"id":1,"floating":true}}
```

---

### set_window_opacity
Set window opacity.

**Parameters:**
- `id` (integer): Window ID
- `opacity` (float): Opacity (0.0-1.0)

**Request:**
```json
{"method":"set_window_opacity","params":{"id":1,"opacity":0.8}}
```

---

### set_window_fullscreen
Toggle fullscreen.

**Parameters:**
- `id` (integer): Window ID
- `fullscreen` (boolean): Fullscreen state

**Request:**
```json
{"method":"set_window_fullscreen","params":{"id":1,"fullscreen":true}}
```

---

### set_window_always_on_top
Toggle always-on-top.

**Parameters:**
- `id` (integer): Window ID
- `on_top` (boolean): Always on top state

**Request:**
```json
{"method":"set_window_always_on_top","params":{"id":1,"on_top":true}}
```

---

### window_rule
Add or replace a window rule.

A rule matches a window by app id, title, class (X11 `WM_CLASS`) or role
(X11 `WM_WINDOW_ROLE`) and forces floating, size, position and workspace.
Every criterion the rule carries has to match. `app_id` and `title` match
case-insensitively as a substring, `class` and `role` match exactly.

The rule is applied when a window appears, and the settings of the windows
the rules manage are remembered per window (app id and title): a window
that comes back starts from the settings it had, except for the values
the rule forces.

**Parameters (all optional, at least one match criterion is required):**
- `id` (string): Rule id. Without one the rule gets an id from its
  criteria, and a rule with the same criteria replaces the older one.
- `app_id` (string): Match the XDG app id (substring).
- `title` (string): Match the window title (substring).
- `class` (string): Match the X11 window class (exact).
- `role` (string): Match the X11 window role (exact).
- `floating` (boolean): Force the floating state.
- `width` / `height` (integer): Force the size, in pixels.
- `x` / `y` (integer): Force the position, in scene coordinates.
- `workspace` (integer): Force the workspace.

**Request:**
```json
{"method":"window_rule","params":{"app_id":"steam","floating":true,"width":1280,"height":720,"workspace":2}}
```

**Response:**
```json
{"success": true, "id": "r-c542f4841f311020"}
```

---

### window_rule_remove
Remove a window rule.

**Parameters:**
- `id` (string): Rule id (see `window_rules`)

**Request:**
```json
{"method":"window_rule_remove","params":{"id":"r-c542f4841f311020"}}
```

**Response:**
```json
{"success": true, "id": "r-c542f4841f311020"}
```

---

### window_rules
List the window rules.

**Request:**
```json
{"method":"window_rules"}
```

**Response:**
```json
{"rules": [{"id": "r-c542f4841f311020", "app_id": "steam", "title": "", "class": "", "role": "", "floating": true, "width": 1280, "height": 720, "workspace": 2}]}
```

---

## Workspace Commands

### get_workspace
Get current workspace.

**Request:**
```json
{"method":"get_workspace"}
```

**Response:**
```json
{"workspace": 0}
```

---

### get_workspaces
List all workspaces with windows.

**Request:**
```json
{"method":"get_workspaces"}
```

**Response:**
```json
{
  "workspaces": [
    {
      "id": 0,
      "window_count": 2,
      "windows": [...]
    }
  ],
  "active": 0
}
```

---

### workspace
Switch to workspace by number.

**Parameters:**
- `workspace` (integer): Workspace number (0-9)

**Request:**
```json
{"method":"workspace","params":{"workspace":2}}
```

---

### workspace_next
Switch to next workspace.

**Request:**
```json
{"method":"workspace_next"}
```

---

### workspace_prev
Switch to previous workspace.

**Request:**
```json
{"method":"workspace_prev"}
```

---

### move_to_workspace
Move window to workspace.

**Parameters:**
- `window_id` (integer): Window ID
- `workspace` (integer): Workspace number

**Request:**
```json
{"method":"move_to_workspace","params":{"window_id":1,"workspace":2}}
```

---

## Display Commands

### set_gamma
Set gamma correction.

**Parameters:**
- `gamma` (float): Gamma value (0.1-2.0)

**Request:**
```json
{"method":"set_gamma","params":{"gamma":1.2}}
```

---

### set_temperature
Set color temperature.

**Parameters:**
- `temperature` (integer): Temperature in Kelvin (3000-6500)

**Request:**
```json
{"method":"set_temperature","params":{"temperature":4500}}
```

---

### set_brightness
Set brightness.

**Parameters:**
- `brightness` (float): Brightness (0.1-1.0)

**Request:**
```json
{"method":"set_brightness","params":{"brightness":0.8}}
```

---

### get_display_settings
Get all display settings.

**Request:**
```json
{"method":"get_display_settings"}
```

**Response:**
```json
{
  "gamma": 1.0,
  "temperature": 6500,
  "brightness": 1.0,
  "grayscale": false,
  "negative": false
}
```

---

## Compositing Commands

Wayland compositors still composite scenes that are not eligible for
direct scan-out. Havel's compositing state controls wlroots' forced-render
lock: when enabled, the scene is always rendered; when disabled, wlroots
may use direct scan-out for an eligible scene.

### get_compositing
Get the current forced-compositing state.

**Request:**
```json
{"method":"get_compositing"}
```

**Response:**
```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "success": true,
    "compositing": true
  }
}
```

---

### set_compositing
Enable or disable forced scene rendering.

**Parameters:**
- `enabled` (boolean): `true` forces rendering; `false` permits direct
  scan-out when the current scene is eligible.

**Request:**
```json
{"method":"set_compositing","params":{"enabled":false}}
```

**Response:**
```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "success": true,
    "compositing": false
  }
}
```

---

### toggle_compositing
Toggle forced scene rendering and return the resulting state.

**Request:**
```json
{"method":"toggle_compositing"}
```

**Response:**
```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "success": true,
    "compositing": false
  }
}
```

The built-in `Meta+Shift+P` keybinding invokes the same toggle.

---

## Plugin Commands

### get_plugins
List all loaded plugins.

**Request:**
```json
{"method":"get_plugins"}
```

**Response:**
```json
{
  "plugins": [
    {"name": "alt_tab", "enabled": true},
    {"name": "scale", "enabled": true}
  ]
}
```

**Note:** enable_plugin / disable_plugin / configure_plugin are not
supported. Plugin config is a read-only parsed file
(`~/.config/havel-wm/plugins.json`); edit it and call `reload_config`
to apply changes.

### plugin_command
Send a command to a plugin.

**Parameters:**
```json
{"method":"plugin_command","params":{"plugin":"scale","cmd":"open","arg":""}}
```

`cmd` and `arg` are plugin specific. The `scale` plugin (present-windows
overview) accepts:

| cmd | arg | effect |
|-----|-----|--------|
| `toggle` | - | open the overview, or close it when it is open |
| `open` | - | open the overview |
| `close` | - | close the overview (the windows animate back) |
| `search` | text | filter the windows by title / app id |
| `select` | - | focus the selected window and close the overview |
| `move` | workspace | move the selected window to that workspace (0-based) |

### settings
Read or write a compositor setting. The value is always a string.

**Parameters:**
```json
{"method":"settings","params":{"action":"set","key":"gamma","value":"1.2"}}
{"method":"settings","params":{"action":"get","key":"gamma"}}
{"method":"settings","params":{"action":"list"}}
```

A key of the form `plugin.<plugin>.<key>` writes a plugin setting and
applies it to the running plugin. This is the path the Havel function
`plugin_config(<plugin>, <key>, <value>)` takes, so a script and an IPC
client restyle the same plugin:

```json
{"method":"settings","params":{"action":"set","key":"plugin.server_decoration.titleBarHeight","value":"28"}}
{"method":"settings","params":{"action":"set","key":"plugin.server_decoration.focusedColor","value":"0.1,0.2,0.3,1"}}
```

See the window decoration keys in the README.

---

## Notification Commands

### notify
Send a notification.

**Parameters:**
- `summary` (string): Notification title
- `body` (string): Notification body
- `app` (string, optional): Application name
- `timeout` (integer, optional): Timeout in ms

**Request:**
```json
{"method":"notify","params":{"summary":"Hello","body":"World","app":"test","timeout":5000}}
```

**Response:**
```json
{"id": 1}
```

---

### close_notification
Close notification by ID.

**Parameters:**
- `id` (integer): Notification ID

**Request:**
```json
{"method":"close_notification","params":{"id":1}}
```

---

## Screenshot Commands

### screenshot
Take fullscreen screenshot.

**Parameters:**
- `path` (string, optional): Output path

**Request:**
```json
{"method":"screenshot","params":{"path":"~/screenshot.png"}}
```

---

### screenshot_window
Screenshot active window.

**Parameters:**
- `path` (string, optional): Output path

**Request:**
```json
{"method":"screenshot_window","params":{"path":"~/window.png"}}
```

---

### screenshot_region
Screenshot region.

**Parameters:**
- `x` (integer): X position
- `y` (integer): Y position
- `w` (integer): Width
- `h` (integer): Height
- `path` (string, optional): Output path

**Request:**
```json
{"method":"screenshot_region","params":{"x":0,"y":0,"w":800,"h":600,"path":"~/region.png"}}
```

---

---

## Audio/Video Recording Commands

### audio_record
Start audio recording.

**Parameters:**
- `path` (string, optional): Output path (default: ~/recording.wav)
- `duration` (integer, optional): Duration in seconds (0 = until stopped)
- `source` (string, optional): Audio source (default: auto)

**Request (timed):**
```json
{"method":"audio_record","params":{"path":"~/voice.wav","duration":30}}
```

**Request (until stopped):**
```json
{"method":"audio_record","params":{"path":"~/voice.wav"}}
```

**Response:**
```json
{
  "success": true,
  "path": "~/voice.wav",
  "message": "Audio recording started",
  "pid": 12345
}
```

---

### video_record
Start screen recording.

**Parameters:**
- `path` (string, optional): Output path (default: ~/recording.mp4)
- `duration` (integer, optional): Duration in seconds (0 = until stopped)
- `geometry` (string, optional): Region to record (e.g., "1920x1080+0+0")
- `framerate` (integer, optional): Framerate (default: 30)

**Request (fullscreen):**
```json
{"method":"video_record","params":{"path":"~/screen.mp4","framerate":60}}
```

**Request (region):**
```json
{"method":"video_record","params":{"geometry":"800x600+100+100","path":"~/region.mp4"}}
```

**Request (timed):**
```json
{"method":"video_record","params":{"duration":60,"path":"~/timed.mp4"}}
```

**Response:**
```json
{
  "success": true,
  "path": "~/screen.mp4",
  "message": "Video recording started",
  "pid": 12346
}
```

---

### stop_recording
Stop a running recording.

**Parameters:**
- `pid` (integer): Process ID of recording

**Request:**
```json
{"method":"stop_recording","params":{"pid":12345}}
```

**Response:**
```json
{
  "success": true,
  "message": "Recording stopped (PID: 12345)"
}
```

---


---

## Cursor Control Commands

### get_cursor_position
Get current cursor position.

**Request:**
```json
{"method":"get_cursor_position"}
```

**Response:**
```json
{
  "success": true,
  "x": 1920,
  "y": 1080
}
```

---

### warp_cursor
Move cursor to specific position.

**Parameters:**
- `x` (integer): X coordinate
- `y` (integer): Y coordinate

**Request:**
```json
{"method":"warp_cursor","params":{"x":100,"y":100}}
```

**Response:**
```json
{
  "success": true,
  "x": 100,
  "y": 100
}
```

---

### set_cursor_theme
Change cursor theme.

**Parameters:**
- `theme` (string): Cursor theme name (e.g., "Adwaita", "DMZ-White")
- `size` (integer, optional): Cursor size (16-128, default: 24)

**Request:**
```json
{"method":"set_cursor_theme","params":{"theme":"Adwaita","size":32}}
```

**Response:**
```json
{
  "success": true,
  "theme": "Adwaita",
  "size": 32
}
```

**Note:** Theme changes require compositor restart to take effect.

---

### set_cursor_size
Change cursor size.

**Parameters:**
- `size` (integer): Cursor size (16-128)

**Request:**
```json
{"method":"set_cursor_size","params":{"size":48}}
```

**Response:**
```json
{
  "success": true,
  "size": 48
}
```

---

### hide_cursor
Hide cursor until next motion.

**Request:**
```json
{"method":"hide_cursor"}
```

**Response:**
```json
{
  "success": true
}
```

---

### show_cursor
Show cursor if hidden.

**Request:**
```json
{"method":"show_cursor"}
```

**Response:**
```json
{
  "success": true
}
```

---

### set_cursor_warp
Enable/disable cursor warping on focus change.

**Parameters:**
- `enabled` (boolean): Enable warping

**Request:**
```json
{"method":"set_cursor_warp","params":{"enabled":true}}
```

**Response:**
```json
{
  "success": true,
  "enabled": true
}
```

---

## Cursor Themes

Common cursor themes available on most systems:

| Theme | Description |
|-------|-------------|
| `Adwaita` | GNOME default |
| `DMZ-White` | Classic white cursor |
| `DMZ-Black` | Classic black cursor |
| `breeze_cursors` | KDE default |
| `xcursor-bibata-modern` | Modern animated |

Install additional themes:
```bash
# Arch Linux
sudo pacman -S adwaita-icon-theme dmz-cursor-theme

# Debian/Ubuntu
sudo apt install adwaita-icon-theme dmz-cursor-theme
```

## Dependencies

Screenshot and recording commands require:

- **grim** - Screenshot utility
- **slurp** - Region selection (for region screenshots)
- **wf-recorder** - Screen recording
- **arecord** (alsa-utils) - Audio recording

Install with:
```bash
# Arch Linux
sudo pacman -S grim slurp wf-recorder alsa-utils

# Debian/Ubuntu
sudo apt install grim slurp wf-recorder alsa-utils
```


## Configuration Commands

### reload_config
Reload configuration file.

**Request:**
```json
{"method":"reload_config"}
```

---

### get_config
Get configuration path.

**Request:**
```json
{"method":"get_config"}
```

**Response:**
```json
{
  "config_path": "~/.config/havel-wm/plugins.json"
}
```

---

## Event Subscription

### subscribe
Subscribe to events.

**Parameters:**
- `events` (array, optional): Event types to subscribe

**Event Types:**
- `window_created`
- `window_destroyed`
- `window_focused`
- `window_title_changed`
- `window_moved`
- `window_resized`
- `workspace_changed`
- `all` (subscribe to all)

**Request:**
```json
{"method":"subscribe","params":{"events":["window_created","workspace_changed"]}}
```

**Response:**
```json
{"subscribed": true}
```

**Events (server-pushed):**
```json
{
  "jsonrpc": "2.0",
  "method": "window_created",
  "params": {
    "id": 1,
    "app_id": "firefox",
    "title": "Mozilla Firefox",
    "workspace": 0
  }
}
```

---

### unsubscribe
Unsubscribe from events.

**Request:**
```json
{"method":"unsubscribe"}
```

---

## Examples

### Bash + socat
```bash
# Ping
echo '{"method":"ping"}' | socat - UNIX-CONNECT:/tmp/havel-wm.sock

# Get windows
echo '{"method":"get_windows"}' | socat - UNIX-CONNECT:/tmp/havel-wm.sock

# Send notification
echo '{"method":"notify","params":{"summary":"Test","body":"Hello"}}' | \
  socat - UNIX-CONNECT:/tmp/havel-wm.sock

# Subscribe to events
echo '{"method":"subscribe","params":{"events":["window_created"]}}' | \
  socat - UNIX-CONNECT:/tmp/havel-wm.sock
```

### Python
```python
import socket, json

def ipc_call(method, params=None):
    client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    client.connect('/tmp/havel-wm.sock')
    request = {"method": method, "params": params or {}}
    client.send((json.dumps(request) + '\n').encode())
    response = client.recv(4096)
    client.close()
    return json.loads(response)

# Usage
print(ipc_call("ping"))
print(ipc_call("get_windows"))
ipc_call("notify", {"summary": "Hello", "body": "World"})
```

### JavaScript (Node.js)
```javascript
const net = require('net');

function ipcCall(method, params = {}) {
    return new Promise((resolve, reject) => {
        const client = net.createConnection('/tmp/havel-wm.sock', () => {
            const request = JSON.stringify({ method, params }) + '\n';
            client.write(request);
        });
        
        client.on('data', (data) => {
            resolve(JSON.parse(data.toString()));
            client.end();
        });
        
        client.on('error', reject);
    });
}

// Usage
ipcCall('ping').then(console.log);
ipcCall('notify', { summary: 'Hello', body: 'World' }).then(console.log);
```

---

## Error Codes

| Code | Description |
|------|-------------|
| -1 | General error |
| -2 | Invalid JSON |
| -3 | Unknown method |
| -4 | Invalid parameters |
| -5 | Window not found |
| -6 | Workspace not found |
| -7 | Output not found |

---

**For more examples, see:** `test_ipc.sh`, `demo_ipc.sh`, `ipc_client.py`
