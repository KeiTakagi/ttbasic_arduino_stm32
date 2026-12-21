// ============================================================================
// 豊四季Tiny BASIC ポータブル言語コア 標準コンフィグ・共通定義
// ファイル名: tinybasic_config.h
//
// 【設計方針】
//   1. MCU・OS完全非依存:
//      標準C/C++ヘッダ (<stdint.h>, <stddef.h>) のみに依存し、STM32固有ヘッダや
//      <Arduino.h> に一切依存しません。STM32F4/G4/H7, RP2040, ESP32, RISC-V,
//      AVR, あるいはPC(Windows/Linux/macOS)上でもそのままコンパイル可能です。
//   2. 省メモリ・スケーラブル構成:
//      すべてのメモリ領域サイズを #ifndef で保護しているため、移植先マイコンの
//      SRAM容量に応じてコンパイルオプション (-DSIZE_LIST=8192 等) で柔軟に調整できます。
//   3. 高速インライン文字処理:
//      ロケール処理や関数呼び出しを伴う標準 <ctype.h> や Arduino固有マクロ (isDigit等)
//      を使わず、符号なし減算1回による1～2クロックの高速インライン判定関数を提供します。
// ============================================================================

#ifndef TINYBASIC_CONFIG_H_
#define TINYBASIC_CONFIG_H_

#include <stddef.h>
#include <stdint.h>

// ----------------------------------------------------------------------------
// 1. コンパイラ最適化ヒントマクロ (GCC/Clang以外でも安全にフォールバック)
// ----------------------------------------------------------------------------
#if defined(__GNUC__) || defined(__clang__)
  #define TB_LIKELY(x)   __builtin_expect(!!(x), 1)
  #define TB_UNLIKELY(x) __builtin_expect(!!(x), 0)
  #define TB_ALWAYS_INLINE inline __attribute__((always_inline))
#else
  #define TB_LIKELY(x)   (x)
  #define TB_UNLIKELY(x) (x)
  #define TB_ALWAYS_INLINE inline
#endif

// ----------------------------------------------------------------------------
// 2. バージョン・エディション表記 (移植先プラットフォーム側で上書き可能)
// ----------------------------------------------------------------------------
#ifndef TB_STR_EDITION
  #define TB_STR_EDITION "PHOTON CORE"
#endif

#ifndef TB_STR_VERSION
  #define TB_STR_VERSION "V0.01"
#endif

// ----------------------------------------------------------------------------
// 3. TinyBasic 実行エンジン メモリ領域サイズ設定
// ----------------------------------------------------------------------------
#ifndef SIZE_LINE
  #define SIZE_LINE 256   // コマンドライン入力・文字列作業バッファサイズ (最大255文字 + NUL)
#endif

#ifndef SIZE_IBUF
  #define SIZE_IBUF 256   // 1行分の中間コード(P-CODE)変換バッファサイズ (最大255バイト)
#endif

#ifndef SIZE_LIST
  #define SIZE_LIST 4096  // BASICプログラム格納領域サイズ (バイト単位、標準4KB)
#endif

#ifndef SIZE_VAR
  #define SIZE_VAR 286    // 利用可能変数数 (A～Z: 26個 + A0～Z9: 260個 = 計286個)
#endif

#ifndef SIZE_ARRY
  #define SIZE_ARRY 100   // 配列領域の要素数 (@(0)～@(99) の 16bit整数×100要素)
#endif

#ifndef MAX_GSTK
  #define MAX_GSTK 10     // GOSUB 最大ネスト段数 (8バイト/段)
#endif

#ifndef MAX_LSTK
  #define MAX_LSTK 10     // FOR～NEXT 最大ネスト段数 (16バイト/段)
#endif

#ifndef SIZE_MEM
  #define SIZE_MEM 1024   // ユーザー自由利用ワークRAM領域 (PEEK/POKE/GETS等で利用、標準1KB)
#endif

#ifndef TB_FLASH_SAVE_NUM
  #define TB_FLASH_SAVE_NUM 6   // 内蔵不揮発メモリへの標準プログラム保存スロット数 (0 ～ N-1)
#endif

#ifndef TB_PATH_MAX_LEN
  #define TB_PATH_MAX_LEN 64    // ファイルシステム(SDカード等)の最大ファイルパス長
#endif

