# Liquid Rounded Corners (KWin effect)

![Rounded windows with blur and shadows](docs/screenshot.png)

A KWin 6.8 (Plasma Wayland) effect that gives windows macOS-style edges:

- **Squircle corners.** The corners are superellipse arcs with continuous curvature, like macOS,
  not circles. The default is the macOS 26 Tahoe window radius (26).
- **Everything clipped to the same curve.** Blur, background contrast, liquid glass and client-side
  decorations all end exactly at the window's corner. No square blur poking out of a round window.
- **macOS edge.** A thin outline on the very edge (black in a dark colour scheme, a faint grey
  hairline in a light one), with a faint light rim just inside it.
- **Custom shadows.** A large, soft shadow pushed downwards (lighter when the window is inactive,
  crossfading on focus change), plus a tight contact shadow. KWin's native window shadows
  (decoration or client) are switched off for rounded windows.

## How it works

The effect sits at chain position 15, before blur (20). For each rounded window it:

1. draws its own analytic shadow onto the screen, outside the window shape only;
2. copies the backdrop under the window into an offscreen texture;
3. lets the rest of the chain (blur, contrast, the window itself) render into that texture, so
   blur still sees the real backdrop;
4. composites the texture back through the squircle mask and adds the edge outline and highlight.

The shadow is an exact Gaussian blur of the squircle along x, and a numerical integral along y,
so straight edges are exact. An invisible scene item covers the shadow area, so KWin repaints it
when the window moves. While the effect is loaded, KWin's own circular corner clip
(`Window::borderRadius`) is set to zero for rounded windows. It's restored on unload.

## Build

```sh
cmake -B build -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
```

Needs the KWin, Qt 6, KF6 (incl. KCMUtils) and ECM development files. It's built against
KWin 6.8.4, and KWin's effect API isn't stable, so rebuild after every KWin update.

## Try it safely (nested KWin)

```sh
./test/run-nested.sh
```

This opens a KWin session in a window, with an isolated config (`test/cfg/kwinrc`) and the plugin
from `build/`. Open test windows in it. The Konsole profile in `test/data` is translucent and
blurred:

```sh
WAYLAND_DISPLAY=liquidcorners-test XDG_CONFIG_HOME=test/cfg-home XDG_DATA_HOME=test/data-home konsole &
```

## Install on the real session

```sh
sudo cmake --install build
kwriteconfig6 --file kwinrc --group Plugins --key liquidroundedcornersEnabled true
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.loadEffect liquidroundedcorners
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.unloadEffect liquidroundedcorners   # to turn it off
```

Turn off other corner effects (e.g. *Shape Corners* / `kwin4_effect_shapecorners`) while using it.
The settings page is in System Settings → Window Management → Desktop Effects → Liquid Rounded
Corners → Configure.

## Settings (`kwinrc`, group `[Effect-liquidroundedcorners]`)

Lengths are logical pixels (points).

