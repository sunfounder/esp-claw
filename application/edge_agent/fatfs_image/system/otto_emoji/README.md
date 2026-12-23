# Otto emoji GIF assets

The GIF files in this directory come from from
[txp666/otto-emoji-gif-component](https://github.com/txp666/otto-emoji-gif-component) v1.4.0 (MIT license, see LICENSE).
They are 240x240 animated Otto robot expressions.

The 3.2 MB SYSTEM partition cannot hold all 21 GIFs together with the other firmware resources. This firmware image bundles the five core names needed for automatic state expressions:
`neutral`, `thinking`, `happy`, `sad`, `sleepy`.
All other names are loaded from DATA `/sdcard/otto_emoji/<name>.gif`.

At runtime the eyes loader looks in DATA first: place any of the 21 GIFs in `/sdcard/otto_emoji/<name>.gif` to override or extend this set.
The other upstream names are `laughing`, `funny`, `angry`, `crying`, `loving`, `embarrassed`, `surprised`, `shocked`, `winking`, `cool`, `relaxed`, `delicious`, `kissy`, `confident`, `silly`, `confused`.
## LVGL compatibility note

Upstream frames are delta-optimised with transparency (partial rectangles). LVGL's `lv_gif` decoder rendered those as hollow eyes on the black home screen. The copies here (and the copies placed in DATA `/sdcard/otto_emoji/`) were re-encoded from each composited frame as opaque full frames, keeping the same 240x240 canvas, frame delays, ordering and visuals. No transparency remains in the re-encoded GIFs.