// ----------------------------------------------------------------------------
// 4. 仮想メモリ空間マップ定義 (0x0000 ～ 0xFFFF の統一16ビット番地体系)
//    BASICプログラム内の PEEK / POKE / BITMAP / GETS / BSAVE / BLOAD 等で共通利用
// ----------------------------------------------------------------------------
#define V_VRAM_TOP   0x0000  // テキストVRAM領域先頭 (画面文字バッファ)
#define V_VAR_TOP    0x1800  // 変数領域先頭 (286変数 × 2B = 572バイト: 0x1800～0x1A3B)
#define V_ARRAY_TOP  0x1AA0  // 配列領域先頭 (100要素 × 2B = 200バイト: 0x1AA0～0x1B67)
#define V_PRG_TOP    0x1BA0  // プログラム中間コード領域先頭 (4096バイト: 0x1BA0～0x2B9F)
#define V_MEM_TOP    0x2BA0  // ユーザー自由ワーク領域先頭 (1024バイト: 0x2BA0～0x2F9F)
#define V_FNT_TOP    0x2FA0  // キャラクタフォントROM領域先頭 (2048バイト: 0x2FA0～0x379F)
#define V_FNT_SIZE   2048    // キャラクタフォントROM領域サイズ (バイト)
#define V_GRAM_TOP   0x37A0  // グラフィックVRAM領域先頭
#define V_GRAM_SIZE  6048    // グラフィックVRAM最大マップサイズ (バイト)
#define V_PRG2_TOP   0x4F40  // 不揮発プログラム保存バンク参照領域先頭 (ROM/Flash)
#define V_PRG2_SIZE  4096    // 1バンクあたりのマップサイズ (バイト)

// 仮想メモリマップおよびバッファサイズ整合性のコンパイル時検証
static_assert(SIZE_LINE >= 16 && SIZE_IBUF >= 16, "SIZE_LINE / SIZE_IBUF too small");
static_assert(SIZE_VAR <= 512, "SIZE_VAR exceeds I_VAR/I_VAR_EXT encoding range");
static_assert((SIZE_VAR * 2) <= (V_ARRAY_TOP - V_VAR_TOP), "V_VAR region overlaps V_ARRAY");
static_assert((SIZE_ARRY * 2) <= (V_PRG_TOP - V_ARRAY_TOP), "V_ARRAY region overlaps V_PRG");
static_assert(SIZE_LIST <= (V_MEM_TOP - V_PRG_TOP), "V_PRG region overlaps V_MEM");
static_assert(SIZE_MEM <= (V_FNT_TOP - V_MEM_TOP), "V_MEM region overlaps V_FNT");
static_assert(V_FNT_SIZE <= (V_GRAM_TOP - V_FNT_TOP), "V_FNT region overlaps V_GRAM");
static_assert((V_GRAM_TOP + V_GRAM_SIZE) <= V_PRG2_TOP, "V_GRAM region overlaps V_PRG2");
static_assert((V_PRG2_TOP + V_PRG2_SIZE) <= 0x8000, "Virtual address map exceeds 15-bit BASIC range");

// ----------------------------------------------------------------------------
// 5. 論理入出力キャラクターデバイス番号 (PRINT / LIST / 文字出力先の抽象化)
// ----------------------------------------------------------------------------
#define CDEV_SCREEN  0  // メインコンソール画面 (スクリーンまたはシリアルターミナル)
#define CDEV_SERIAL  1  // 外部シリアル通信ポート (SPRINT等)
#define CDEV_GSCREEN 2  // グラフィック画面への文字描画 (GPRINT等)
#define CDEV_MEMORY  3  // 内部メモリバッファ tbuf への文字列展開 (ファイル名評価・PLAY・行取得)
#define CDEV_SDFILES 4  // ファイルシステムへのテキスト書き出し (SAVE "file" 等)

// コンソール切替モード (CONSOLE コマンド用)
#define CON_MODE_DEVICE 0  // デバイス直結スクリーン (NTSC / OLED / TFT 等)
#define CON_MODE_SERIAL 1  // シリアルターミナル

// ----------------------------------------------------------------------------
// 6. 標準論理定数・論理ピンモード・制御キーコード (ハードウェアマクロ非依存)
// ----------------------------------------------------------------------------
#define TB_CONST_LOW   0
#define TB_CONST_HIGH  1
#define TB_CONST_OFF   0
#define TB_CONST_ON    1
#define TB_CONST_LSB   0  // LSBFIRST 互換
#define TB_CONST_MSB   1  // MSBFIRST 互換

