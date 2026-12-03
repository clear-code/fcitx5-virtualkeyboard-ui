# Keyboard layout data (JSON)

This directory holds the keyboard layout JSON files installed with the
virtual keyboard addon when `ENABLE_CUSTOM_LAYOUT=ON`. The files are
installed to `<PkgData>/virtualkeyboardui/` (`${FCITX_INSTALL_PKGDATADIR}/virtualkeyboardui`).

## Two separate paths

There are two different ways layout JSON is used, and they are separate
specifications.

- **Path A — language-specific keyboards.** `virtualkeyboardui-us.json`,
  `-ru.json`, `-ko.json`, `-zh_CN.json`, `-zh_TW.json`, `-ja.json`
  describe language keyboards (Pinyin, Chewing, Anthy and other
  language-specific key classes). With `ENABLE_CUSTOM_LAYOUT=ON`, the
  standard JSON path is connected for US (`us.json`), Russian (`ru.json`),
  Korean (`ko.json`), Pinyin (`zh_CN.json`), Chewing (`zh_TW.json`) and
  Anthy (`ja.json`). If a file cannot be obtained or parsed, or its selected
  layer fails strict validation, that keyboard state falls back to its
  built-in arrays. Runtime checks covered the built-in path with Custom OFF,
  standard US and Anthy JSON with Custom ON, and an explicitly selected US
  `.ext.json` with Custom ON. They used earlier candidate builds, Fcitx5
  5.1.6/5.1.24, PC, Xvfb, Weston 13 and a virtual mouse; they do not verify
  real-IM runtime success for all six language JSON files. The current
  candidate itself has not been built or runtime-loaded. Being loadable by
  the general loader does not guarantee correct language-specific behaviour.
- **Path B — custom keyboards.** `virtualkeyboardui-us.ext.json`,
  `-ru.ext.json`, `-ko.ext.json` are CustomKeyboard layouts. They
  are selected explicitly through `layouts.conf` (see below), independently
  of Path A, and use
  only general key classes plus `CustomModeSwitchKey`, validated by the
  Custom metadata checks. The `.ext.json` files are NOT usable through
  path A.

## Adopted and pending files

Adopted (installed): the 6 path A files and the 3 path B `.ext.json`
files listed above.

Pending (not copied, not installed): `virtualkeyboardui-zh_CN.ext.json`.
Its `numberOfStates` does not match its mode count, and it also uses
Pinyin-specific keys and `conditions` that the current Custom layout
specification does not accept (see "Layers and modes"). Fixing the state
count alone would not make it a valid Custom layout.

Data note: `virtualkeyboardui-ja.json` had one key written as
`"class": "ZenKakuHankakuKey"`; it is corrected to the class name the
loader actually recognises, `ZenkakuHankakuKey`. Beyond that, the keys
whose data disagreed with the built-in Anthy arrays were corrected to
the built-in values: the 、 key is named `comma` instead of `period`,
the two semicolon keys carry the full-width semicolon as their
`zenkakuMark` instead of the middle dot, the 10 NumberKey and MarkKey
marks that the Anthy keyboard shows as state-dependent marks are
rewritten as `AnthyMarkKey`, and the kana keys labelled 8/9/0 carry
the codes 17/18/19 the built-in JIS-kana array uses. The kana keys
needed no `scale` added: `AnthyKanaKey` applies its 0.8 width factor in
its constructor, and the loader multiplies that by any explicit scale.
The Anthy keyboard still does not load this file by itself, and the
generated keys have not been exercised on a real Anthy session; the
remaining questionable codes (the long-vowel key and the ho/he keys)
are left unchanged for a separate review.

`virtualkeyboardui-ru.ext.json` contains four MarkKey entries with an
empty `keyName` next to `code`/`withShift`. That is the keycode-first
MarkKey form described under "MarkKey forms", and the Custom validation
accepts it, so this file is loaded like the other two `.ext.json`
files. The four entries and their values are pinned by
`test/testkeyboarddata.cpp`, which also drives their key dispatch
headlessly. What is *not* verified is the behaviour on a real device
with a real input method.

## Using the custom layouts (path B)

