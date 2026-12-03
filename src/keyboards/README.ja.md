# キーボード配列データ（JSON）

このディレクトリには、`ENABLE_CUSTOM_LAYOUT=ON` の場合に仮想キーボード
アドオンとともに install される配列 JSON を置く。install 先は
`<PkgData>/virtualkeyboardui/`（`${FCITX_INSTALL_PKGDATADIR}/virtualkeyboardui`）。

## 2 つの経路は別仕様

配列 JSON の使われ方には 2 つの異なる経路があり、仕様は別物である。

- **経路 A — 言語別キーボード。** `virtualkeyboardui-us.json`、
  `-ru.json`、`-ko.json`、`-zh_CN.json`、`-zh_TW.json`、`-ja.json`
  は言語別キーボード（Pinyin・Chewing・Anthy などの言語固有キークラス）
  を記述する。`ENABLE_CUSTOM_LAYOUT=ON` のとき、US（`us.json`）、
  Russian（`ru.json`）、Korean（`ko.json`）、Pinyin（`zh_CN.json`）、
  Chewing（`zh_TW.json`）、Anthy（`ja.json`）の標準 JSON 経路が接続される。
  ファイルの取得・解析に失敗するか、選択 layer の厳密検証に失敗した場合、
  該当状態は組み込み配列へフォールバックする。実動確認済みなのは Custom
  OFF の組み込み経路、Custom ON の標準 US・Anthy JSON、および Custom ON で
  明示選択した US `.ext.json`。対象は以前の候補版、Fcitx5 5.1.6/5.1.24、
  PC・Xvfb・Weston 13・仮想マウスであり、6 言語すべての実 IM による実動成功を
  示すものではない。試験時は X11 OFF／Wayland ON。RU/KO/Pinyin/Chewing の
  実 IM、RZ/G2L 等の実機、実タッチ・実マウス・物理キーは未確認である。現在の
  候補自体は build・実ロードしていない。一般ローダで
  読めることは、言語別コードで正常に動作することの保証ではない。
- **経路 B — カスタムキーボード。** `virtualkeyboardui-us.ext.json`、
  `-ru.ext.json`、`-ko.ext.json` は CustomKeyboard 配列である。
  `layouts.conf`（下記）で明示的に選択され、汎用キークラスと
  `CustomModeSwitchKey` のみを使い、Custom 専用の metadata 検証を通る。
  `.ext.json` を経路 A で正常利用できるわけではない。

## 採用と保留

採用（install 対象）：上記の経路 A 6 件と経路 B `.ext.json` 3 件。

保留（コピーせず、install 対象にも含めない）：
`virtualkeyboardui-zh_CN.ext.json`。`numberOfStates` と mode 数の不一致に
加え、Pinyin 固有キーや `conditions` など、現行の Custom 配列仕様が
受け付けない要素を含む（「レイヤーとモード」参照）。状態数だけ 3 へ
変えても有効な Custom 配列にはならない。

データ注記：`virtualkeyboardui-ja.json` に `"class": "ZenKakuHankakuKey"`
という誤記が 1 件あったため、ローダが実際に認識するクラス名
`ZenkakuHankakuKey` へ訂正した。さらに、組み込み Anthy 配列とデータが
食い違っていたキーを組み込み側の値へ訂正した：、のキーの keyName を
`period` から `comma` へ、semicolon キー 2 件の `zenkakuMark` を中点から
全角セミコロンへ、Anthy が状態依存の記号として表示する NumberKey・
MarkKey 計 10 件を `AnthyMarkKey` へ、かな面ラベル 8/9/0 のキーの code を
組み込み JIS かな配列と同じ 17/18/19 へ変更している。かなキーに `scale`
の追加は不要だった：`AnthyKanaKey` はコンストラクタで 0.8 倍の幅を
適用しており、ローダは明示 scale をそれに乗算する。Anthy キーボードは
今もこのファイルを自動では読み込まない。生成キーを実際の Anthy 入力で
動かした確認は未実施。長音キーやほ/へ等の疑わしい code は変更せず
別レビューへ回している。

`virtualkeyboardui-ru.ext.json` には 4 個の MarkKey で `keyName` が空文字の
まま `code`/`withShift` を持つものがある。これは後述の「MarkKey の形」で
示す keycode-first の形であり、Custom 検証もこれを受け付けるため、この
ファイルは他の `.ext.json` と同様に読み込まれる。4 件とその値は
`test/testkeyboarddata.cpp` が固定し、キーディスパッチも headless で
確認している。確認できていないのは、実機で実 IM を使った場合の動作である。

## カスタム配列の利用方法（経路 B）

`layouts.conf.example` は設定例として配布するだけで、自動的に読まれる
ことはない。有効化するには `<PkgData>/virtualkeyboardui/layouts.conf`
へコピーし、節名を実際の入力メソッドグループ名へ変更する。`Name` は
そのグループに登録された IM 名、`Layout` は
`<PkgData>/virtualkeyboardui/` からの相対ファイル名（または絶対パス）
である。

