# swayng

swayng is an opinionated [sway]-compatible [Wayland] compositor.

## Origins and rationale

The developers behind [sway] have the philosophy to make sway 100% compatible with
i3 and actively disregard any issue/PR that collides with this philosophy. Things
like transparency, rounded borders, animations, fake fullscreen will not be merged
into sway.

SwayNG is a lousy attempt to free from those constraints. We try to be compatible
with sway, while adding modern eye-candy features.

## Base: SwayFX and SceneFX

swayng is built on top of [SwayFX], which is sway 1.12 rendered through [SceneFX]
(the wlroots scene API with blur, shadows and rounded corners) on stock
wlroots 0.20.

### Features from SwayFX

All are off by default; see `man 5 swayng`.

* Rounded corners: `corner_radius <px>`, `smart_corner_radius`. The title bar
  padding grows to fit the radius.

  ![Three windows whose corner radius changes from 12 to 0, 40 and back](assets/demo/corners.webp)

* Dim unfocused windows: `default_dim_inactive`, `dim_inactive_colors.*`
* Blur: `blur`, `blur_passes`, `blur_radius`, …
* Shadows: `shadows`, `shadow_blur_radius`, `shadow_color`, …
* Animations: `animation_duration_ms`
* Layer shell effects: `layer_effects <namespace> <effects>`
* `titlebar_separator`, `scratchpad_minimize`

### swayng features

See `man 5 swayng` for every option.

* **Scroll layouts**: `layout scrollh` and `layout scrollv` place windows in a
  row or a column that can be longer than the screen. Each window keeps its own
  length, and the container scrolls to keep the focused one in view.
  * `scroll next|prev|up|down|left|right` scrolls without changing the focus,
    `scroll snap` lines windows up with the edge, and `scroll preset next|prev`
    cycles the window through the lengths in `scroll_presets`.
  * A bar shows the icon of each window; click one to focus it, or use the wheel
    to scroll (`scroll_bar`).
  * Beside other windows a scroll gets an outline: `scroll_border`,
    `scroll_gaps`, `scroll_background`.

  ![A horizontal scroll of consoles and a browser, with gaps and without](assets/demo/scroll.webp)

* **Master layout**: `layout master` gives one window the left part of the
  workspace and places the others beside it, drawn smaller, in a common outline.
  * `master promote` swaps the focused slave with the master.
  * The slaves can be rows, tabs or a scroll (`slave_layout`), at 80% of their
    size (`slave_scale`), except X11 windows (`slave_scale_x11`).
    `master_width` sets the share of the master.
  * `master_new_window` and `slave_new_window` set where new windows go.
  * `master_border`, `master_outer_border`, `master_outer_gaps` and
    `master_background` set its borders and the space inside the outline.

  ![A master with its slaves in rows with gaps, then in tabs without](assets/demo/master.webp)

* **Overview**: `overview toggle [all|current|workspace]` shows the windows of
  all outputs, the focused output or the focused workspace as scaled cards. Pick
  one with the keyboard or the mouse, or drag it to another workspace.

  ![The overview of one workspace, then of all of them](assets/demo/overview.webp)

* **Automatic splits**: with `auto_split on` a new window splits the focused one
  along its longer side, which mimics the dwindle layout of other compositors.
  `auto_split_keep <percent>` sets the share the focused window keeps.

  ![Six windows that split the focused one in turn, then three close](assets/demo/dwindle.webp)

* **Application (fake) fullscreen**: `fullscreen application toggle` tells the
  client it is fullscreen while the window stays tiled. Plain `fullscreen toggle`
  no longer forces client fullscreen.

  ![A video covers the screen, then only its tile, then the browser window covers the screen](assets/demo/fullscreen.webp)

* **Directional resize**: `resize move left|right|up|down` pushes a border the
  way the key points.
* **IPC buffer limit**: `ipc_buffer_limit <MiB>` lets slow bars and scripts fall
  further behind before they are disconnected.
* **Outermost-tile rounding**: only the outer corners of a tile round. Tabbed and
  stacked title bars, nested containers and window junctions stay square.
* **Title bar icons**: application icon left of the title. Enabled by default;
  disable with `title_window_icon off`.

## AI coding in the year 2026

I'm not going to lie here, I'm not a developer. I can _read_ code to some degree,
but my skills are not good enough to code all of this. But in this day, we have AI.

### AI pull requests

It would be very hypocritical of me to not accept AI code. However, I will not accept
AI slop. You are still responsible for the code you submit.

In other words: I refuse to spend my time and tokens to review and understand code
you did not bother to spend your own time and tokens to understand.

## Compiling from source

Dependencies: meson, wayland, wayland-protocols, pcre2, json-c, pango, cairo,
xcb-ewmh, gdk-pixbuf2 (optional), scdoc (optional). wlroots 0.20 and SceneFX are
built from meson subprojects (`subprojects/*.wrap`) and installed with swayng.

    meson setup build/
    ninja -C build/
    sudo meson install -C build/ --no-rebuild

### Following upstream

* swayng commits sit on top of SwayFX: `git fetch swayfx && git rebase swayfx/master`.
* `subprojects/scenefx.wrap` pins the SceneFX commit from SwayFX's `flake.lock`;
  bump it with SwayFX, then `meson subprojects update`.
* `subprojects/wlroots.wrap` pins the wlroots 0.20 release tag.

## Configuration

If you already use i3 or sway, copy your config to `~/.config/swayng/config` and
it'll work out of the box. Otherwise, copy the sample configuration file from
`/etc/swayng/config`. Run `man 5 swayng` for the configuration reference.

## Running

Run `swayng` from a TTY or from a display manager.

[sway]: https://github.com/swaywm/sway
[Wayland]: https://wayland.freedesktop.org/
[SwayFX]: https://github.com/wlrfx/swayfx
[SceneFX]: https://github.com/wlrfx/scenefx