`layouts.conf.example` is distributed as an example and is never read
automatically. To enable custom layouts, copy it to
`<PkgData>/virtualkeyboardui/layouts.conf` and rename the sections to
your real input method group names. `Name` must be an IM registered in
that group, and `Layout` is a file name relative to
`<PkgData>/virtualkeyboardui/` (or an absolute path).

- User priority is per file: a user `layouts.conf` replaces the system
  file entirely; sections are never merged.
- If the user file names a broken or missing JSON, there is no fallback
  to a lower-priority system JSON.
- `addon/virtualkeyboardui.conf` is the addon definition, not the file
  to edit for layouts.
- Old product configurations with `[US]`/`[RU]`/`[KR]` sections are not
  migrated automatically; check the group names, `Name` and `Layout`
  values there and move them by hand.

## Current Custom layout constraints

A Custom layout must pass the Custom validation in
`../virtualkeyboardlayout.cpp` before any key is generated:

- `Keyboard.numberOfLayers` matches the length of `layerOffset`, and
  every `ModeSwitchKey.mode[].layer` is a valid index into it.
- `ModeSwitchKey.numberOfStates` equals the length of `stateLabel` and
  the length of `mode`; mode labels are unique and every `next` names a
  declared label.
- Key objects use only the general classes listed under "Key classes",
  and a label string may only follow a key object.
- Property types are checked: `keyName`/`upperLabel`/`upperName` are
  strings, `withShift`/`useLabelAsKeyName` are booleans, `code` is an
  integer below 2^32, `width`/`scale` are positive numbers.
- A `CustomModeSwitchKey` is bound to the keyboard that owns it.

Conditions and language-specific key classes are not supported in
Custom layouts.

## Layout file format reference

Both paths read the same file format; they differ only in which key
classes they use and in how the file is selected. The description below
is what the current loader accepts.

### Top level

```
[
  { /* metadata: exactly one object, first element */ },
  [ /* row */ ], [ /* row */ ], ...
]
```

Metadata members whose name starts with `//` are comments and are
ignored. Unknown metadata members are reported and ignored.

### Metadata

- `Keyboard` (required)
  - `label`, `languageCode`: reserved for the language-specific
    keyboard instances (path A). A Custom keyboard does not use them
    for selection.
  - `numberOfLayers`: number of keyboard layers (text, mark, ...).
  - `layerOffset`: array of row indices (1 origin) where each layer
    starts. Its length must equal `numberOfLayers`.
- `ModeSwitchKey` (required)
  - `numberOfStates`: number of modes (2 for a text/mark keyboard).
  - `stateLabel`: array of one label per state.
  - `mode`: array of `{"label": …, "next": …, "layer": …}`. `layer`
    indexes `layerOffset`, `next` is the label of the next mode. This
    member is required for a Custom layout.
  - `updateInputPanel` (optional, boolean).
- `NormalKey` / `MarkKey` (optional)
  - `width`: default width for that class; a key's own `width`
    overrides it.
  - `useLabelAsKeyName` (optional, boolean, `NormalKey` only).

### Rows and keys

A key is an object, optionally followed by the string drawn on the
keycap: `{"class": …},"LABEL"` or `{"class": …}`. Keys are generated in
row order, left to right. The last element of a row starts a new visual
row.

Properties read by the loader:

- `class` (required): the key class.
- `width`, `scale`: keycap width and width scale.
- `code`: XKB keycode of the physical key.
- `keyName`, `upperName`: key name sent to the input method, and the
  name used with Shift.
- `upperLabel`: label shown for the shifted state.
- `useLabelAsKeyName`, `withShift` (booleans), `zenkakuMark`,
  `isNumberKey`: per-class values.

Unknown properties inside a key object are ignored. A class name that
differs from a known one only in case is reported as a typo; any other
unknown class is skipped with an error and the rest of the file still
loads.

### Key classes

General classes, usable in both paths and the only classes a Custom
layout may use: `NormalKey`, `DummyKey`, `EmptyKey`, `ShiftToggleKey`,
`LanguageSwitchKey`, `NumberKey`, `BackSpaceKey`, `SpaceKey`,
`EnterKey`, `MarkKey`, `UpKey`, `DownKey`, `LeftKey`, `RightKey`, and
`CustomModeSwitchKey` (Custom layouts only).