- ユーザー優先はファイル単位。ユーザーの `layouts.conf` はシステム側の
  ファイルを丸ごと置き換え、節のマージは行われない。
- ユーザー設定が不正・存在しない JSON を指す場合、下位のシステム JSON
  へのフォールバックはない。
- `addon/virtualkeyboardui.conf` はアドオン定義であり、配列の編集先では
  ない。
- 旧製品の `[US]`/`[RU]`/`[KR]` 節は自動移行されない。旧設定のグループ名・
  `Name`・`Layout` を確認して手で移す。

## 現行 Custom の制約

Custom 配列は、キーを生成する前に `../virtualkeyboardlayout.cpp` の
Custom 検証を通る必要がある。

- `Keyboard.numberOfLayers` と `layerOffset` の要素数が一致し、
  `ModeSwitchKey.mode[].layer` はその有効な添字である。
- `ModeSwitchKey.numberOfStates` は `stateLabel` の要素数と `mode` の
  要素数の両方に一致し、mode の label は重複せず、`next` は宣言された
  label を指す。
- キーオブジェクトは後述の「キークラス」に挙げた汎用クラスのみを用い、
  ラベル文字列はキーオブジェクトの直後にのみ置ける。
- プロパティの型を検証する：`keyName`/`upperLabel`/`upperName` は
  文字列、`withShift`/`useLabelAsKeyName` は真偽値、`code` は 2^32 未満の
  整数、`width`/`scale` は正数。
- `CustomModeSwitchKey` は所有するキーボードへ結合されている。

conditions や言語固有キークラスは Custom 配列ではサポートしない。

## 配列ファイル形式のリファレンス

両経路とも同じファイル形式を読む。違いは使うキークラスと、ファイルの
選ばれ方だけである。以下は現行ローダが実際に受け付ける範囲の記述である。

### トップレベル

```
[
  { /* メタデータ：最初の要素、オブジェクト 1 個 */ },
  [ /* 行 */ ], [ /* 行 */ ], ...
]
```

`//` で始めるメタデータメンバはコメントであり無視される。未知の
メタデータメンバも報告したうえで無視される。

### メタデータ

- `Keyboard`（必須）
  - `label`, `languageCode`：言語別キーボードインスタンス用の予約項目
    （経路 A）。Custom キーボードの選択では使われない。
  - `numberOfLayers`：キーボードのレイヤー数（文字モード、記号モードなど）。
  - `layerOffset`：各レイヤーの行定義が始まる行オフセットの配列。値は
    1 始まり（0 はメタデータ）。要素数は `numberOfLayers` と一致する
    必要がある。
- `ModeSwitchKey`（必須）
  - `numberOfStates`：モード数。
  - `stateLabel`：状態ごとのラベルの文字列配列。
  - `mode`：`{"label": …, "next": …, "layer": …}` の配列。`layer` は
    `layerOffset` の添字、`next` はクリック後に切り替えるモードの label。
    Custom 配列ではこの項目が必須である。
  - `updateInputPanel`（オプション、真偽値）。
- `NormalKey` / `MarkKey`（オプション）
  - `width`：そのクラスの既定幅。キー自身の `width` で上書きできる。
  - `useLabelAsKeyName`（オプション、真偽値、`NormalKey` のみ）。

### 行とキー

キーはオブジェクト、そして必要に応じてキーキャップに描画される文字列を
直後に置く：`{"class": …},"LABEL"` または `{"class": …}`。キーは行単位で
左から右の順に生成され、行の最後の要素で表示上の行が切り替わる。

ローダが読むプロパティ：

- `class`（必須）：キークラス。
- `width`, `scale`：キー幅と幅の倍率。
- `code`：物理キーに対応する XKB keycode。
- `keyName`, `upperName`：入力メソッドへ送るキー名と、Shift 時に使うキー名。
- `upperLabel`：Shift 状態で見せるラベル。
- `useLabelAsKeyName`, `withShift`（真偽値）、`zenkakuMark`, `isNumberKey`：
  クラス固有の値。

キーオブジェクト内の未知のプロパティは無視される。既知のクラス名と
大文字小文字だけ異なる名前は誤記として報告される。それ以外の未知の
クラスはエラーを出してそのキーだけを飛ばし、ファイル全体としては
読み込みが続く。

### キークラス

汎用クラス（両経路で使え、Custom 配列が使えるのもこのクラスのみ）：
`NormalKey`, `DummyKey`, `EmptyKey`, `ShiftToggleKey`, `LanguageSwitchKey`,
`NumberKey`, `BackSpaceKey`, `SpaceKey`, `EnterKey`, `MarkKey`, `UpKey`,
`DownKey`, `LeftKey`, `RightKey`、および `CustomModeSwitchKey`
（Custom 配列のみ）。

