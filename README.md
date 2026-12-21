# fcitx5-virtualkeyboard-ui

## What's this?

A virtual keyboard UI module for [Fcitx5](https://github.com/fcitx/fcitx5), based on ClassicUI bundled in Fcitx5.
The main target environment of this module is [Weston](https://gitlab.freedesktop.org/wayland/weston/).
On X11, it partially works but not yet perfect, need further work.

Currently following languages/layouts are supported:

* English (using keyboard-us)
* Japanese (using fcitx5-anthy or fcitx5-mozc)
* Korean (using fcitx5-hangul)
* Russian (using keyboard-ru)
* Simplified Chinese (using fcitx5-chinese-addons)
* Traditional Chinese (using fcitx5-chewing)

[![Demo Movie for fcitx5-virtualkeyboard-ui](https://img.youtube.com/vi/f1QBqWy_Ps4/0.jpg)](https://www.youtube.com/watch?v=f1QBqWy_Ps4)

## Prerequisites

* For fcitx5-virtualkeyboard-ui `master` branch:
  * Fcitx5 5.1.6 or later is required (`REQUIRED_FCITX5_VERSION` in CMakeLists.txt).
    5.1.6 is the adopted lower bound of this branch; it is not claimed to be the
    absolute minimum version. No patches to Fcitx5 itself are assumed by the
    current implementation.
  * json-c 0.14 or later is required only when building with
    `ENABLE_CUSTOM_LAYOUT=ON` (the option is OFF by default; with OFF,
    json-c is neither searched for nor linked). The bound is based on the
    public tokener APIs (`json_tokener_get_parse_end()` etc.) that the
    safe parsing of the standard US layout JSON uses; 0.14 is the adopted
    requirement of this branch, not a claim about the first release where
    those APIs appeared.
* For fcitx5-virtualkeyboard-ui `fcitx-5.0.8` branch:
  * [fcitx5 5.0.8+virtual-keyboard-prerequisites](https://github.com/clear-code/fcitx5/tree/5.0.8%2Bvirtual-keyboard-prerequisites)

Optionally Fcitx5's inputmethod addons listed above are also required to support each languages.

In Yocto environment, you can use [meta-inputmethod](https://gitlab.com/clear-code/meta-inputmethod) to install these prerequisites.
The yocto recipe for fcitx5-virtualkeyboard-ui itself isn's published. If you need it, please contact us.

## How to build

```console
$ cmake -B build
$ cmake --build build
$ cmake --install build
```

On Linux, the final UI module exports only `fcitx_addon_factory_instance`.
A linker supporting the export allowlist (an anonymous version script) is
required and checked by a configure-time link test; no target executable is
run, including when cross-compiling. This preventive export minimization is
not applied on non-Linux platforms. Public APIs, registration strings and
protocol wire names are unchanged.

To build the JSON layout loader and install the layout data under
`<PkgData>/virtualkeyboardui/`, pass `-DENABLE_CUSTOM_LAYOUT=ON` to the
first CMake command. This option is OFF by default.

Unit tests require both `ENABLE_CUSTOM_LAYOUT=ON` and `BUILD_TESTING=ON`.

## Runtime configuration

### Example Fcitx5 configuration

Before starting Fcitx5, add the input methods you want to use to your
Fcitx5 profile. The example below defines one group per language.

`~/.config/fcitx5/profile`

```ini
[Groups/0]
# Group Name
Name=US
# Layout
Default Layout=us
# Default Input Method
DefaultIM=keyboard-us

[Groups/0/Items/0]
# Name
Name=keyboard-us
# Layout
Layout=

[Groups/1]
# Group Name
Name=JP
# Layout
Default Layout=us
# Default Input Method
DefaultIM=anthy

[Groups/1/Items/0]
# Name
Name=keyboard-us
# Layout
Layout=

[Groups/1/Items/1]
# Name
Name=anthy
# Layout
Layout=

[Groups/2]
# Group Name
Name=CH
# Layout
Default Layout=us
# Default Input Method
DefaultIM=pinyin

[Groups/2/Items/0]
# Name
Name=keyboard-us
# Layout
Layout=

[Groups/2/Items/1]
# Name
Name=pinyin
# Layout
Layout=

[Groups/3]
# Group Name
Name=TW
# Layout
Default Layout=us
# Default Input Method
DefaultIM=chewing

[Groups/3/Items/0]
# Name
Name=keyboard-us
# Layout
Layout=

[Groups/3/Items/1]
# Name
Name=chewing
# Layout
Layout=

[Groups/4]
# Group Name
Name=KR
# Layout
Default Layout=us
# Default Input Method
DefaultIM=hangul

[Groups/4/Items/0]
# Name
Name=keyboard-us
# Layout
Layout=

[Groups/4/Items/1]
# Name
Name=hangul
# Layout
Layout=

[Groups/5]
# Group Name
Name=RU
# Layout
Default Layout=us
# Default Input Method
DefaultIM=keyboard-ru

[Groups/5/Items/0]
# Name
Name=keyboard-ru
# Layout
Layout=

[GroupOrder]
0=US
1=JP
2=CH
3=TW
4=KR
5=RU
```

`~/.config/fcitx5/config`

* Avoid displaying IM information that causes trouble when switching languages.

```ini
...
[Behavior]
ShowInputMethodInformation=False
...
```

### Starting Fcitx5 under Weston

Weston's `[input-method]` section takes an executable path. Use a shell
script to pass the UI options to Fcitx5. Disabling the built-in ClassicUI
prevents both UIs from trying to bind the same input panel.

Save the following as `~/.local/bin/fcitx5-launch` (create the directory
if needed). Adjust the path to `fcitx5` if it is installed elsewhere.

```sh
#!/bin/sh
exec /usr/bin/fcitx5 --ui virtualkeyboardui --disable classicui "$@"
```

Make the script executable:

```console
$ chmod +x ~/.local/bin/fcitx5-launch
```

Add or update the `[input-method]` section in `~/.config/weston.ini`.
Replace `/home/alice` with your home directory so that `path` contains
the absolute path to the script.

```ini
[input-method]
path=/home/alice/.local/bin/fcitx5-launch
```

Restart Weston to launch Fcitx5 with the new settings.

### Keyboard display and key repeat

Edit `conf/classicui.conf` in the Fcitx5 configuration directory
(normally `~/.config/fcitx5/conf/classicui.conf`) and restart Fcitx5.
This file is [shared with ClassicUI](#configuration-shared-with-classicui).

#### Preedit display

The keyboard shows preedit text by default, including when the input method
sends it to the application. Set `ShowPreedit=False` to hide preedit on the
keyboard only. Application-side preedit is unchanged and candidates remain
visible.

#### Physical key hints

Mozc describes the physical keys its candidate window uses, such as the "Tab to
select" footer and the "press Escape to go back" note of its usage view. Those
descriptions are hidden on the keyboard by default, since the keyboard has no
such keys; the candidate index that follows the description is kept. Set
`ShowPhysicalKeyHints=True` to show them again. Preedit, candidates and the
text of other input methods are never changed. While the usage view is open,
tapping its description returns to the candidates.

#### Key repeat

Hold a key to repeat it after a 400 ms delay. This feature is disabled
by default. To enable deletion, cursor movement and text repetition,
add the following to `conf/classicui.conf`:

```ini
RepeatRate=40

[RepeatGroups]
0=Delete
1=Cursor
2=Text
```

`RepeatRate` is repeats per second (maximum 100); set it to `0` to
disable repeat. List the desired group names in `[RepeatGroups]`, using
consecutive entries starting at `0`:

| Group | Keys |
| --- | --- |
| Delete | Backspace, Delete |
| Cursor | Arrow keys, Home, End, Page Up, Page Down |
| Text | Letters, digits, punctuation |
| Composition | Space, Enter (not runtime-tested) |

For deletion only, keep just `0=Delete`. An empty list enables no
groups. Names are case-sensitive; order and duplicates do not affect
the selected groups. Unknown names are ignored with a warning. Not all
layout-specific keys support repetition. Shift and layout/language
switch keys do not repeat.

Release the key or move outside it to stop. Leaving the panel,
switching focus or hiding the panel also cancels repeat. Press again
to start a new repeat; returning to the key does not resume it.

Limitations:

- Available only when the keyboard is displayed using Wayland, not X11.
- Repeat does not start while the on-screen Shift latch is on.
- The 400 ms delay is fixed; desktop repeat settings are not used.

### Custom keyboard layouts

With `ENABLE_CUSTOM_LAYOUT=ON`, the keyboard loads standard JSON layouts for
US (`us.json`), Russian (`ru.json`), Korean (`ko.json`), Pinyin (`zh_CN.json`),
Chewing (`zh_TW.json`) and Anthy (`ja.json`). If a standard JSON cannot be
obtained or parsed, or its selected layer fails strict validation, that
keyboard state uses its built-in arrays.

Use `layouts.conf` to select a custom `.ext.json` file. Standard language
JSON files cannot be selected through `layouts.conf`. For the list of files,
an example configuration and current constraints, see the keyboard layout
documentation in [English](src/keyboards/README.md) or
[Japanese](src/keyboards/README.ja.md).

Mozc uses built-in keys in both builds, not either JSON path: `ja.json`
requires Anthy-specific state and key classes. Its four-row layout follows
Anthy, including the right-hand number pad and aligned cursor keys. `A#`
switches letters/symbols; `#S` switches the number pad to compact mode controls
(あ/ア/ｱ and half/full-width alphanumeric). The mode controls require all five
Mozc actions. `全角` switches between the previous Japanese mode and half-width
ASCII. Romaji/kana typing-method switching is not supported. Like the Anthy
keyboard, it has no Escape key; use Backspace to cancel a conversion.

## Verified range

Runtime checks under Weston have covered US and Anthy layouts, a selected
Custom layout, and Mozc input, conversion and character-type switching.
These checks do not cover every layout or input method. X11 support is
build-verified only.

Key repeat was tested with a virtual mouse on Weston 13 and Fcitx 5.1.6
and 5.1.24. Real touch/mouse input, other clients and many IM-specific
interactions remain unverified.

## Known issues

### Backspace and Left arrow

With Shift latched, Backspace can still delete extra committed text;
disabling repeat does not fix this existing issue. In weston-editor,
the first Left-arrow press did not move the cursor in the tests; the
cause is unresolved.

### Configuration shared with ClassicUI

This UI was originally derived from Fcitx5's ClassicUI and still reads and
writes its configuration file, `conf/classicui.conf`. Options specific to
the virtual keyboard, such as `ShowPreedit`, `ShowPhysicalKeyHints` and the
repeat settings, are stored alongside inherited UI settings. Common
settings are not isolated between the two UIs.

We plan to introduce `conf/virtualkeyboardui.conf` in a forthcoming 5.1.x
release, with a migration path for existing settings. The new user
configuration will take precedence; if it does not exist, settings will be
inherited from `conf/classicui.conf`. Subsequent saves will use only the new
file, leaving `conf/classicui.conf` unchanged. This separation is not yet
implemented.
