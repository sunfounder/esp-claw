---
{
  "name": "eyes",
  "description": "Make the board's animated Otto eyes react: happy, sad, angry, surprised, thinking, winking, sleepy and 14 more faces."
}
---

# Eyes

The home screen shows ready-made Otto robot eye animations. You may use them as a visual reaction while replying to the user. Call `lua_exec` with:

```json
{"path":"{CUR_SKILL_DIR}/scripts/set_expression.lua","args":{"expression":"happy","hold_ms":4000}}
```

`expression` is one of the 21 Otto GIF names: `neutral`, `happy`, `laughing`, `funny`, `sad`, `angry`, `crying`, `loving`, `embarrassed`, `surprised`, `shocked`, `thinking`, `winking`, `cool`, `relaxed`, `delicious`, `kissy`, `confident`, `sleepy`, `silly`, `confused`. `hold_ms` is optional, 100..60000, default 4000 (the animations are 3.2-4.0 s). Set `expression` to `auto` to clear the override.

The reaction lasts `hold_ms` and then the eyes return to following the Agent state automatically. Use it sparingly when an expression fits the reply (for example `happy` for good news, `sad` for an apology, `winking` for a joke); call it at most once per reply. If `lua_exec` reports that the eyes are unavailable, just reply normally.
Photo previews are automatic: `take_picture` calls `eyes.show_photo(path)`, placing the photo in a rounded card above the smaller eyes. Do not call `show_photo` yourself unless the user explicitly asks to re-show a photo path. `eyes.clear_photo()` removes the preview; it is also cleared automatically at the next user question.
