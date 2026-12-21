# Arduino STM32 Xbox Chatpad ライブラリ

## これは何？

Xbox Chatpad を Arduino 化した STM32F103 等でキーボードとして使うためのライブラリです.  
Roger Clark 版 `Arduino_STM32` (libmaple) と STMicroelectronics 公式コア (`Arduino_Core_STM32` / STM32duino) の両方に対応し、タイマー非対応環境では `millis()` ポーリング方式へ自動切替します.  
Microsoft 製の Xbox Chatpad で動作しますが、Microsoft 製の Xbox Chatpad が入手しにくいため、比較的入手しやすいクローン(例えば、TYX-517PCB1 Ver2.5)が代替品として使用出来ます.  
Microsoft 製の Xbox Chatpad は、クローンより高速に起動します.

<span style="color:red;">※動画のように豊四季 Tiny BASIC で動作させるたためには、豊四季 Tiny BASIC の[改造](#改造)が必要です.本ライブラリを置き換えただけでは Tiny BASIC での動作はできません.ご注意ください.</span>

**写真をクリックすると動画再生します**

[![操作動画](./img/xboxchatpad001.jpg)](https://www.youtube.com/watch?v=LU9IOJWQZ0k&vl=ja)

本ライブラリは STM32F103CB を使用した Blue Pill、Black Pill で動作の確認をしています.
本ライブラリは次を参考に作成しています.

> - たま吉さん https://github.com/Tamakichi/ArduinoSTM32_PS2Keyboard
> - Cliff L. Biffle http://cliffle.com/project/chatpad

## 著作権/使用条件(License)

**このアーカイブに含まれるソースコード、テキスト及びデータ**の著作権は**Kei Takagi**が所有しています.  
Xbox Chatpad の改造や、本アプリケーションの使用は、使用者個人の責任のもとに行ってください.  
本アプリケーションを実行した結果について何らかの不具合が発生したとしても、作者は一切の責任を負いませんので、あらかじめご了承ください.  
著作権者の同意なしに金銭を伴う再配布を行う事を固く禁じます.  
この条件のもとで、利用、複写、改編、再配布を認めます.

**「豊四季 Tiny BASIC」**の著作権は開発者の**Tetsuya Suzuki**氏にあります.  
「豊四季 Tiny BASIC」を使用した場合のプログラム利用については、オリジナル版の著作権者の配布条件に従うものとします.  
著作権者の同意なしに経済的な利益を得てはいけません.  
この条件のもとで、利用、複写、改編、再配布を認めます.

## Xbox Chatpad の改造

### 1.ケース

![ケース](./img/xboxchatpad002.jpg)

### 2.前面

![前面](./img/xboxchatpad003.jpg)

### 3.背面

![背面](./img/xboxchatpad004.jpg)

### 4.分解します

![配線１](./img/xboxchatpad004a.jpg)

### 5.基盤を取り出します

![配線１](./img/xboxchatpad005.jpg)

### 6.不要な配線を取り除きます.必要な配線は以下の写真を参考にしてください.

写真では、取り外したネジとワッシャーで止めていますが、キーボードの中心のボタンを強く押すと、意図しないキー反応があります.  
キーボードを押しても曲がらないよう、硬い板を当てるなど工夫してください.
![配線２](./img/xboxchatpad006.jpg)

配線ですが、上から、

- ブラック : 3.3V へ接続
- オレンジ : STM32F103 の Serial2 である PA2 へ接続
- グレー : STM32F103 の Serial2 である PA3 へ接続
- グリーン : GND へ接続

になります. \***\*<span style="color:red;">（配線の色に惑わされないよう注意）</span>\*\***

![Xbox Chatpad ↔ STM32F103 接続ピン情報](../../docs/images/chatpad_wiring.png)

## 使い方

基本的な使い方のサンプルは、`examples/XboxChatpad_exsample/XboxChatpad_exsample.ino` に置いておきます.  
最初にサンプルで Xbox Chatpad の動作を確認してから豊四季 Tiny BASIC 等で使用してください.  
Xbox Chatpad クローンの場合、電源投入から 2 ～ 5 秒程使用出来ない時間があります.  
待ち時間 (`STARTWAIT`) やタイマー設定 (`TIMER`) などを調整したい場合は `XboxChatpad.h` を修正（またはコンパイル時マクロで上書き）してください.

### サンプルスケッチの使い方

#### 1. 基本動作確認 (`examples/XboxChatpad_exsample/XboxChatpad_exsample.ino`)

キー入力の取得や修飾キー・キーリピート・特殊キーの動作を確認するサンプルです.

1. Xbox Chatpad を `Serial2` (`PA2`=TX, `PA3`=RX) に接続してスケッチを書き込みます.
2. シリアルモニタを **115200 bps** で開きます（起動すると `XboxChatpad Test(v1.0):` が表示されます）.
3. Chatpad のキーを押す／離すと、状態フラグ（`[Break]`, `[Repeat]`, `[KEY]`, `[Shift]`, `[Ctrl]`, `[Alt]`, `[Win]`）と `ascii:<文字>` または `key_code=<コード>` が出力されます.
4. シリアルモニタから次の 1 文字コマンドを送信して動作確認ができます：
   - `i`: Xbox Chatpad を再初期化 (`kb.init()`)
   - `l` / `m`: LED 制御互換 API (`kb.ctrl_LED()`) の呼び出し（現在の実装ではダミースタブ）

#### 2. 受信パケットダンプ・再送間隔計測 (`examples/XboxChatpad_dump/XboxChatpad_dump.ino`)

キー長押し時に同一内容の状態パケット（`B4 C5 ...`）が再送される間隔（`dt`）を計測し、`CHATPAD_REPEAT_TIMEOUT` の設定値を決めるためのサンプルです.

1. Xbox Chatpad を `Serial2` (`PA2`=TX, `PA3`=RX) に接続してスケッチを書き込みます.
2. シリアルモニタを **115200 bps** で開きます（`XboxChatpad packet dump:` が表示されます）.
3. 任意のキーを数秒間押しっぱなしにし、出力される 8 バイトのパケットと `dt=`（前回の `B4` パケットからの経過 ms）、チェックサム判定 (`[OK]` / `[SUM NG]`) を確認します.
   - **押下中に同一内容のパケットが繰り返し表示される機種**: 再送ありのため、`CHATPAD_REPEAT_TIMEOUT` に最大 `dt` の 2～3 倍程度を設定できます.
   - **押下時と離鍵時にしか表示されない機種**: 再送なしのため、`CHATPAD_REPEAT_TIMEOUT` は `0`（無効）のまま使用してください.

### ビルド設定マクロ (`XboxChatpad.h`)

- `STARTWAIT` (既定 `500`): 電源投入後の待機時間 (ms)
- `JAPAN_KEY` (既定 `1`): `0` = 英語版、`1` = 日本語版
- `TIMER` (既定 `0`): `0` = `millis()` ポーリング監視（`TIM3` との PWM / `tone()` 競合を避けるため既定値）、`1` = タイマー割り込み監視（libmaple は `Timer3`、STM32duino 公式コアは `HardwareTimer` / 既定 `TIM3`）
- `TTBASIC086` (既定 `1`): `1` = 豊四季 TinyBASIC 0.86 以降、`0` = 0.85 以前
- `DEBUG` (既定 `0`): `1` = デバッグ用 LED (`LED_PIN`) トグル有効
- `CHATPAD_KEY_REPEAT` (既定 `1`): `1` = キーリピート有効、`0` = 無効 (従来動作)
- `CHATPAD_REPEAT_DELAY` (既定 `500`): リピート開始までの長押し時間 (ms)
- `CHATPAD_REPEAT_RATE` (既定 `80`): リピート間隔 (ms)
- `CHATPAD_REPEAT_TIMEOUT` (既定 `0` = 無効): 正常パケットがこの時間 (ms) 途絶えたらリピートを一時停止. チャットパッドが押下中に状態パケットを周期再送する機種でのみ、再送間隔より十分長い値を設定してください (`examples/XboxChatpad_dump` で計測できます)

### キーリピートの動作

- 短く押した場合は従来どおり、キーを離したとき (`k.BREAK == 1`) に 1 文字確定します (チャタリング対策).
- `CHATPAD_REPEAT_DELAY` 以上押し続けるとその時点で 1 文字、以後 `CHATPAD_REPEAT_RATE` ごとに同じ文字を返します. このイベントは `k.BREAK == 1` かつ `k.REPEAT == 1` です.
- リピートしたキーを離したときの離鍵イベントは返しません (二重入力防止).
- リピート対象は表示可能文字・Space・Backspace・Delete・矢印キーのみです. Enter・ESC・画面初期化 (人 + L) はリピートしません.
- 別のキーを押すと、リピート対象は後から押したキーに切り替わります.
- 受信データのチェックサム異常 (受信バッファ溢れ等の兆候) を検出すると、離鍵の取りこぼしによる暴走を防ぐためリピートを一時停止し、次の正常パケットで押下継続を確認できたら再開します.
- 処理が重い環境では、ビルドオプション `-DSERIAL_RX_BUFFER_SIZE=256` (STM32duino 公式コア) で受信バッファを拡張すると取りこぼしを減らせます.

> **STM32duino (公式コア) で `Serial2` を使う場合**: ボード設定によっては既定で `Serial2` が無効になっているため、必要に応じてビルドオプション `-DENABLE_HWSERIAL2` を指定するか、別名のインスタンス（例: `HardwareSerial ChatpadSerial(PA3, PA2);`）を作成して `kb.begin(ChatpadSerial);` のように渡してください.

<a name="改造"></a>

## たま吉さんの豊四季 Tiny BASIC で使用したい場合

**[豊四季 Tiny BASIC for Arduino STM32](https://github.com/Tamakichi/ttbasic_arduino_stm32)の手順に沿ってインストールしたあと、[差替ファイル](https://github.com/KeiTakagi/XboxChatpad/blob/master/ttbasic_difference/ps22tty.cpp)を差し替えてください.**

## キーボードに印刷されていないキー操作について

| **動作**                 | **操作**  |
| ------------------------ | --------- |
| 上移動                   | 緑 □ + →  |
| 下移動                   | 緑 □ + ←  |
| 実行中のプログラム停止 1 | 緑 □ + C  |
| 実行中のプログラム停止 2 | 人 + E    |
| 画面初期化               | 人 + L    |
| !                        | shift + 1 |
| "                        | shift + 2 |
| #                        | shift + 3 |
| \$                       | shift + 4 |
| %                        | shift + 5 |
| &                        | shift + 6 |
| '                        | shift + 7 |
| (                        | shift + 8 |
| )                        | shift + 9 |

<a name="日本語表記"></a>

## 日本語表記／英語表記の Xbox Chatpad の切替

既定では日本語表記版（`JAPAN_KEY 1`）に設定されており、「カナひら」「漢字」を押すとキーボードの印刷にない「.」「,」を表示します.  
英語表記の Xbox Chatpad を使用する場合は、`XboxChatpad.h` の `JAPAN_KEY` を `1` から `0` へ変更（またはビルドオプション `-DJAPAN_KEY=0` を指定）してください.

```cpp
// 日本語表記のチャットパット対応
// #define JAPAN_KEY 0 ←英語版
// #define JAPAN_KEY 1 ←日本語版(デフォルト)
#define JAPAN_KEY 0
```

## キーボードの定義を変えたい場合

キーボードの定義を変更したい場合は `XboxChatpad.h` の `AsciiTable[]` を変更してください.  
配列の順番は、`Normal, Shift, Green, Orange, People` になります.

## 豊四季 Tiny BASIC 以外で使いたい場合

Serial からの入力や、PS/2 キーボードライブラリと置き換えて使用する際は、Serialx.available()、Serialx.read()と置き換えることになるかと思います.  
使用例を参考に置き換えてください.
あわせて、[豊四季 TinyBasic Ver0.85 以前のバージョンで使用する場合](#TTBASIC086)も対応してください.

```cpp
使用例）

#include <XboxChatpad.h>

XboxChatpad kb;
inline uint8_t c_getch(void) {
  uint8_t c = 0;
  keyEvent k = kb.read();
  if ( k.code && k.code != KEY_ERROR) {
    if (k.BREAK) c = k.code; // キーを離した
  }
  return c;
}

#define c_kbhit() kb.available()


Serialx.available() ← c_kbhit()で置き換え
Serialx.read()      ← c_getch()で置き換え
```

<a name="TTBASIC086"></a>

## 豊四季 TinyBasic Ver0.85 以前のバージョンで使用する場合

デフォルトは豊四季 TinyBasic Ver0.86 以降の設定にしています。
XboxChatpad.h の下記のように『TTBASIC086 1』(豊四季 TinyBasic 0.86 以降)から『TTBASIC086 0』（豊四季 TinyBasic 0.85 以前）へ修正してください

```
// 豊四季TinyBasick個別バージョン対応
// #define TTBASIC086 0 ←豊四季TinyBasic 0.85以前
// #define TTBASIC086 1 ←豊四季TinyBasic 0.86以降 デフォルト
#define TTBASIC086 0
```

## 仕様・注意事項

- 同時押し・同時離し時は内部イベントキューにより最大4イベントを順次返却し、イベントの取りこぼしを防ぎます（豊四季 Tiny BASIC 用 `ps22tty.cpp` ではキーを離したタイミング `k.BREAK == 1` で文字入力を確定する仕様としています. キーリピートイベントも `k.BREAK == 1` で返るため、`ps22tty.cpp` は変更不要です）.
- キーリピートは `read()` の呼び出し時に `millis()` を基準に生成するため、`read()` を定期的に呼び出してください. 呼び出し間隔が空いても溜めて一括出力はしません.
- `ctrl_LED()` は互換性維持のためのスタブ実装（常に `0` を返却）であり、チャットパッド上のバックライト/インジケータLED制御は行いません.

## 更新履歴・修正内容

### 2026/12/19: 長押しキーリピート機能追加・パケットダンプサンプル追加
- **長押しキーリピート機能の実装**:
  - `keyEvent` 構造体の予約ビットを活用し `REPEAT` フラグを追加（`sizeof(keyEvent) == 2` バイト互換を維持）.
  - 短押し時は従来どおり離鍵時（`k.BREAK == 1`）に 1 文字確定し、長押し時は `CHATPAD_REPEAT_DELAY` 経過後に初回出力、以降 `CHATPAD_REPEAT_RATE` 間隔で `k.BREAK == 1` かつ `k.REPEAT == 1` を出力するようにしました（二重入力防止のため、リピート済みキーの離鍵イベントは抑止）.
  - チェックサム異常検出時のリピート一時停止保護、および `CHATPAD_REPEAT_TIMEOUT` による再送途絶時フェイルセーフを追加しました.
- **デフォルト設定の見直し**:
  - STM32 環境で `TIM3` が PWM (`PA6`) や `tone()` と競合するのを避けるため、`TIMER` の既定値を `0`（ポーリング方式）へ変更しました.
  - `JAPAN_KEY` の既定値を `1`（日本語表記版）へ変更しました.
- **サンプル追加**:
  - 受信パケットのダンプと再送間隔（`dt`）を計測できる [XboxChatpad_dump.ino](examples/XboxChatpad_dump/XboxChatpad_dump.ino) を追加しました.

### 2026/12/18: 脆弱性対策・高速化・最適化・STM32duino 公式コア対応
- **脆弱性・不具合・未定義動作（UB）の修正**:
  - 修飾キーのみ操作や変化なしパケット受信時に未初期化変数 `code` が参照されゴーストキーが発生する不具合を修正（`KEY_NONE` を返却）.
  - スキャンコードの境界検証を厳密化し、`0x19` や `0x91` 等の不正コードがマスク落ちにより有効キーへ誤変換される問題および `_last_key0` / `_last_key1` の汚染を解消.
  - `peek()` 同期ループの空回りバグ・受信不足時の `-1` 読み込みによるフレーム破壊を廃止し、ステートフル同期パーサ（`_buffer[8]` + `_buf_len`）とチェックサム不一致時の内蔵フレーム救出処理、1 回の `read()` あたり最大 64 バイト処理上限（連続ノイズによる長時間ブロック防止）を実装.
  - ヘッダ内の `static HardwareSerial *_serial` とグローバル `toggle` を撤去してクラスメンバおよび単一オーナー管理へ移行し、`end()` 時のタイマー先行停止と送信バッファ空き確認（`availableForWrite()`）による ISR 競合・Use-After-End・TX デッドロックを防止.
  - コンストラクタによる全メンバ初期化、`begin()` 後 `init()` 再初期化時の接続維持と RX ドレイン、`available()` の `INT_MAX` オーバーフロー防止、`ps22tty.cpp` の符号付き `char` 問題修正を実施.
- **高速化・省メモリ最適化**:
  - `peek()` 廃止による UART 仮想関数呼び出し半減、修飾キー列オフセット変換の `PROGMEM` 16 バイト LUT 化、`index * 5` のシフト加算化、ヘッダ定数事前畳み込みによるチェックサム検証の単一加算比較化、16-bit 一括ビット構築によるイベント生成の最適化を実施.
  - 同時押し・同時離し時の最大 4 イベントを取りこぼさない固定長イベントキュー（`_evt_queue[3]`）を実装.
- **マルチコア対応・サンプル改善**:
  - Roger Clark `Arduino_STM32` (libmaple) と STMicroelectronics 公式コア (`Arduino_Core_STM32` / STM32duino) の両方を自動判別し、タイマー非対応環境では `millis()` ポーリングへ自動フォールバックするよう対応（`library.properties` の `architectures=*` 化）.
  - `XboxChatpad_exsample.ino` の USB シリアル接続待ちにタイムアウトを追加し、コメント誤記を修正.

## 今後の予定について

- なし