// GPIO論理ピンモード定数 (STM32duinoのINPUT～INPUT_ANALOG値と完全互換を維持しつつ標準化)
enum TbPinMode : uint8_t {
  TB_PM_INPUT          = 0,     // INPUT_FL (ハイインピーダンス入力)
  TB_PM_OUTPUT         = 1,     // OUTPUT   (プッシュプル出力)
  TB_PM_INPUT_PULLUP   = 2,     // INPUT_PU (プルアップ付き入力)
  TB_PM_INPUT_PULLDOWN = 3,     // INPUT_PD (プルダウン付き入力)
  TB_PM_OUTPUT_OD      = 4,     // OUTPUT_OD(オープンドレイン出力)
  TB_PM_INPUT_ANALOG   = 5,     // ANALOG   (アナログADC入力)
  TB_PM_PWM            = 0xFF,  // PWM      (PWMパルス出力モード)
};

// 論理ピン番号の範囲 (PA0=0 ～ PC15=34 の計35ピン、他マイコンでは論理ピン0～34へマップ)
#define TB_MAX_PIN_NO  34

// MMLサウンド初期設定値
#define TB_MML_TEMPO_DEFAULT 120  // 標準テンポ (BPM)
#define TB_MML_LEN_DEFAULT   4    // 標準音長 (4分音符)
#define TB_MML_OCT_DEFAULT   4    // 標準オクターブ (O4)
#define TB_MML_VOL_DEFAULT   15   // 標準音量 (最大15)

// コンソール制御キーコード (mcurses等の外部ライブラリに依存しない標準ASCII制御コード)
#define TB_KEY_CTRL_C  0x03  // [Ctrl+C] 実行中断 (Break)
#define TB_KEY_BS      0x08  // [BackSpace]
#define TB_KEY_ENTER   0x0D  // [Enter] (CR)
#define TB_KEY_ESC     0x1B  // [ESC] 実行中断 (Break)
#define TB_KEY_DEL     0x7F  // [Delete] (ターミナル種別によるBackSpace代替)

// ----------------------------------------------------------------------------
// 7. 高速・ポータブル文字判定・変換インライン関数群
// ----------------------------------------------------------------------------

// 半角数字 ('0'～'9') 判定: 符号なし減算1回で高速判定
static TB_ALWAYS_INLINE bool tb_isdigit(uint8_t c) {
  return (uint8_t)(c - '0') <= 9U;
}

// 半角英字 ('A'～'Z', 'a'～'z') 判定: 第5ビットORで大文字小文字を統合して1回で判定
static TB_ALWAYS_INLINE bool tb_isalpha(uint8_t c) {
  return (uint8_t)((c | 0x20U) - 'a') <= 25U;
}

// 16進数文字 ('0'～'9', 'A'～'F', 'a'～'f') 判定
static TB_ALWAYS_INLINE bool tb_isxdigit(uint8_t c) {
  return tb_isdigit(c) || ((uint8_t)((c | 0x20U) - 'a') <= 5U);
}

// 英小文字を大文字へ変換
static TB_ALWAYS_INLINE char tb_toupper(char c) {
  uint8_t uc = (uint8_t)c;
  return (char)(((uint8_t)(uc - 'a') <= 25U) ? (uc - 32U) : uc);
}

// 空白文字 (' ', '\t', '\n', '\v', '\f', '\r') 判定
static TB_ALWAYS_INLINE bool tb_isspace(uint8_t c) {
  return (c == ' ') || ((uint8_t)(c - 9U) <= 4U);
}

// 文字列リテラル内格納可能文字判定 (SJIS全角バイトを含む非NUL文字を許容)
static TB_ALWAYS_INLINE bool tb_isprint_byte(uint8_t c) {
  return c != 0U;
}

// 1桁の16進文字を数値 (0～15) に変換
static TB_ALWAYS_INLINE uint16_t tb_hex2val(uint8_t c) {
  if ((uint8_t)(c - '0') <= 9U) return (uint16_t)(c - '0');
  uint8_t lc = (uint8_t)(c | 0x20U);
  if ((uint8_t)(lc - 'a') <= 5U) return (uint16_t)(lc - 'a' + 10U);
  return 0U;
}

// Shift-JIS 全角文字の第1バイト (0x81～0x9F, 0xE0～0xFC) 判定
static TB_ALWAYS_INLINE bool tb_is_zenkaku(uint8_t c) {
  return ((uint8_t)(c - 0x81U) <= 0x1EU) || ((uint8_t)(c - 0xE0U) <= 0x1CU);
}

#endif  // TINYBASIC_CONFIG_H_
