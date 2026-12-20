# Clarté

Clarté is a small, independent native Wayland calculator for the Noctalia desktop.
Its name is French for clarity. The icon pairs an indigo body and lavender keys with
a warm gold display and equals key, alongside Lucarne, Lueur, Veilleuse, Rossignol
and Luciole.

![Clarté](docs/screenshot.png)

Clarté uses the pinned C++23 Noctalia UI toolkit from Luciole for rendering and
controls, and libqalculate (the math engine Noctalia also uses) for calculations.
It uses Wayland, EGL/OpenGL ES and GLib/GIO directly, without GTK or Qt.
It appears as **Calculator** in launchers; its Wayland and desktop-entry ID is
`local.clarte.Calculator`.

## Build and run

On Arch or CachyOS, see the dependencies in [`packaging/arch/PKGBUILD`](packaging/arch/PKGBUILD).
Meson verifies the pinned Luciole source archive on first setup.

```sh
meson setup build
meson compile -C build
meson test -C build --print-errorlogs
./build/clarte
./build/clarte --evaluate '5 km to mi'
```

`--evaluate` (or `-e`) prints one result without opening a window. The expression can
be quoted or given as separate words, as in `clarte -e 5 km to mi`.

## Calculating

Type an expression or use the keypad, then press Enter or **=**. The expression sits
above the result; after a result, typing an operator continues from it (`ans`), and
typing a digit starts over. Right after a result, one-value keys such as **√**, **sin**
or **ln** apply to it. Approximate results are marked with ≈. Results show at most 12
significant digits, switching to scientific notation (`1.26765060023E30`) when a number is
too large or too small (below 0.000001), and amounts of money always show two decimals (`$3.33`). The numeric keypad's
decimal key always types a decimal point, also on layouts that put a comma there.

The mode button on the left of the header switches between five modes. Clarté
remembers the mode and its settings for the next start.

| Mode | What you can do |
| --- | --- |
| Basic | Full expressions with precedence, parentheses, percentages and `ans`. |
| Scientific | Degrees or radians, exact fractions, trigonometry, logarithms, complex numbers and factorials. Try `sin(30)`, `sqrt(-1)` or `factor(60)`. |
| Programmer | Binary, octal, decimal or hexadecimal with bitwise operations and shifts. The result shows in all four bases; click a base to type in it. |
| Financial | Payment, present and future value, interest, periods and depreciation. Each button shows its argument list. Try `pmt(5%/12, 60, -10000)`. |
| Convert | Units for length, mass, temperature, area, volume, speed, time, data size or currency. Choose **Expression** for any conversion such as `60 mph to km/h`. |

Currency conversions use libqalculate's packaged or locally cached rates; Clarté
never fetches rates itself. After a currency conversion the status line shows the
date of the rates it used. `qalc --exrates`, from libqalculate, downloads current
rates to your cache, and Clarté uses them from its next start. Expressions use a decimal point and commas between
function arguments.

| Shortcut | Action |
| --- | --- |
| `Enter` or `=` | Calculate |
| `Esc` | Clear, or close the open panel |
| `Ctrl+1` … `Ctrl+5` | Basic … Convert mode |
| `Ctrl+L` | Select the expression |
| `Ctrl+C` / `Ctrl+V` | Copy the selection, or the result when nothing is selected / paste |
| `Ctrl+Shift+C` | Copy the result |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo / redo typing |
| `Ctrl+H` | History; click an entry to use its expression again |
| `F1` / `F10` | Shortcuts / main menu |
| `Ctrl+W` or `Ctrl+Q` | Close the window |

The 100 most recent calculations are kept in `$XDG_STATE_HOME/clarte/history.sqlite3`,
and the mode and its settings in `$XDG_STATE_HOME/clarte/settings.json`
(`~/.local/state/clarte/` by default). **Clear History** in the main menu or the history panel removes them after you confirm.

## Noctalia colors

Corners follow Noctalia's shell corner-radius setting live, including square corners at zero.

To follow your desktop theme, enable **Luciole** under **Noctalia → Settings →
Templates**. Clarté reads `$XDG_CONFIG_HOME/luciole/colors.toml`
(`~/.config/luciole/colors.toml` by default) and updates automatically. Without
that file it uses Luciole's built-in dark palette.

## License

Clarté is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License, version 3 or (at your option) any later version. See [LICENSE](LICENSE). The clipboard code adapted from Veilleuse keeps its MIT notice (`LICENSE.clipboard`). Code from other projects keeps its original license; see Credits.

## Build the Arch/CachyOS package

From the project root, create the local source archive and run `makepkg`:

```sh
tar -czf packaging/arch/clarte-0.3.0.tar.gz --transform='s,^,clarte-0.3.0/,' \
  meson.build src assets subprojects/luciole.wrap subprojects/packagefiles tests \
  LICENSE LICENSE.clipboard README.md
makepkg -D packaging/arch
```

The recipe takes Clarté's source from this local archive and verifies the
downloaded Luciole toolkit against its pinned checksum.

## Credits

Thanks to these open source projects:

- [Luciole](https://github.com/noctalia-dev/luciole) (MIT): the Noctalia UI toolkit Clarté is built on, pinned in `subprojects/`.
- [libqalculate](https://github.com/Qalculate/libqalculate) (GPL-2.0-or-later): the calculation engine behind every result.
- [Noctalia](https://github.com/noctalia-dev/noctalia) (MIT): the desktop shell whose palette and look Clarté follows.