Language-specific classes are parsed by the general loader for path A
and are rejected by the Custom validation: `ModeSwitchKey` (the built-in
mode switch), `ChewingNumberKey`, `ChewingNumPadKey`, `ChewingEnterKey`,
`ChewingModeSwitchKey`, `ChewingSpaceKey`, `ChewingMarkToggleKey`,
`PinyinModeSwitchKey`, `PinyinSpaceKey`, `PinyinMarkToggleKey`,
`AnthyInputModeSwitchKey`, `AnthyTypingMethodSwitchKey`,
`AnthyModeSwitchKey`, `AnthyNumpadModeSwitchKey`, `ZenkakuHankakuKey`,
`AnthyKanaKey`, `AnthyKanaNumPadKey`, `AnthyMarkKey`.

### MarkKey forms

`MarkKey` inputs punctuation and other marks. Three forms are used:

| form | example | behaviour |
| --- | --- | --- |
| label only | `{"class": "MarkKey"},"."` | commits the label directly |
| key name + code | `{"class": "MarkKey", "keyName": "comma", "code": 61},","` | sends the key event to the input method first and commits the label only if the event was not handled |
| keycode-first | `{"class": "MarkKey", "keyName": "", "code": 61, "withShift": true},","` | same as above; the empty `keyName` means "no key name", the XKB `code` identifies the key |

`withShift: true` wraps the key event with a Shift press and release, as
if Shift were held for this key.

An empty `keyName` is valid only together with a non-zero `code`: with
no keycode there is nothing to send, so such an entry is rejected. A
`keyName` that is present must be a string without an embedded NUL.
`code` must be an integer below 2^32. A label-only `MarkKey` must not
carry `code` or `withShift`.

For key repeat, a `MarkKey` reports repeat capability when it has a
non-empty key name or a non-zero code, and `withShift` is false (the
default). A code is not required when a key name is present; explicitly
setting `withShift: false` is also allowed for event-sending forms.
Capability alone does not enable repeat: the resulting keysym must
belong to an enabled repeat group and pass the context gate. A
code-only definition with no classifiable keysym therefore does not
repeat. Label-only keys and keys with `withShift: true` do not report
repeat capability. See "Key repeat" in the
top-level README for settings and limitations.

### Layers and modes

A mode selects a layer through `ModeSwitchKey.mode[].layer`, and the
layer's rows are the rows from `layerOffset[layer]` up to the next
entry of `layerOffset`.

A mode entry may carry `conditions`, an object of names to integers,
which the general loader matches against keyboard-internal state. The
Custom path supplies no such state, so a mode entry with `conditions`
never selects its layer there: conditions are effectively unusable in a
Custom layout.

## Differences from the v1.0 specification text

The older "Custom Keyboard Layout Specification v1.0" document described
the same JSON format with a different scope. Where it disagrees with
this file, this file is current:

- It spells the MarkKey property `keyname`; the loader reads `keyName`.
  Most data files use `keyName`, but the bundled ko.json still spells
  five Text-layer MarkKeys `keyname`; those keys load as label-only
  keys and send no key name to the input method.
- It lists `AnthyTypingMethodSpaceKey` and `AnthyModeSwitch`; the
  implemented class names are `AnthyTypingMethodSwitchKey` and
  `AnthyModeSwitchKey`. It does not mention `EmptyKey`,
  `ChewingModeSwitchKey` or `PinyinEnterKey`.
- It calls `ModeSwitchKey.mode` optional; a Custom layout requires it.
- Its appendices configure custom layouts in `virtualkeyboardui.conf`
  and treat the language JSON files as a fallback when `Layout=` is
  missing. The current code reads
  `<PkgData>/virtualkeyboardui/layouts.conf` for custom layouts and
  does not use the language JSON files through that config; standard
  language JSON selection is the separate Path A described above.

## Implementation and tests

The loader, the Custom validation and the layout selection live in
`../virtualkeyboardlayout.cpp` and `../virtualkeyboardselection.cpp`.
`test/testkeyboarddata.cpp` checks the installed data files, the
validation rules above and the MarkKey dispatch headlessly; these tests
are not real-IM runtime checks. The other keyboard tests cover selection
and connection. Build options are
described in the repository README.
