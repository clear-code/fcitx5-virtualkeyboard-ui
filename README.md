# fcitx5-virutalkeyboard-ui

## What's this?

A virtual keyboard UI module for [Fcitx5](https://github.com/fcitx/fcitx5), based on ClassicUI bundled in Fcitx5.
The main target environment of this module is [Weston](https://gitlab.freedesktop.org/wayland/weston/).
On X11, it partially works but not yet perfect, need further work.

Currently following languages/layouts are supported:

* English (using keyboard-us)
* Japanese (using fcitx5-anthy or fcitx5-mozc)
* Korean (using fcitx5-hangul)
* Rusian (using keyboard-ru)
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

## Preedit display

The keyboard shows preedit text by default, including when the input method
sends it to the application. Application-side preedit is left unchanged.
Set `ShowPreedit=False` in `conf/classicui.conf` under the Fcitx5 configuration
directory to hide preedit on the keyboard only. Candidates remain visible.

## Physical key hints

Mozc describes the physical keys its candidate window uses, such as the "Tab to
select" footer and the "press Escape to go back" note of its usage view. Those
descriptions are hidden on the keyboard by default, since the keyboard has no
such keys; the candidate index that follows the description is kept. Set
`ShowPhysicalKeyHints=True` in `conf/classicui.conf` under the Fcitx5
configuration directory to show them again. Preedit, candidates and the text of
other input methods are never changed. While the usage view is open, tapping its
description returns to the candidates.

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
protocol wire names are unchanged. Loading the module and running the UI
after this change have not yet been verified.

## Verified range

Existing runtime checks used Fcitx5 5.1.6 and 5.1.24 on a PC with Xvfb,
Weston 13 and a virtual mouse. They covered the built-in path with
`ENABLE_CUSTOM_LAYOUT=OFF`, the standard US and Anthy JSON path with the
option ON, and an explicitly selected US `us.ext.json` Custom layout.
They do not establish runtime success for all six language JSON layouts.
Russian, Korean, Pinyin and Chewing with their real input methods remain
unverified. The checks used X11 OFF and Wayland ON. RZ/G2L remains
unverified.

With Fcitx5 5.1.14 and Mozc 3.35.6354, both custom-layout builds were checked
on a PC with Xvfb, Weston 13 and a virtual mouse. Checks covered romaji input,
conversion, candidate clicks, commit, Backspace, symbols, Shift, cursor repeat,
IM switching and focus changes within an application. The five character-type
modes produced the expected text, and their selection display followed external
mode changes. Anthy regression checks matched the pre-change module in both
builds. Application restart and Mozc addon unload/reload remain unverified.
These runtime checks predate the Anthy-style layout revision below.

The mode tests used a temporary HOME and XDG directories, a private session
bus and a separate display. File tracing showed no access to the real HOME's
`.mozc`. Anthy's libanthydic used the passwd home instead of `$HOME` and read
the real HOME's `.anthy`; no writes were observed in the traced run. Anthy's
learning state was therefore not fully isolated.

The unit tests are only built when `ENABLE_CUSTOM_LAYOUT` and `BUILD_TESTING`
are both set, so the OFF configuration is build-verified and runtime-checked
rather than unit-tested. Real devices, real touch, real mouse input and
physical keys are not verified.

X11 support was only build-verified: with `ENABLE_X11=ON` the module compiled
and linked against the Fcitx5 5.1.6 / 5.1.24 public headers (this requires the
`FCITX_XCB_EWMH` definition, as the bundled classicui in Fcitx5 also uses).
X11 runtime behavior has not been tested. Other environments not listed above
are also unverified.

When running under Weston, launching fcitx5 with
`--ui virtualkeyboardui --disable classicui` avoids binding the input panel twice
(the built-in classicui and this module). That is a setting for the current
Weston test setup, not a product configuration asserted for all environments.

## Custom keyboard layouts (status)

`ENABLE_CUSTOM_LAYOUT` (default OFF) builds the JSON layout loader and installs
the layout data under `<PkgData>/virtualkeyboardui/`. With this option ON, the
standard language JSON path is connected for US (`us.json`), Russian (`ru.json`),
Korean (`ko.json`), Pinyin (`zh_CN.json`), Chewing (`zh_TW.json`) and Anthy
(`ja.json`). If a standard JSON cannot be obtained or parsed, or its selected
layer fails strict validation, that keyboard state uses its built-in arrays.
Custom layouts are a separate path, selected explicitly through
`layouts.conf`; see `src/keyboards/README.md` (`README.ja.md`) for the data
list, the example config and the current constraints. A `layouts.conf`
selection uses a Custom `.ext.json` file and does not select a standard
language JSON.

Mozc uses built-in keys in both builds, not either JSON path: `ja.json`
requires Anthy-specific state and key classes. Its four-row layout follows
Anthy, including the right-hand number pad and aligned cursor keys. `A#`
switches letters/symbols; `#S` switches the number pad to compact mode controls
(あ/ア/ｱ and half/full-width alphanumeric). The mode controls require all five
Mozc actions. `全角` switches between the previous Japanese mode and half-width
ASCII. Romaji/kana typing-method switching
is not supported. Like the Anthy keyboard, it has no Escape key; use Backspace
to cancel a conversion. The revised layout still requires hardware validation.

## Key repeat

Hold a key to repeat it after a 400 ms delay. This feature is disabled
by default. To enable deletion, cursor movement and text repetition,
add the following to `~/.config/fcitx5/conf/classicui.conf` and restart
Fcitx:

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
- Runtime checks used a virtual mouse with Weston 13 and Fcitx 5.1.6
  and 5.1.24. Real touch/mouse input, other clients and many IM-specific
  interactions remain unverified.
- With Shift latched, Backspace can still delete extra committed text;
  disabling repeat does not fix this existing issue. In weston-editor,
  the first Left-arrow press did not move the cursor in the tests; the
  cause is unresolved.

## Example Configuration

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
