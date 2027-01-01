# Themes

Gridline's colours are set in **Settings > Theme** (also **View > Theme settings...**). **View > Dark theme** switches between the dark and the light theme.

## Appearance

- **Theme**: Dark, Light or Follow system.
- **Accent**, **Lit glyphs**, **LEDs** and **Song position**: the colours used for selection and focus, active tools and toggles, lamps, and the playback line.

## Adjust

- **Contrast** moves text and lines away from the panels, or closer to them.
- **Brightness** makes the panels, fields and grids lighter or darker. At -100% they are pitch black, in both the dark and the light theme. On the way down the text stays readable: in the light theme, once the panels are darker than its dark text can read on, the text, knobs and glyphs switch to their light versions.
- **White text and glyphs** draws text, browser folders and the icons of tools that are not in use in pure white, with dim and faint text as steps of the same white. It works on dark panels: with the light theme at its normal brightness the text stays dark, because white would not read on light panels. Take the brightness down and it turns white.

Every change asks **Keep** or **Revert** after a few seconds, as other display changes do, and **Reset colours** puts colours, contrast, brightness and white text back to the defaults.

## States shown by more than colour

These states do not rest on colour alone, so they read the same for anyone who sees colours differently and in every
theme, high contrast included. Each is also told by a shape or a line:

- **Channel rack select lamp**: filled while the channel is selected, hollow (an outline) when it is not.
- **Mixer meters**: a small triangle above the meter while it is over 0 dB.
- **Effects in the mixer's Slots view**: a line through the name while the effect is bypassed.

Screen readers hear the same states: the select lamp is a toggle named after its channel, pressed while selected; a
meter reads "over 0 dB"; a bypassed effect reads "bypassed".

## What follows the theme

The whole main window follows these settings: the top bar, the browser with its folders and icons, the playlist with its audio waveforms and clips, the channel rack, the mixer, the piano roll, menus and dialogs, and the bars of plugin windows. The title bar the desktop draws above Gridline's windows follows too: it is dark when Gridline's panels are dark and light when they are light (Windows 10 and 11, macOS, and X11 desktops that read the GTK theme variant, such as GNOME). On a native Wayland session the desktop draws that bar in its own colours.

What does not change:

- **Plugin faces.** Each built-in instrument and effect keeps its own panel design, as plugins from other makers keep theirs.
- **The control styles** Graphite, Hairline and Lumen (Settings > Theme > Controls) keep their own materials. The default style, Slate, is drawn from the theme.
- **The Gridline logo** in the About window and the splash screen.
- **Your colours.** Channel, pattern, track and clip colours stay the colours you picked; waveforms and notes are drawn in a lighter (dark theme) or deeper (light theme) shade of them, and lighter still with white text.

Window layouts never change the theme or its colours. Each layout draws its own controls in the
theme's colours. After a theme change, or when another window takes the focus, the main window, its menus and the plugin
windows keep the colours the theme sets.
