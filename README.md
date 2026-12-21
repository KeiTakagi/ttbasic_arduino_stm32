## 豊四季タイニーBASIC for Arduino STM32 (STM32duino 公式コア対応版)

本バージョンは、従来の旧非公式コア（Roger Clark版 `Arduino_STM32` / libmaple系）から、ST公式コア [STM32duino (Arduino_Core_STM32)](https://github.com/stm32duino/Arduino_Core_STM32) に移植・改修し、さらに言語コアをポータブル高速エンジン（**PHOTON CORE**: `tinybasic.cpp` / HAL分離 `tb_platform_stm32.cpp`）へ刷新したものです。  
Arduino IDE 2.x / 1.8.x、および最新の ARM GCC ツールチェーン環境でそのままコンパイル・実行できます。  
（古い Arduino SAMD Boards や arm-none-eabi-gcc 4.8.3、Java(JRE)、旧 `Arduino_STM32` パッケージの配置は不要になりました）

![サンプル画像](./image/03.jpg)  ![サンプル画像](./image/10.jpg) ![サンプル画像](./image/11.jpg)  

本プログラムは、Tetsuya Suzuki 氏によるオリジナル版を、**たま吉**氏が STM32 向けに移植・機能拡張した「豊四季タイニーBASIC for Arduino STM32」をベースに、**Kei** が最新の Arduino IDE / STM32duino 公式コア環境でのコンパイル対応、Xbox Chatpad 対応（キーリピート機能・PS/2 切替対応含む）、および言語コア高速化（PHOTON CORE）の修正・機能拡張を行ったリリース版です。

* **ベース版（たま吉さん HP / GitHub）**  
  <https://github.com/Tamakichi/ttbasic_arduino_stm32>
* **オリジナル版配布サイト（Tetsuya Suzuki 氏）**  
  <https://github.com/vintagechips/ttbasic_arduino>  
  関連情報 [電脳伝説 Vintagechips - 豊四季タイニーBASIC確定版](https://vintagechips.wordpress.com/2015/12/06/%E8%B1%8A%E5%9B%9B%E5%AD%A3%E3%82%BF%E3%82%A4%E3%83%8B%E3%83%BCbasic%E7%A2%BA%E5%AE%9A%E7%89%88/)

#### 本リリースでの主な修正内容（Kei）

* **最新 Arduino IDE / STM32duino 公式コア対応**: 旧 Roger Clark 版 `Arduino_STM32`（libmaple）依存を撤去し、ST 公式コア（STM32duino 2.x / 3.x）および最新 ARM GCC でそのままコンパイル可能に改修。設定項目を `ttbasic/ttconfig.h`（`DISPLAY_DEVICE` / `KEYBOARD_DEVICE` 等）へ統合。
* **Xbox Chatpad 対応・PS/2 キーボード切替・接続なし選択**: Serial2（PA2/PA3）接続の Xbox Chatpad を標準キーボードとしてサポートし、長押しキーリピート機能（`CHATPAD_KEY_REPEAT`）、ローマ字カナ入力、無応答時の自動再初期化を実装。`KEYBOARD_DEVICE` で従来の PS/2 キーボード（PB4/PB5）や接続なしとの切り替えも可能。
* **コア刷新・省メモリ化・安全性強化（PHOTON CORE）**: 言語コア（`tinybasic.cpp`）とハードウェア抽象化層（`tb_platform.h` / `tb_platform_stm32.cpp`）の分離、変数領域拡張（286 変数）、2ページ交互追記型仮想 EEPROM による SRAM 1KB 解放、`workarea` デバイス別最小確保、Flash 実終端保護・容量自動検出、バイナリロード／`BITMAP` 境界検査、OLED `GPRINT`/`KANJI` バッチ転送、SD マウント維持、`INKEY()` 不具合修正、動的ピン保護、起動診断ログ、およびサンプル 26 本・ドキュメント（`.pdf`）の整備を実施（詳細は下部の「主な機能変更点」を参照）。

### 著作権について

**「豊四季 Tiny BASIC」**の著作権は開発者**のTetsuya Suzuki**氏にあります.  
プログラム利用については、オリジナル版の著作権者の配布条件に従うものとします.  
著作権者の同意なしに経済的な利益を得てはいけません.  
この条件のもとで、利用、複写、改編、再配布を認めます.  

### 関連ドキュメント

* 「豊四季タイニーBASIC for Arduino STM32」 仕様編（[docs/main.html](./docs/main.html)）  
  Web版: <https://tamakichi.github.io/ttbasic_arduino_stm32/main.html>  
* 「豊四季タイニーBASIC for Arduino STM32」 コマンドリファレンス（[docs/manual.html](./docs/manual.html)）  
  Web版: <https://tamakichi.github.io/ttbasic_arduino_stm32/manual.html>  
* 「豊四季タイニーBASIC for Arduino STM32」 コンパイル環境の構築（[docs/install.html](./docs/install.html)）  
  Web版: <https://tamakichi.github.io/ttbasic_arduino_stm32/install.html>  
* 「豊四季タイニーBASIC for Arduino STM32」 キーワード一覧（[docs/keyword.html](./docs/keyword.html)）  
  Web版: <https://tamakichi.github.io/ttbasic_arduino_stm32/keyword.html>  
* PDF形式ドキュメント
  * [manual.pdf](./manual.pdf)（リファレンスマニュアル）
  * [TinyBASIC早見表.pdf](./TinyBASIC早見表.pdf)（チートシート）
  * [keyword.pdf](./keyword.pdf)（キーワード一覧）
* [サンプル＆ベンチマーク集 (sample/README.md)](./sample/README.md)（全27本）
* [Xbox Chatpad ライブラリ説明書 (libraries/XboxChatpad/README.md)](./libraries/XboxChatpad/README.md)（キーリピート対応）

### システム構成

![システム構成図](./image/04.png)  
※ Windows 11にも対応

#### 構成組み合わせパターン

上記構成で表示機器は排他選択となります。次の構成にてシステムを組むことが出来ます。

![構成パターン](./image/04_1.png)  

##### 基本４構成の結線図

Blue Pillボードを利用した場合の上記①～④をベースとした結線図を示します。  
圧電スピーカーはオプションです。必要に応じて接続して下さい。  
RTC用バックアップ電池、SDカードモジュールも必要に応じて追加できます。  

###### ①ターミナルコンソール版

![ターミナルコンソール版](./image/04_2.png)  

###### ②NTSC版

![NTSC版](./image/04_3.png)  

###### ③OLED版

**(1)OLED I2Cインタフェース版**

![NTSC版](./image/04_4.png)  

**(2)OLED SPIインタフェース版**

![NTSC版](./image/04_5.png)  

④TFT(ILI9341 320x240ドット)版

![NTSC版](./image/04_6.png)  

##### SDカードモジュールオプション

![SDカード](./image/02_2.png)  
※5V・3.3V変換レギュレータが乗っている製品の場合、VCCは5Vを供給しないと動作しない場合があります。

> **【小容量SDカード（8MBや32MBなど）利用時の注意】**  
> 8MBや32MBといった小容量のSDカードを使う場合、**FAT12やFAT16でフォーマットしたものは認識できません。FAT32形式のみ認識できます。**  
> Windowsのコマンドプロンプト（DOSコマンド）で、E:ドライブのSDカードをFAT32でフォーマットする例は以下の通りです。
> ```bat
> format E: /FS:FAT32 /A:512
> ```
> ※ドライブレター（`E:`）は実際のSDカードのドライブに読み替えて実行してください。

##### RTC用バックアップ電池  オプション

![RTC用電池](./image/02_1.png)  

#### ピン利用構成  

![ピン割り付け](./image/05.png)  

#### ボート上のピン一覧

![ピン割り付け](./image/03_4.png)  

#### 利用可能市販パーツ

* キーボード入力（`ttbasic/ttconfig.h` の `KEYBOARD_DEVICE` で切替可能）  
  ◾**Xbox Chatpad**（`KEYBOARD_DEVICE 1`【デフォルト】：Serial2 `PA2=TX / PA3=RX`、3.3V / GND 接続、キーリピート機能対応。詳細は [libraries/XboxChatpad/README.md](./libraries/XboxChatpad/README.md) を参照）  
  ◾**PS/2キーボード**（`KEYBOARD_DEVICE 0`：PB4=CLK / PB5=DATA、日本語/US配列、ローマ字カナ入力対応）  
  ◾aitendo PS/2モジュール [ML-PS2-4P] <http://www.aitendo.com/product/11377>  
  ◾秋月電子 USBコネクタDIP化キット(Aメス) <http://akizukidenshi.com/catalog/g/gK-07429/>  

* NTSC用 RCAコネクタ  
  ◾aitendo TVOUTモジュールキット [K-TVOUT2R] <http://www.aitendo.com/product/11740>  
  ◾aitendo RCAモジュールキット [brebo.jam.rca] <http://www.aitendo.com/product/12125>  
  ◾秋月電子 RCAジャックDIP化キット(黄) <http://akizukidenshi.com/catalog/g/gK-06522/>  
  ※aitendo製品は付属抵抗を使うと若干出力電圧が上がりますが、許容範囲です。

* SDカードモジュール  
  amazon  
  ◾[EasyWordMall SDカードスロットソケットリーダーモジュールArduino用](https://www.amazon.co.jp/EasyWordMall-SD%E3%82%AB%E3%83%BC%E3%83%89%E3%82%B9%E3%83%AD%E3%83%83%E3%83%88%E3%82%BD%E3%82%B1%E3%83%83%E3%83%88%E3%83%AA%E3%83%BC%E3%83%80%E3%83%BC%E3%83%A2%E3%82%B8%E3%83%A5%E3%83%BC%E3%83%ABArduino%E7%94%A8/dp/B010PZZXNI/ref=cm_wl_huc_item)  
  ◾[Rasbee Micro SD/ TF カードモジュールシールド モジュール SPIインタフェース 1個](https://www.amazon.co.jp/Rasbee-Micro-%E3%82%AB%E3%83%BC%E3%83%89%E3%83%A2%E3%82%B8%E3%83%A5%E3%83%BC%E3%83%AB%E3%82%B7%E3%83%BC%E3%83%AB%E3%83%89-%E3%83%A2%E3%82%B8%E3%83%A5%E3%83%BC%E3%83%AB-SPI%E3%82%A4%E3%83%B3%E3%82%BF%E3%83%95%E3%82%A7%E3%83%BC%E3%82%B9/dp/B01KZBD6OA/ref=cm_wl_huc_item)  
  ◾[KKHMF マイクロSDストレージボード　TFカードシールドモジュール　SPIインタフェース Mega Due](https://www.amazon.co.jp/KKHMF-%E3%83%9E%E3%82%A4%E3%82%AF%E3%83%ADSD%E3%82%B9%E3%83%88%E3%83%AC%E3%83%BC%E3%82%B8%E3%83%9C%E3%83%BC%E3%83%89-TF%E3%82%AB%E3%83%BC%E3%83%89%E3%82%B7%E3%83%BC%E3%83%AB%E3%83%89%E3%83%A2%E3%82%B8%E3%83%A5%E3%83%BC%E3%83%AB-SPI%E3%82%A4%E3%83%B3%E3%82%BF%E3%83%95%E3%82%A7%E3%83%BC%E3%82%B9-Mega-Due/dp/B01G5AZ882/ref=cm_wl_huc_item)  
  ◾[ArduinoのためのマイクロSDカードモジュール](https://www.amazon.co.jp/GeeBot-Arduino%E3%81%AE%E3%81%9F%E3%82%81%E3%81%AE%E3%83%9E%E3%82%A4%E3%82%AF%E3%83%ADSD%E3%82%AB%E3%83%BC%E3%83%89%E3%83%A2%E3%82%B8%E3%83%A5%E3%83%BC%E3%83%AB/dp/B01GX126BU/ref=cm_wl_huc_item)  

![SDカード](./image/12.jpg)  

* OLEDディスプレイモジュール(128x64ドット)  
  SSD1306、SSD1309、SH1106の３つのコントローラに対応  
  I2C、SPIに対応、サイズは1.3インチ以上を推奨  
  Aliexpress  
  ◾[1PCS 1.3" OLED module white color SPI 128X64 1.3 inch OLED](https://www.aliexpress.com/item/1PCS-1-3-OLED-module-white-color-SPI-128X64-1-3-inch-OLED-LCD-LED-Display/32681602908.html?spm=a2g0s.9042311.0.0.vs8i3e)  
  ◾[1PCS 1.3" OLED module white color I2C128X64 1.3 inch OLED](https://www.aliexpress.com/item/1PCS-1-3-OLED-module-white-color-128X64-1-3-inch-OLED-LCD-LED-Display-Module/32683739839.html?spm=a2g0s.9042311.0.0.vs8i3e)  

![OLED](./image/13.jpg)  

* TFT(ILI9341)ディスプレイモジュール  
  320x240ドット SPI接続  
  amazon  
  ◾[HiLetgo 2.8 "TFT LCDディスプレイ タッチパネル SPIシリアル240 * 320 ILI9341 5V / 3.3V](https://www.amazon.co.jp/HiLetgo-LCD%E3%83%87%E3%82%A3%E3%82%B9%E3%83%97%E3%83%AC%E3%82%A4-%E3%82%BF%E3%83%83%E3%83%81%E3%83%91%E3%83%8D%E3%83%AB-SPI%E3%82%B7%E3%83%AA%E3%82%A2%E3%83%AB240-ILI9341/dp/B072N551V3/ref=cm_wl_huc_item)  
  ◾[ディスプレーモジュール，SODIAL(R)2.2" TFT LCDディスプレーモジュール基板](https://www.amazon.co.jp/%E3%83%87%E3%82%A3%E3%82%B9%E3%83%97%E3%83%AC%E3%83%BC%E3%83%A2%E3%82%B8%E3%83%A5%E3%83%BC%E3%83%AB%EF%BC%8CSODIAL-LCD%E3%83%87%E3%82%A3%E3%82%B9%E3%83%97%E3%83%AC%E3%83%BC%E3%83%A2%E3%82%B8%E3%83%A5%E3%83%BC%E3%83%AB%E5%9F%BA%E6%9D%BF-240x320-ILI9341-PIC%E3%81%AE%E3%81%9F%E3%82%81-%E8%B5%A4/dp/B01DXBI3I8/ref=cm_wl_huc_item)  

![TFT](./image/14.jpg)  

### 本パッケージ・必要パッケージのダウンロードとインストール・配置

#### 本パッケージのダウンロードと配置

下記のリンクより直接ダウンロードして解凍、またはgitコマンドを使ってダウンロードして下さい。  

* ダウンロードリンク  
  <https://github.com/KeiTakagi/ttbasic_arduino_stm32/archive/refs/heads/main.zip>  
  （リリース版は [Releases](https://github.com/KeiTakagi/ttbasic_arduino_stm32/releases) からもダウンロードできます）

* gitを使ったダウンロード(複製のダウンロード)  

   ```bat
   git clone https://github.com/KeiTakagi/ttbasic_arduino_stm32.git
   ```

  Windows 10へのgitの導入は、下記の手順を参考にして下さい。  
  * [git for Windowsのインストール手順](https://tamakichi.github.io/ttbasic_arduino_stm32/install_git.html)

ダウンロードした本パッケージのトップフォルダを 📁ttbasic_arduino_stm32\ とします。  
(解凍直後の *ttbasic_arduino_stm32-main* から変更して下さい)  
トップフォルダを任意の場所に配置して下さい。  

#### 本パッケージの構成

📁ttbasic_arduino_stm32\  ・・・・ 本パッケージのトップフォルダ  
　📁docs\  ・・・・・・・・・・・・ドキュメント類 (HTML版)  
　📁fontbin\  ・・・・・・・・・・・日本語フォント類  
　📁libraries\   ・・・・・・・・・・・ スケッチ用ライブラリ (`TTBAS_LIB`, `XboxChatpad` 等)  
　📁sample\   ・・・・・・・・・・・・サンプル＆ベンチマークプログラム集 (全27本)  
　📁ttbasic\  ・・・・・・・・・・・ スケッチ本体 (`ttbasic.ino`, `ttconfig.h`, `tinybasic.cpp`, `tb_platform_stm32.cpp` 等)  
　📄manual.pdf  ・・・・・・・・・・ リファレンスマニュアル (PDF版)  
　📄TinyBASIC早見表.pdf  ・・・・・・ チートシート (PDF版)  
　📄keyword.pdf  ・・・・・・・・・ キーワード一覧 (PDF版)  
　📄platform.local.txt  ・・・・・・・ コンパイルオプション定義例  
　📄README.md    ・・・・・・・・・ 本ドキュメント  

Arduino IDEでスケッチをコンパイルする場合は、  
Arduino IDEの環境設定の **スケッチブックの保存場所** に 📁ttbasic_arduino_stm32\ を
設定して下さい。  
これにより、既存の環境・ライブラリとの干渉を減らすことが出来ます。  

> **旧パッケージ構成からの変更点**:  
> STMicroelectronics公式コア（STM32duino）への移行に伴い、旧 Roger Clark版 `Arduino_STM32` パッケージ（`hardware\Arduino_STM32\`）、旧コンパイル済みバイナリ群（`bin\`）、Java(JRE) 実行環境、および `Arduino SAMD Boards` パッケージの導入は不要となりました。書き込みは Arduino IDE から直接コンパイル＆アップロード（ST-Link / STM32duino bootloader / HID Bootloader 2.2 等）してください。

### スケッチの書込み手順

スケッチをコンパイルして書き込む場合の手順です。  
スケッチは下記のフォルダのttbasic.inoが本体です。  
　📁ttbasic_arduino_stm32\
　　📁ttbasic\
　　　📄ttbasic.ino

#### 事前準備

1. STMicroelectronics公式 STM32 Core の導入  
   Arduino IDE の [基本設定] -> [追加のボードマネージャのURL] に以下を追加します。  
   `https://github.com/stm32duino/BoardManagerFiles/raw/main/package_stmicroelectronics_index.json`  
   ボードマネージャで **STM32 MCU based boards** を検索してインストールします。

2. ライブラリの配置 / スケッチブック保存場所  
   本リポジトリの `libraries\` フォルダに含まれるライブラリを使用します。  
   Arduino IDE の環境設定の **スケッチブックの保存場所** に本リポジトリのトップフォルダ（`📁ttbasic_arduino_stm32\`）を設定するか、`libraries\` 内の各フォルダをご自身の Arduino `libraries` フォルダに配置してください。

3. Arduino IDEのボード設定  
   Arduino の [ツール] メニューで以下の通り設定します（STM32duino 2.x / 3.x 対応）。  
   * **ボード**： Generic STM32F1 series  
   * **Board part number**： BluePill F103CB (128KB Flash) または BluePill F103C8 (※使用するSTM32チップの容量に合わせて選択)  
   * **U(S)ART support**： Enabled (generic 'Serial')  
   * **USB support (if available)**： CDC (generic 'Serial' supersede U(S)ART)  
   * **USB speed**： Low/Full Speed  
   * **Optimize**： Smallest (-Os) または Smallest (-Os) with LTO  
   * **C++ Runtime**： Newlib Nano (default)  
   * **Upload method**： STM32duino bootloader / STLink / HID Bootloader 2.2 等（お使いの書き込み環境に合わせて選択）  
   * **シリアルポート**： 各自の環境に合わせて選択  

   > **STM32duino 3.x でのコンパイル補足**:  
   > * `XboxChatpad` で使用する `Serial2` (PA2/PA3) は、STM32duino 3.x で `-DENABLE_HWSERIAL2` が未指定の場合でも `ps22tty.cpp` 側で自動生成されるため、追加設定なしでそのままコンパイル可能です。  
   > * 処理負荷が高い場面での Xbox Chatpad パケット取りこぼしをさらに抑えたい場合は、コンパイルオプションに `-DSERIAL_RX_BUFFER_SIZE=256` を指定して受信バッファを拡張できます。  
   > * 通常運用時に Flash 容量（約 2KB）を節約したい場合は、`ttbasic/ttconfig.h` の `#define ENABLE_BOOT_LOG 0` に設定してください。

#### システム構成別の修正 (`ttbasic/ttconfig.h`)

画面デバイスや周辺機器の設定は、すべて `ttbasic/ttconfig.h` に統合されました。  
従来の `USE_NTSC` / `USE_OLED` / `USE_TFT` の個別切り替えや、`platform.local.txt` をコア側フォルダへコピーする手順は不要になり、単一セレクタ **`DISPLAY_DEVICE`** で排他切り替えを行います。  
（現在のデフォルトは **TFTカラー液晶版: `DISPLAY_DEVICE 3`、ILI9341 SPI接続 320x240、SDカード無効** となっています）

```cpp
// 画面出力デバイスの選択 (0～3 の中から1つ選択)
//   0: シリアル専用版   （画面デバイスなし。PC等のシリアルモニタで操作）
//   1: NTSCビデオ出力   （コンポジットビデオ信号出力）
//   2: OLEDディスプレイ （SSD1306 / SH1106 / SSD1309 モジュール）
//   3: TFTカラー液晶    （ILI9341 SPI接続 320x240 モジュール）
#define DISPLAY_DEVICE 3

// 起動時コンソール画面の優先指定
//   0: 起動時からデバイススクリーン (CONSOLE 0)
//   1: 起動時からシリアルターミナル (CONSOLE 1)
#define USE_SCREEN_MODE 0

// 接続するキーボードの選択（DISPLAY_DEVICE != 0 の場合に使用）
//   0: PS/2 キーボード  （PB4=CLK, PB5=DATA、日本語/US配列、ローマ字カナ入力対応）
//   1: Xbox Chatpad     （Serial2: PA2=TX, PA3=RX、キーリピート対応）【デフォルト】
//   2: 接続なし         （外部キーボード未使用、PA2/PA3・PB4/PB5 を汎用ピンとして開放）
#define KEYBOARD_DEVICE 1
```

##### Xbox Chatpad 接続ピン情報（デフォルト: `KEYBOARD_DEVICE 1`）

![Xbox Chatpad 接続ピン情報](./docs/images/chatpad_wiring.png)

| Chatpad 基板側（上から順） | 配線色 | STM32F103 (BluePill) | 備考 |
| :---: | :---: | :---: | :--- |
| 1 | ブラック | **`3.3V`** | **注意：黒線が +3.3V（5V不可）** |
| 2 | オレンジ | **`PA2`** (`Serial2 TX`) | USART2 TX |
| 3 | グレー | **`PA3`** (`Serial2 RX`) | USART2 RX |
| 4 | グリーン | **`GND`** | **注意：緑線が GND (0V)** |

> **配線時の注意**: 配線の色に惑わされないよう注意してください（**ブラックが +3.3V、グリーンが GND** です）。  
> クローン品（例：TYX-517PCB1 Ver2.5）も代替品として使用できますが、電源投入から 2〜5 秒ほど使用できない時間があります。

##### Xbox Chatpad の写真・分解・配線回路例

分解・改造および使用は自己責任で行ってください。詳しい手順・動画・キー操作一覧は [libraries/XboxChatpad/README.md](./libraries/XboxChatpad/README.md) を参照してください。

| 動作イメージ（クリックで動画） | ケース | 前面 | 背面 |
| :---: | :---: | :---: | :---: |
| [![操作動画](./libraries/XboxChatpad/img/xboxchatpad001.jpg)](https://www.youtube.com/watch?v=LU9IOJWQZ0k&vl=ja) | ![ケース](./libraries/XboxChatpad/img/xboxchatpad002.jpg) | ![前面](./libraries/XboxChatpad/img/xboxchatpad003.jpg) | ![背面](./libraries/XboxChatpad/img/xboxchatpad004.jpg) |

| 分解 | 基板の取り出し | 不要配線除去・接続例 |
| :---: | :---: | :---: |
| ![分解](./libraries/XboxChatpad/img/xboxchatpad004a.jpg) | ![基板取り出し](./libraries/XboxChatpad/img/xboxchatpad005.jpg) | ![配線例](./libraries/XboxChatpad/img/xboxchatpad006.jpg) |

> **基板固定時の注意**: 写真のように取り外したネジとワッシャーで止める場合、キーボード中央のボタンを強く押すと基板が曲がり意図しないキー反応が発生することがあります。押しても曲がらないよう、背面に硬い板を当てるなど工夫してください。

##### ①ターミナルコンソール版（シリアル専用）

`ttbasic/ttconfig.h` で `DISPLAY_DEVICE` を `0` に変更して下さい（`USE_SCREEN_MODE` は自動的に `1` に補正されます）。

```cpp
#define DISPLAY_DEVICE 0
```

##### ②NTSCビデオ出力版

`ttbasic/ttconfig.h` で `DISPLAY_DEVICE` を `1` に変更し、必要に応じて `NTSC_SCMODE` を指定して下さい。

```cpp
#define DISPLAY_DEVICE 1
#define NTSC_SCMODE    1  // 1:横48x縦28, 2:横40x縦24, 3:横32x縦20
```

##### ③OLED版

`ttbasic/ttconfig.h` で `DISPLAY_DEVICE` を `2` に設定し、コントローラ種別・接続方式・画面の向きを指定して下さい。  
コントローラ種別（`OLED_DEV`）も `ttconfig.h` へ統合されたため、外部ファイルでの切り替えは不要です。

```cpp
#define DISPLAY_DEVICE 2
#define OLED_DEV    1  // 0: SH1106 (1.3インチ等), 1: SSD1306 / SSD1309 (0.96インチ等)
#define OLED_IFMODE 0  // 通信インターフェース (0: I2C, 1: SPI)
#define OLED_SCMODE 1  // 画面モード (1: 通常, 2: 拡大)
#define OLED_RTMODE 0  // 画面の向き (0～3: 90度回転ステップ)
```

##### ④TFT(ILI9341 320x240ドット)版

`ttbasic/ttconfig.h` で `DISPLAY_DEVICE` を `3` に変更し、必要に応じて `TFT_SCMODE` / `TFT_RTMODE` を変更して下さい。  
旧 Arduino STM32 (libmaple) 専用 `Adafruit_ILI9341_STM` の代わりに、STM32duino 公式コア対応ドライバ **`libraries/Adafruit_ILI9341_STM32`** を同梱しているため、外部ライブラリの追加インストールなしでビルドできます。

```cpp
#define DISPLAY_DEVICE 3
#define TFT_SCMODE 1  // スクリーンモード (1～6)
#define TFT_RTMODE 3  // 画面の向き (0～3)
```

> **TFT版での保存スロット数とボード選択**:  
> * TFT版はファームウェア本体が約 111KB となるため、**Flash 128KB のボード（例：`BluePill F103CB`）** を選択してください。  
> * プログラム保存スロット数は `DISPLAY_DEVICE = 3` 選択時に自動で **3個（`0`〜`2` / 114〜126KB）** に設定されます（シリアル/NTSC/OLED版は **6個: `0`〜`5`**）。

##### 周辺モジュール設定（SDカード・RTC・起動ログ）

```cpp
#define USE_SD_CARD     0                       // SDカード (0:無効, 1:有効 ※有効時は内蔵RTC自動有効化)
#define USE_INNERRTC    1                       // 内蔵RTC (0:無効, 1:有効)
#define RTC_CLOCK_SRC   LL_RCC_RTC_CLKSOURCE_LSE // RTCクロックソース (LSE / LSI / HSE_DIV128)
#define ENABLE_BOOT_LOG    0                    // 起動診断ログ (0:無効推奨, 1:有効)
#define ENABLE_SD_DIAG_LOG 0                    // SDカード診断ログ (0:無効推奨, 1:有効)
```

### 主な機能変更点（PHOTON CORE / STM32duino 公式コア対応版）

* **ポータブル高速言語コア（PHOTON CORE）への刷新**:  
  言語コア（`ttbasic/tinybasic.cpp`）とハードウェア抽象化層（`ttbasic/tb_platform.h` / `tb_platform_stm32.cpp`）を完全分離しました。Precedence Climbing による式評価、2-Way セットアソシアティブ行番号キャッシュ、1パス `memmove` 編集、O(1)ビットマップ空白判定等により大幅に高速化・堅牢化されています。
* **変数領域の拡張と仮想メモリマップ更新**:  
  利用可能変数を `A`〜`Z` (26個) ＋ `A0`〜`Z9` (260個) の **計286変数（572バイト）** へ拡張しました（旧版は `A0`〜`Z6` 実質208変数）。これに伴い `VAR` 先頭仮想アドレスが `$1800` へ変更されています。
* **Xbox Chatpad / PS/2 キーボード切替・接続なし選択とキーリピート・自動再初期化機能の搭載**:  
  `ttbasic/ttconfig.h` の `KEYBOARD_DEVICE` で **Xbox Chatpad（`1`: デフォルト、Serial2: PA2/PA3）**、**PS/2 キーボード（`0`: PB4/PB5、日本語/US配列・ローマ字カナ入力対応）**、**接続なし（`2`: 外部キーボード未使用）** を切り替えられます。Xbox Chatpad では短押し離鍵確定（チャタリング対策）を維持しつつ長押し時のみリピート出力する機能（`CHATPAD_KEY_REPEAT`、既定有効・開始500ms・間隔80ms）、ローマ字カナ入力（`人 + K`）、および未応答・3秒以上無応答時の初期化パケット（`kInitMessage`）自動再送を実装しました。あわせて `INKEY()` の二重読み取り不具合修正と、`NEW` / `RUN` 時の押下キー状態（`prevPressKey`）クリアによりキー入力の取りこぼし・誤入力を防ぎます。
* **省メモリ化・描画高速化・安全性強化（最適化・脆弱性対策）**:  
  * **仮想 EEPROM 刷新**: STM32duino `<EEPROM.h>` 依存（`eeprom_buffer[1024]`）を撤去し、Flash 末尾 2 ページ（126・127）を使った A/B 交互追記型ウェアレベリング仮想 EEPROM（RAM 0B、ユーザーキー `0..233`、システム設定 `65530..65535`）へ刷新し、静的 RAM を約 1KB 解放しました。また `saveProgram()` は実使用ページ数のみ保存する方式に変更しています。
  * **TFT ILI9341 ドライバ同梱・表示修正**: 旧 libmaple 専用 `Adafruit_ILI9341_STM` 依存を解消し、STM32duino 公式コア対応の軽量ドライバ `libraries/Adafruit_ILI9341_STM32` を追加（`RAMWR`/`RAMWRC` 連続書込み対応、`readPixel()` 8MHz 対応）。あわせて `tTFTScreen::refresh_line()` のバッファ上限判定を `TFTBUFSIZE / 2` から `TFTBUFSIZE`（320px）へ修正しました。
  * **保存スロット数の自動切替 (`tb_hal_flash_slot_num()`)**: `ttbasic/tb_platform_stm32.cpp` にて `USE_TFT == 1`（TFT ILI9341版）時は **3個（`0`〜`2`）**、シリアル/NTSC/OLED版は **6個（`0`〜`5`）** に自動切替します。`tinybasic.cpp` は HAL 経由で上限を参照し、コア非依存を維持します。
  * **Flash 実終端保護・容量自動検出・64KB誤判定回避**: `TFlash` でリンカスクリプト終端からファームウェア保護下限を動的算出し、`LL_GetFlashSize()` で実搭載 Flash 容量（64KB / 128KB）を自動検出します。さらに STM32F103C8 系の物理 128KB 個体でレジスタが 64KB を返す場合でも、ファームウェア終端が 64KB を超えて起動していればビルド時上限（`TFLASH_FALLBACK_END`）を採用します。
  * **RAM / Flash 削減**: `workarea` のデバイス別最小確保（`CONSOLE 1` 切替時のみ `serial_workarea` を動的確保・復帰時解放）、`ttbasic/build_opt.h` による `Adafruit_GFX` 未使用テキストフォント（約 2.2KB）のリンク除外、`ps22tty.cpp` のローマ字かな変換テーブル圧縮（`1,120B → 675B`）、`libBitmap` のスタック VLA 排除を行いました。
  * **描画・I/O 高速化**: OLED（SSD1306 / SH1106）での `GPRINT` / `KANJI` 一括バッチ転送（`setBatch()`）と未変更時 0B スキップ転送、等倍 `gputch()` の直接ビット合成、TFT 行バッチ転送、SD カードの `ensureMounted()` / `forceUnmount()` によるマウント維持、USB CDC 未接続時の不要ミラー出力抑止を導入しました。
  * **境界検査・堅牢性強化**: バイナリ / Flash ロード時の P-CODE 整合性検証（`sanitizeProgramBuffer()`）、`BITMAP` コマンド引数・カラーモード境界検査、マージロード時のアンダーフロー防止、`TPS2` キュー満杯判定および送信タイムアウト（200ms）を追加しました。また PS/2 構成（`KEYBOARD_DEVICE=0`）に残っていた重複コード残骸も修正済みです。
  * **ビルド目安**（STM32duino 3.1.0 / `KEYBOARD_DEVICE=1` Chatpad / `USE_SD_CARD=0`）:
    * OLED版（`DISPLAY_DEVICE=2` SSD1306 I2C）: Flash `103,724 / 131,072 B (79%)`・静的 RAM `13,768 / 20,480 B (67%)`
    * TFT版（`DISPLAY_DEVICE=3` ILI9341 SPI）: Flash `113,516 / 131,072 B (86%)`・静的 RAM `14,132 / 20,480 B (69%)`
* **周辺機器ピンの動的保護**:  
  サウンド出力（PB9）、選択中のキーボードピン（Xbox Chatpad 時は PA2/PA3、PS/2 時は PB4/PB5）、SDカード（SPI1: PA4〜PA7）の使用中ピンを `GPIO`/`OUT` 等からの誤操作に対して動的に保護します。
* **起動診断ログ (`ENABLE_BOOT_LOG`)**:  
  起動シーケンスと空きRAMを USB CDC および Serial1 (PA9/115200bps) へ出力する診断機能を追加しました（既定 `0`: 無効）。
* **SDカード初期化・エラー診断ログ (`ENABLE_SD_DIAG_LOG`)**:  
  `ttbasic/ttconfig.h` の `ENABLE_SD_DIAG_LOG` で ON/OFF を切り替えられます（既定 `0`: 無効・Flash節約のため完全除外）。`1` に設定すると、現在のコンソール（`devno = 0`）へ以下の詳細ログを出力します。

  | 出力タイミング / 項目 | ログ内容 | 見方・主な原因 |
  | :--- | :--- | :--- |
  | マウント成功時 | `[SD DIAG] MOUNT OK (18MHz / 9MHz fallback / 4.5MHz fallback)` | 実際に通信できた SPI1 クロックを表示 |
  | `MISO(PA6)` 電気状態 | `MISO(flt/pu)=0x00 / 0x01 / 0x11` | `0x00`=LOW張り付き（GNDショート等）、`0x01`=浮き（未接続・プルアップ不足）、`0x11`=HIGH正常 |
  | `STAGE=card.init` | `err=0xXX (<原因名>) data=0xXX` | `0x01`=`CMD0`（無応答/配線・電源・カード）、`0x02`=`CMD8`、`0x08`=`ACMD41`、`0x06`=`CMD58`、`0x09`=`BAD_CSD` 等 |
  | `STAGE=volume.init` | `err=0xXX cardType=SD1/SD2/SDHC/SDXC` | 未フォーマットまたは非対応形式（exFAT / NTFS / FAT12 は非対応、8MB・32MB等の小容量SDカードは FAT32 必須） |
  | `STAGE=openRoot` | `fatType=0xXX` | ルートディレクトリ読込失敗 |
  | `SW-SPI CMD0 R1=` | `0x01 / 0xFF / 0x00` | `0x01`=配線・カード正常（SPI1設定確認）、`0xFF`=無応答（`PA4`/`PA5`/`PA7` 配線・給電/`J1`・スロット・カード）、`0x00`=LOW張り付き（MISOショート・電圧降下・カード） |
* **一部コマンドの整理**:  
  旧版にあった `FCOPY` / `RENAME` は新コアでは廃止されています（全211キーワード）。
* **サンプル＆ベンチマーク集 (`sample/`) の拡充**:  
  動作チェック・エンジン速度ベンチマーク・数理デモ・TFT ILI9341 カラーデモ2種（マンデルブロー表示時間／カラー描画速度）・グラフィックゲーム・パズル・MML音楽・RTC時計・STAR TREK・マニュアル統合サンプルの **全27本（`01`〜`26` ＋ `99`）** をカテゴリー別に整理して収録しました（詳細は [sample/README.md](./sample/README.md) を参照）。

#### スケッチの書込み

Arduno IDEの「⇒」アイコンまたは、メニュー [スケッチ] > [マイコンボードに書き込む]にて  
スケッチを書き込みます。

#### 日本語フォントの利用

SDカードに配置した日本語フォントを利用するためのコマンドを搭載しています。  
専用コマンドにより、フォントデータの参照、全角文字列の描画を行うことが出来ます。  

##### 利用するための設定

ダウンロードしたパッケージに添付の下記のフォントデータ**SFONT.BIN**を  
SDカートのトップのディレクトリに配置して下さい。

📁ttbasic_arduino_stm32\  ・・・・ 本パッケージのトップフォルダ  
　📁fontbin\  ・・・・・・・・・・・日本語フォント類  
  　📄SFONT.BIN ・・・・・・・・・・  フォントデータ  
  　📄SFONTLCD.BIN ・・・・・・・・ フォントデータ(LCD用)

日本語（全角）コードはシフトJISコードを採用しています。  
日本語（全角）文字列の入力は、WindowsのTeraTerm等のターミナルコンソールにて入力して下さい。  
NTSC、OLED、TFT画面のテキストスクリーンエディタでの日本語表示には対応していません。  

### サンプルプログラム

#### ボード上のLEDの点滅

```BASIC
10 P=PC13
20 GPIO P,OUTPUT
30 OUT P,HIGH
40 FOR I=1 TO 10
50 OUT P,LOW
60 WAIT 300
70 OUT P,HIGH
80 WAIT 300
90 NEXT I
```

#### アナログ値表示

```BASIC
10 CLS
20 GPIO PB1,ANALOG
30 A=ANA(PB1)
40 LOCATE 5,5: ? A; "     "
50 GOTO 30
```

#### 配列の連続設定

```BASIC
10 @(1)=1,2,3,4,5,6,7,8
20 FOR I=1 TO 8
30 ? "@(";I;")=";@(I)
40 NEXT I
```

#### シフト演算

```BASIC
10 A=1
20 FOR I=0 TO 16
30 ? HEX$(A<<I,4)
40 NEXT I
```

#### ラベルの利用

```BASIC
100 GOSUB "SUB01"
110 GOSUB "SUB02"
120 N=0
130 "LOOP"
140 PRINT "N=";N
150 N=N+1:IF N<5 GOTO "LOOP"
160 END
170 "SUB01"
180 PRINT "SUB01"
190 RETURN
200 "SUB02"
210 PRINT "SUB02"
220 RETURN
```

#### 日本語フォント表示

```BASIC
1'12ﾄﾞｯﾄﾌｫﾝﾄﾋｮｳｼﾞ
10 GCLS
20 SETKANJI 12,1,0,0,GW-1
30 KANJI 0,0,"豊四季タイニーBASIC for Arduino STM32では、日本語表示が可能です。"
```

## 以降はオリジナルのドキュメントです

> **【注意事項】マルチステートメント区切り記号の違い（`;` と `:`）**  
> 以下のオリジナル版（Tetsuya Suzuki氏）のドキュメントでは、1行に複数の文を記述する際の区切り記号に **`;`（セミコロン）** を使用しています。  
> 一方、本リポジトリの **豊四季タイニーBASIC for Arduino STM32** では、マルチステートメントの区切り記号は **`:`（コロン）** です（`;` は `PRINT` 文の改行抑制・出力区切り専用）。  
> そのため、下記の例を本環境で実行する場合は、`;` を `:` に読み替えて入力してください。
>
> ```BASIC
> 10 FOR I=2 TO -2 STEP -1: GOSUB 100: NEXT I
> 20 STOP
> 100 REM Subroutine
> 110 PRINT ABS(I): RETURN
> ```

TOYOSHIKI Tiny BASIC for Arduino

The code tested in Arduino Uno R3.<br>
Use UART terminal, or temporarily use Arduino IDE serial monitor.

Operation example

&gt; list<br>
10 FOR I=2 TO -2 STEP -1; GOSUB 100; NEXT I<br>
20 STOP<br>
100 REM Subroutine<br>
110 PRINT ABS(I); RETURN

OK<br>
&gt;run<br>
2<br>
1<br>
0<br>
1<br>
2

OK<br>
&gt;

The grammar is the same as<br>
PALO ALTO TinyBASIC by Li-Chen Wang<br>
Except 3 point to show below.

(1)The contracted form of the description is invalid.

(2)Force abort key<br>
PALO ALTO TinyBASIC -> [Ctrl]+[C]<br>
TOYOSHIKI TinyBASIC -> [ESC]<br>
NOTE: Probably, there is no input means in serial monitor.

(3)Other some beyond my expectations.

(C)2012 Tetsuya Suzuki<br>
