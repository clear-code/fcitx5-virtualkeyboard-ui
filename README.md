# fcitx5-virutalkeyboard-ui

## What's this?

A virtual keyboard UI module for [Fcitx5](https://github.com/fcitx/fcitx5), based on ClassicUI bundled in Fcitx5.
The main target environment of this module is [Weston](https://gitlab.freedesktop.org/wayland/weston/).
On X11, it partially works but not yet perfect, need further work.

Currently following languages/layouts are supported:

* English (using keyboard-us)
* Japanese (using fcitx5-anthy)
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

This integration candidate branch (based on `master`, not yet merged into it)
has been runtime-tested with the built-in keyboard layouts at commit `dd20fcd`,
against Fcitx5 5.1.6 and 5.1.24, on a PC with Weston 13 driven by a virtual
mouse. Real devices and real touch input are not verified.

X11 support was only build-verified: with `ENABLE_X11=ON` the module compiles
and links against the Fcitx5 5.1.6 / 5.1.24 public headers (this requires the
`FCITX_XCB_EWMH` definition, as the bundled classicui in Fcitx5 also uses).
X11 runtime behavior has not been tested at all.

When running under Weston, launching fcitx5 with
`--ui virtualkeyboardui --disable classicui` avoids binding the input panel twice
(the built-in classicui and this module). That is a setting for the current
Weston test setup, not a product configuration asserted for all environments.

## Custom keyboard layouts (status)

`ENABLE_CUSTOM_LAYOUT` (default OFF) builds the JSON layout loader and installs
the layout data under `<PkgData>/virtualkeyboardui/`. With this option ON, the
US keyboard automatically uses the installed `virtualkeyboardui-us.json`; when
that entry is missing or unusable, the built-in US arrays are used instead.
Custom layouts remain a separate path, selected explicitly through
`layouts.conf`; see `src/keyboards/README.md` (`README.ja.md`) for the data
list, the example config and the current constraints. The other
language-specific JSON files (RU/KO/Pinyin/Chewing/Anthy) are not yet
connected to the language keyboards, and no layout JSON has been
runtime-verified.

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