言語固有クラスは一般ローダが経路 A で読むもので、Custom 検証では
拒否される：`ModeSwitchKey`（組み込みのモード切替キー）、
`ChewingNumberKey`, `ChewingNumPadKey`, `ChewingEnterKey`,
`ChewingModeSwitchKey`, `ChewingSpaceKey`, `ChewingMarkToggleKey`,
`PinyinModeSwitchKey`, `PinyinSpaceKey`, `PinyinMarkToggleKey`,
`AnthyInputModeSwitchKey`, `AnthyTypingMethodSwitchKey`,
`AnthyModeSwitchKey`, `AnthyNumpadModeSwitchKey`, `ZenkakuHankakuKey`,
`AnthyKanaKey`, `AnthyKanaNumPadKey`, `AnthyMarkKey`。

### MarkKey の形

`MarkKey` は句読点などを入力するキーで、使われる形は 3 つある。

| 形 | 例 | 挙動 |
| --- | --- | --- |
| ラベルのみ | `{"class": "MarkKey"},"."` | ラベルをそのまま commit する |
| キー名 + code | `{"class": "MarkKey", "keyName": "comma", "code": 61},","` | 先にキーイベントを入力メソッドへ送り、処理されなかったときだけラベルを commit する |
| keycode-first | `{"class": "MarkKey", "keyName": "", "code": 61, "withShift": true},","` | 上記と同じ。空の `keyName` は「キー名なし」を意味し、XKB の `code` がキーを特定する |

`withShift: true` は、そのキーに対して Shift を押したのと同じように、
キーイベントの前後へ Shift の press/release を添える。

空の `keyName` は 0 でない `code` と組み合わせたときだけ有効である。
keycode がなければ送るものがないため、そうでないものは拒否される。
`keyName` を書く場合は埋め込み NUL を含まない文字列でなければならない。
`code` は 2^32 未満の整数。ラベルのみの MarkKey に `code` や
`withShift` を添えてはならない。

長押しによる反復（key repeat）では、空でないキー名または非 0 の
code を持ち、`withShift` が false（既定値）の `MarkKey` が反復能力を
持つ。キー名があれば code は必須ではなく、イベントを送る形では
`withShift: false` の明示指定も可能である。ただし能力だけでは反復は
有効にならず、生成された keysym が設定で有効な反復グループに属し、
コンテキスト条件も通る必要がある。したがって、分類可能な keysym を
持たない code のみの定義は反復しない。ラベルのみのキーと
`withShift: true` のキーは反復能力を持たない。
設定と制限は、トップレベルの README の「Key repeat」節を参照。

### レイヤーとモード

モードは `ModeSwitchKey.mode[].layer` でレイヤーを選び、そのレイヤーの
行は `layerOffset[layer]` から次の `layerOffset` 要素までの行である。

mode の要素には `conditions`（名前から整数へのオブジェクト）を添えられ、
一般ローダはそれをキーボード内部の状態と照合する。Custom の経路ではその
状態を渡さないため、`conditions` を持つ mode 要素はレイヤーを選ばない。
つまり Custom 配列では conditions は実質使えない。

## v1.0 仕様本文との差分

古い「カスタムキーボードレイアウト仕様 v1.0」は同じ JSON 形式を、別の
対象範囲で記述していた。本文と食い違う場合、本文が現在のものである。

- MarkKey のプロパティを `keyname` と書いている。ローダが読むのは
  `keyName` である。データファイルの多くは `keyName` を使うが、同梱の
  ko.json では Text 層の MarkKey 5 件がいまも `keyname` と書いてある。
  これらのキーは label-only（キー名を入力メソッドへ送らない）として
  読み込まれる。
- `AnthyTypingMethodSpaceKey` と `AnthyModeSwitch` を挙げているが、
  実装されているクラス名は `AnthyTypingMethodSwitchKey` と
  `AnthyModeSwitchKey` である。また `EmptyKey`, `ChewingModeSwitchKey`,
  `PinyinEnterKey` に触れていない。
- `ModeSwitchKey.mode` をオプションとしているが、Custom 配列では必須である。
- 付録はカスタム配列を `virtualkeyboardui.conf` で設定し、`Layout=` が
  ないときのフォールバックとして言語別 JSON を扱う。現行コードは
  `<PkgData>/virtualkeyboardui/layouts.conf` をカスタム配列用に読み、
  この設定経由で言語別 JSON は使わない。標準言語 JSON の選択は、上記の
  経路 A を参照。

## 実装とテスト

ローダ・Custom 検証・配列選択の実装は `../virtualkeyboardlayout.cpp` と
`../virtualkeyboardselection.cpp`。install するデータファイル、上記の検証
規則、MarkKey のディスパッチ（headless）は `test/testkeyboarddata.cpp` が
確認するが、これらは実 IM による実動試験ではない。選択と接続は他の
キーボードテストがカバーする。ビルドオプションは
リポジトリトップの README を参照。
