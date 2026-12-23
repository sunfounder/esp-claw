# eyes Lua module

Expose the home-screen animated Otto eyes to Lua and to the ESP-Claw Agent. Requires `CONFIG_SYSTEM_UI_HOME_EYES` and the ready-made 240x240 Otto GIF expressions (txp666/otto-emoji-gif-component).

## API

- `eyes.set(expression, hold_ms)` — override the eyes for `hold_ms` milliseconds (100..60000, default 4000). Returns `true`; on failure returns `nil, message`. A later successful call replaces the current override. When it expires, the eyes follow Agent activity again.
- `eyes.auto()` — clear the override immediately and return to automatic Agent-driven expressions.
- `eyes.show_photo(path)` — show a captured JPEG above the eyes in a rounded 208x156 card (the GIF shrinks to 150x150 below it). Returns `true` when the request is accepted; loading is asynchronous. Call from the `take_picture` script or directly.
- `eyes.clear_photo()` — remove the preview and restore the full-size eyes.

Expressions (the 21 Otto GIF names): `neutral`, `happy`, `laughing`, `funny`, `sad`, `angry`, `crying`, `loving`, `embarrassed`, `surprised`, `shocked`, `thinking`, `winking`, `cool`, `relaxed`, `delicious`, `kissy`, `confident`, `sleepy`, `silly`, `confused`.

A missing GIF asset is logged by System UI and leaves the current face on screen; the call itself only accepts the name and timer. Put all 21 GIFs in DATA `/sdcard/otto_emoji/<name>.gif`; a core subset is bundled in SYSTEM.

The call is non-blocking and only records the override; the LVGL timer applies it to the display.

## Example

```lua
local eyes = require("eyes")
assert(eyes.set("happy", 4000))
```

The bundled `eyes` skill tells the Agent when and how to call it through `lua_exec`.
The `take_picture` script automatically calls `eyes.show_photo(save_path)` after saving; the preview is cleared when the next Agent turn starts after an idle gap, or via `eyes.clear_photo()`.