| Key | Default | Meaning |
|---|---|---|
| `CornerRadius` | 26 | Corner radius as macOS defines it. Tahoe: 26, Sequoia: 10. Also on the settings page |
| `Squircle` | 3 | Corner exponent: 2 = circular, 3 = macOS-like, higher = boxier. The visual size stays the same |
| `RoundMaximized` | true | Keep rounding maximized windows (macOS does) |
| `ShadowMaximized` | true | Draw shadows on maximized windows |
| `ShadowStrength` | 1.0 | Multiplies every shadow layer's opacity |
| `RoundLayerShell` | false | Also round layer-shell windows with their own scope (launchers, overlays). Off: only a window rule turns them on |
| `OutlineWidth` | 1 | Outer edge line width |
| `OutlineColor` | `0,0,0` | Outer edge line colour with a dark colour scheme (black) |
| `LightOutlineColor` | `0,0,0,62` | Outer edge line colour with a light colour scheme (black at 24%, a soft grey hairline) |
| `HighlightWidth` | 1 | Inner edge line width, just inside the outer line |
| `HighlightColor` | `112,112,112` | Inner edge line, active window (#707070) |
| `InactiveHighlightColor` | `112,112,112` | Inner edge line, inactive windows (#707070) |
| `ActiveShadowOffsetX/Y` | 0 / 22 | Active window shadow offset |
| `ActiveShadowBlur` | 70 | CSS-style blur radius (sigma = blur / 2) |
| `ActiveShadowSpread` | 4 | Grows the shadow shape |
| `ActiveShadowColor` | `0,0,0,143` | |
| `InactiveShadowOffsetX/Y`, `…Blur`, `…Spread`, `…Color` | 0 / 12, 40, 2, `0,0,0,90` | Inactive window shadow |
| `ContactShadowOffsetX/Y`, `…Blur`, `…Spread`, `…Color` | 0 / 1, 4, 0, `0,0,0,60` | Tight shadow right at the edge |
| `ActivateDuration` | 200 | Active/inactive shadow crossfade, ms |

The outline follows the global colour scheme, like macOS: `OutlineColor` when the scheme's
window background is dark, `LightOutlineColor` when it is light, switching as soon as the
colour scheme changes. The inner line only ever lightens the window (each channel becomes the
lighter of the window and `HighlightColor`): on dark windows it is a lighter rim inside the
outline, and on light windows, which are already lighter, only the 1px outline shows. The window shape is snapped to whole device
pixels, so the outline and inner line stay crisp (one pixel each at the default widths) even
when KWin places a window at a fractional position.

Apply changes with
`qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.reconfigureEffect liquidroundedcorners`.

## Window rules

Rules choose which windows get rounded corners and which get shadows. Edit them in the
settings page's **Window rules** tab: **Detect…** lets you click a window to fill in its class.
Rules are checked from the top and the first match decides; windows no rule matches get both.

The default rules leave these windows to KWin (no corners, no shadow from this effect):

| Rule | Matches | Why |
|---|---|---|
| Beacon search | class contains `beacon` | A search pill in a large transparent window |
| Plasma shell | class contains `plasmashell` | Shell UI |
| KRunner | class contains `krunner` | Launcher |
| Yakuake | class contains `yakuake` | Drop-down terminal flush with the screen edge |
| Albert, Ulauncher | class is `albert` / `ulauncher` | Launchers that draw their own shape |
| Conky | class contains `conky` | Desktop overlay |
| Xwayland Video Bridge | class contains `xwaylandvideobridge` | Invisible helper window, would get a shadow around nothing |
| Steam games (off) | class matches `^steam_app_` | Turn on to keep windowed games square |
| Picture-in-Picture (off) | title is `Picture-in-Picture` | Turn on to keep browser video popouts square |

A rule can also give a window only the shadow (it keeps its decoration's own corners), only
the corners, or its own corner radius. In kwinrc they're stored as:

```ini
[Effect-liquidroundedcorners]
RuleCount=1

[Effect-liquidroundedcorners][Rule 1]
Name=Beacon search
Property=class      # class or title
Mode=contains       # contains, exact or regex (all case-insensitive)
Pattern=beacon
Corners=false
Shadow=false
CornerRadius=-1     # -1 = the global CornerRadius
Enabled=true
```

The class is KWin's `resourceName resourceClass` (e.g. `konsole org.kde.konsole`); `exact`
accepts either half. Until `RuleCount` is written, the defaults above apply, plus a rule for
each class in the older `ExcludeClasses` key.

Popups, menus, tooltips, panels, the desktop and the lock screen are never touched, whatever the rules.

## Known limitations

- Windows animated by 3D rotation (Glide) or mesh deformation (Magic Lamp, Wobbly) are drawn
  without rounding while they animate, because the offscreen copy is a plain rectangle. Scale and
  slide animations are fine.
- Overview and window-thumbnail effects draw windows themselves, so thumbnails stay square.
- The highlight colour goes through KWin's colour management. Shadows are plain black blends, so
  their falloff looks slightly different on HDR outputs.
- Rounded windows can't hide what's beneath them, so windows below are always repainted.
  This costs a little GPU time.
