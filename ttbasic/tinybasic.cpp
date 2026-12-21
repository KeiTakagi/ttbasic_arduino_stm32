// ============================================================================
// 豊四季Tiny BASIC ポータブル言語コア (P-CODE トークナイザ & 高速実行エンジン)
// ファイル名: tinybasic.cpp
//
// 原著作:
//   TOYOSHIKI Tiny BASIC for Arduino (C)2012 Tetsuya Suzuki (GNU GPL)
//   2017/03/22 - 2025/01/25 Modified by Tamakichi for Arduino STM32
//   2026/10/31 - 2026/11/02 P-CODE省メモリ・高速化・脆弱性改修・HAL標準化分離
//
// 【アーキテクチャと移植性】
//   本ファイルは STM32F103 固有のレジスタや <Arduino.h> に一切依存しない、
//   純粋な標準C/C++ (<string.h>, <stdint.h>, <stddef.h>, <time.h>) のみで記述された
//   TinyBasic 言語コアです。
//   すべてのハードウェア操作（画面・キーボード・GPIO・ADC・PWM・I2C・シリアル・
//   サウンド・RTC・Flash/EEPROM・SDカード）は `tb_platform.h` の `tb_hal_*` 関数群へ
//   分離されているため、本ファイルを一切変更せずに STM32F4/G4/H7, ESP32, RP2040,
//   RISC-V, AVR, PC(Windows/Linux/macOS) 等のあらゆる環境へそのまま移植できます。
//
// 【主な高速化・省実行メモリ最適化】
//   1. 優先順位上昇法 (Precedence Climbing) + レジスタ直結評価器 (fast_atom / eval_rhs):
//      旧RPNスタック配列(48B/呼出)を撤去し、変数・定数・配列 `@(定数)` / `@(変数)` を
//      関数呼び出しなしで即座に評価。26バイト優先度表で2項演算を1パス結合します。
//   2. O(1) ビットマップ空白判定 (constexpr ICodeBitSet):
//      LIST出力時のトークン前後空白判定テーブル(旧219B + 線形探索)を、コンパイル時生成の
//      32バイト×3ビットマップ(計96B)に圧縮し、3命令のビットテストでO(1)判定します。
//   3. 2-Way セットアソシアティブ行番号キャッシュ (32B RAM):
//      GOTO / GOSUB 等の行探索をポインタのみの軽量ハッシュキャッシュと前方探索で高速化。
//   4. 1パス memmove による高速プログラム編集 (inslist / idelete):
//      行の上書き・挿入を差分計算による1回の memmove で完結させ、範囲削除 (DELETE) も
//      32767番地指定時のオーバーフローを防止しつつ1回の領域シフトで高速削除します。
//   5. インライン行連続実行と軽量ブレーク監視:
//      iexe() 内で次行へ直接フォールスルー遷移し、Ctrl+C/ESC ポーリングを32文周期に
//      間引くことでループ実行時のI/Oオーバーヘッドを約97%削減しています。
// ============================================================================

#include <string.h>
#include "tinybasic.h"
#include "tb_platform.h"
#if defined(__has_include)
  #if __has_include("boot_log.h")
    #include "boot_log.h"
  #endif
#endif
#ifndef BOOT_STAGE
  #define BOOT_STAGE(stage, msg) do {} while(0)
#endif

// ============================================================================
// セクション1: エラーメッセージ定義とコア実行メモリ領域
// ============================================================================

// 現在発生しているエラーコード (ERR_OK = 0 で正常)
uint8_t err = ERR_OK;

// TTBAS_LIB が存在しない環境へ単体移植した場合の標準エラーメッセージテーブル
#ifndef TB_HAS_EXT_ERROR_H
const char* const errmsg[] = {
    "OK",
    "Devision by zero",
    "Overflow",
    "Subscript out of range",
    "Icode buffer full",
    "List full",
    "GOSUB too many nested",
    "RETURN stack underflow",
    "FOR too many nested",
    "NEXT without FOR",
    "NEXT without counter",
    "NEXT mismatch FOR",
    "FOR without variable",
    "FOR without TO",
    "LET without variable",
    "IF without condition",
    "Undefined line number or label",
    "\'(\' or \')\' expected",
    "\'=\' expected",
    "Cannot use system command",
    "Illegal value",
    "Out of range value",
    "Program not found",
    "Syntax error",
    "Internal error",
    "Break",
    "Line too long",
    "EEPROM out size",
    "EEPROM bad address",
    "EEPROM bad FLASH",
    "EEPROM not INIT",
    "EEPROM not vaid page",
    "File write error",
    "File read error",
    "Cannot use GPIO function",
    "Too long path",
    "File open error",
    "SD I/O error",
    "Bad file name",
    "Not supported",
    "Illegal MML",
    "Bad address",
};
#endif

// --- TinyBasic 実行エンジン専用 RAM バッファ群 (Cortex-M3 32bit高速アクセス用4B整列) ---
alignas(4) static char lbuf[SIZE_LINE];             // コマンドラインテキスト入力バッファ
alignas(4) static char tbuf[SIZE_LINE];             // メモリデバイス(CDEV_MEMORY)文字列展開バッファ
static int16_t tbuf_pos = 0;                        // tbuf の現在書き込み位置
alignas(4) static uint8_t ibuf[SIZE_IBUF];          // 1行分の中間コード(P-CODE)変換バッファ
alignas(4) static int16_t var[SIZE_VAR];            // 変数領域 (A～Z: 0..25, A0～Z9: 26..285)
alignas(4) static int16_t arr[SIZE_ARRY];           // 配列領域 (@(0)～@(SIZE_ARRY-1))
alignas(4) static uint8_t listbuf[SIZE_LIST];       // BASICプログラム中間コード格納領域
alignas(4) static uint8_t mem[SIZE_MEM];            // ユーザー自由利用ワークRAM領域 (MEM)

// 空プログラム LRUN 時の安全終端ダミートークン
static uint8_t kEolDummy = 0;

// GOSUB リターンスタックフレーム (8バイト/段)
struct GosubStack {
  uint8_t* clp;  // 呼び出し元の行先頭ポインタ
  uint8_t* cip;  // 呼び出し元の次の中間コードポインタ
};

// FOR～NEXT ループ制御スタックフレーム (16バイト/段: ループ本体先頭へ直結)
struct ForStack {
  uint8_t* clp;    // ループ本体先頭の行ポインタ
  uint8_t* cip;    // ループ本体先頭の中間コードポインタ
  int16_t vto;     // ループ終了値 (TO)
  int16_t vstep;   // ループ増分値 (STEP)
  uint16_t index;  // ループカウンタ変数番号 (0..SIZE_VAR-1)
};

static uint8_t* clp = NULL;              // 現在実行中の行先頭ポインタ (Current Line Pointer)
static uint8_t* cip = NULL;              // 現在実行中の中間コードポインタ (Current I-code Pointer)
static uint8_t* list_end = NULL;         // listbuf 終端 (0x00) キャッシュ (NULL時は再計算)
static GosubStack gstk[MAX_GSTK];        // GOSUB ネストスタック
static uint8_t gstki = 0;                // GOSUB スタックポインタ
static ForStack lstk[MAX_LSTK];          // FOR～NEXT ネストスタック
static uint8_t lstki = 0;                // FOR～NEXT スタックポインタ

// 式評価再帰深度ガード (深ネスト括弧・再帰関数によるスタック破壊防止)
static constexpr uint8_t MAX_EXPR_DEPTH = 24U;
static uint8_t expr_depth = 0;

// キー入力・タイマー・フラッシュバンク状態
static uint8_t prevPressKey = 0;         // isBreak() が先読みした通常キーの保持用 (INKEY連携)
static uint32_t tick_offset = 0;         // CLT コマンド実行時点のミリ秒オフセット
static uint16_t BankNo = 0;              // PRG2 仮想アドレスが参照する保存バンク番号

// --- MML (PLAY / TEMPO コマンド) 演奏状態と音階周波数テーブル ---
static uint16_t global_tempo = TB_MML_TEMPO_DEFAULT;  // 共通テンポ (BPM: 32～500)
static uint16_t global_len   = TB_MML_LEN_DEFAULT;    // 省略時音長 (1, 2, 4, 8, 16, 32, 64)
static uint8_t  global_dot   = 0;                     // 省略時付点フラグ (L4. 等で設定)
static uint8_t  global_oct   = TB_MML_OCT_DEFAULT;    // 共通オクターブ (1～8)
static uint8_t  global_vol   = TB_MML_VOL_DEFAULT;    // 共通ボリューム (0～15)

// オクターブ8基準の12平均律周波数テーブル (Hz)
// 任意のオクターブ oct (1..8) の周波数は `mml_scale[note] >> (8 - oct)` のシフトのみで高速算出
static const uint16_t mml_scale[12] = {
    4186,  // 0: C
    4435,  // 1: C#
    4699,  // 2: D
    4978,  // 3: D#
    5274,  // 4: E
    5588,  // 5: F
    5920,  // 6: F#
    6272,  // 7: G
    6643,  // 8: G#
    7040,  // 9: A
    7459,  // 10: A#
    7902,  // 11: B
};

#define MML_C_BASE 0
#define MML_B_BASE 11

// 英字 'A'～'G' から mml_scale インデックスへの変換表
static const uint8_t mml_scaleBase[7] = {
    9,   // 'A' -> A
    11,  // 'B' -> B
    0,   // 'C' -> C
    2,   // 'D' -> D
    4,   // 'E' -> E
    5,   // 'F' -> F
    7,   // 'G' -> G
};

// 前方宣言 (相互参照されるコア内部関数)
static int16_t iexp(void);
static void iprint(uint8_t devno = CDEV_SCREEN, uint8_t nonewln = 0);
static void error(uint8_t flgCmd = 0);
static uint8_t* iexe(void);

// ============================================================================
// セクション2: P-CODE (中間コード) 定義とコンパイル時生成テーブル
// ============================================================================

// BASIC予約語・演算子文字列テーブル (enum ICode の順序と1対1で厳密対応)
static constexpr const char* kwtbl[] = {
    // 制御命令 (10)
    "GOTO", "GOSUB", "RETURN", "FOR", "TO", "STEP", "NEXT", "IF", "END", "ELSE",
    // 演算子・記号 (31: インデックス 10～40)
    ",", ";", ":", "\'", "-", "+", "*", "/", "%", "(", ")", "$", "`", "<<", ">>", "|", "&",
    ">=", "#", ">", "=", "<=", "!=", "<>", "<", "AND", "OR", "!", "~", "^", "@",
    // 時間待ち・時間計測コマンド (2)
    "CLT", "WAIT",
    // 記憶領域操作コマンド (1)
    "POKE",
    // キャラクタ表示コマンド (9)
    "PRINT", "?", "INPUT", "CLS", "COLOR", "ATTR", "LOCATE", "REDRAW", "CSCROLL",
    // 文字列関数 (5)
    "CHR$", "BIN$", "HEX$", "DMP$", "STR$",
    // 文字列入力関数 (1)
    "GETS",
    // 数値関数 (24)
    "ABS", "MAP", "ASC", "FREE", "RND", "INKEY", "LEN", "BYTE",
    "TICK", "PEEK", "VPEEK", "GPEEK", "GINP", "RGB",
    "I2CW", "I2CR", "IN", "ANA", "SHIFTIN", "I2CCLK",
    "SREADY", "SREAD", "EEPREAD", "STRCMP",
    // グラフィック表示コマンド (9)
    "PSET", "LINE", "RECT", "CIRCLE", "BITMAP", "GPRINT", "GSCROLL", "GCLS", "GCOLOR",
    // GPIO・入出力関連コマンド (5)
    "GPIO", "OUT", "POUT", "SHIFTOUT", "PULSEIN",
    // シリアル通信関連コマンド (5)
    "SMODE", "SOPEN", "SCLOSE", "SPRINT", "SWRITE",
    // ファイルシステム(SDカード)関連コマンド (6)
    "LDBMP", "MKDIR", "RMDIR", "CAT", "DWBMP", "REMOVE",
    // 論理定数 (4)
    "HIGH", "LOW", "ON", "OFF",
    // 論理ピン番号定数 (35: PA0=0 ～ PC15=34)
    "PA0", "PA1", "PA2", "PA3", "PA4", "PA5", "PA6", "PA7", "PA8", "PA9",
    "PA10", "PA11", "PA12", "PA13", "PA14", "PA15",
    "PB0", "PB1", "PB2", "PB3", "PB4", "PB5", "PB6", "PB7", "PB8", "PB9",
    "PB10", "PB11", "PB12", "PB13", "PB14", "PB15", "PC13", "PC14", "PC15",
    // 画面サイズ・ビット順定数 (6)
    "CW", "CH", "GW", "GH", "LSB", "MSB",
    // 仮想メモリ先頭アドレス定数 (8)
    "MEM", "VRAM", "VAR", "ARRAY", "PRG", "FNT", "GRAM", "PRG2",
    // スクロール方向定数 (4)
    "UP", "DOWN", "RIGHT", "LEFT",
    // GPIOピンモード定数 (7)
    "OUTPUT_OD", "OUTPUT", "INPUT_PU", "INPUT_PD", "ANALOG", "INPUT_FL", "PWM",
    // サウンドコマンド (4)
    "TONE", "NOTONE", "PLAY", "TEMPO",
    // RTC関連コマンド (4)
    "DATE", "GETDATE", "GETTIME", "SETDATE",
    // 仮想EEPROM関連コマンド (2)
    "EEPFORMAT", "EEPWRITE",
    // プログラム管理・設定コマンド (16)
    "LOAD", "SAVE", "BLOAD", "BSAVE", "LIST", "NEW", "REM", "LET", "CLV",
    "LRUN", "FILES", "EXPORT", "CONFIG", "SAVECONFIG", "ERASE", "SYSINFO",
    // 表示切替コマンド (3)
    "SCREEN", "WIDTH", "CONSOLE",
    // フラッシュバンク参照・書き込みコマンド (2)
    "BANK", "FWRITE",
    // 日本語SJISフォントコマンド・関数 (4)
    "KFONT", "ZEN", "SETKANJI", "KANJI",
    // ダイレクト専用システムコマンド (4)
    "RENUM", "RUN", "DELETE", "OK",
};

#define SIZE_KWTBL (sizeof(kwtbl) / sizeof(kwtbl[0]))

// P-CODE (1バイト中間コード) 列挙定義
enum ICode : uint8_t {
  // 制御命令 (10)
  I_GOTO, I_GOSUB, I_RETURN, I_FOR, I_TO, I_STEP, I_NEXT, I_IF, I_END, I_ELSE,
  // 演算子・記号 (31)
  I_COMMA, I_SEMI, I_COLON, I_SQUOT, I_MINUS, I_PLUS, I_MUL, I_DIV, I_DIVR,
  I_OPEN, I_CLOSE, I_DOLLAR, I_APOST,
  I_LSHIFT, I_RSHIFT, I_OR, I_AND, I_GTE, I_SHARP, I_GT, I_EQ,
  I_LTE, I_NEQ, I_NEQ2, I_LT, I_LAND, I_LOR, I_LNOT, I_BITREV, I_XOR, I_ARRAY,
  // 時間待ち・時間計測コマンド (2)
  I_CLT, I_WAIT,
  // 記憶領域操作コマンド (1)
  I_POKE,
  // キャラクタ表示コマンド (9)
  I_PRINT, I_QUEST, I_INPUT, I_CLS, I_COLOR, I_ATTR, I_LOCATE, I_REFLESH, I_CSCROLL,
  // 文字列関数 (5)
  I_CHR, I_BIN, I_HEX, I_DMP, I_STRREF,
  // 文字列入力関数 (1)
  I_GETS,
  // 数値関数 (24)
  I_ABS, I_MAP, I_ASC, I_FREE, I_RND, I_INKEY, I_LEN, I_BYTE,
  I_TICK, I_PEEK, I_VPEEK, I_GPEEK, I_GINP, I_RGB,
  I_I2CW, I_I2CR, I_DIN, I_ANA, I_SHIFTIN, I_I2CCLK,
  I_SREADY, I_SREAD, I_EEPREAD, I_STRCMP,
  // グラフィック表示コマンド (9)
  I_PSET, I_LINE, I_RECT, I_CIRCLE, I_BITMAP, I_GPRINT, I_GSCROLL, I_GCLS, I_GCOLOR,
  // GPIO・入出力関連コマンド (5)
  I_GPIO, I_DOUT, I_POUT, I_SHIFTOUT, I_PULSEIN,
  // シリアル通信関連コマンド (5)
  I_SMODE, I_SOPEN, I_SCLOSE, I_SPRINT, I_SWRITE,
  // ファイルシステム関連コマンド (6)
  I_LDBMP, I_MKDIR, I_RMDIR, I_CAT, I_DWBMP, I_REMOVE,
  // 論理定数 (4)
  I_HIGH, I_LOW, I_ON, I_OFF,
  // 論理ピン番号定数 (35)
  I_PA0, I_PA1, I_PA2, I_PA3, I_PA4, I_PA5, I_PA6, I_PA7, I_PA8, I_PA9,
  I_PA10, I_PA11, I_PA12, I_PA13, I_PA14, I_PA15,
  I_PB0, I_PB1, I_PB2, I_PB3, I_PB4, I_PB5, I_PB6, I_PB7, I_PB8, I_PB9,
  I_PB10, I_PB11, I_PB12, I_PB13, I_PB14, I_PB15, I_PC13, I_PC14, I_PC15,
  // 画面サイズ・ビット順定数 (6)
  I_CW, I_CH, I_GW, I_GH, I_LSB, I_MSB,
  // 仮想メモリ先頭アドレス定数 (8)
  I_MEM, I_VRAM, I_MVAR, I_MARRAY, I_MPRG, I_MFNT, I_GRAM, I_MPRG2,
  // スクロール方向定数 (4)
  I_UP, I_DOWN, I_RIGHT, I_LEFT,
  // GPIOピンモード定数 (7)
  I_OUTPUT_OPEN_DRAIN, I_OUTPUT, I_INPUT_PULLUP, I_INPUT_PULLDOWN,
  I_INPUT_ANALOG, I_INPUT_F, I_PWM,
  // サウンドコマンド (4)
  I_TONE, I_NOTONE, I_PLAY, I_TEMPO,
  // RTC関連コマンド (4)
  I_DATE, I_GETDATE, I_GETTIME, I_SETDATE,
  // 仮想EEPROM関連コマンド (2)
  I_EEPFORMAT, I_EEPWRITE,
  // プログラム管理・設定コマンド (16)
  I_LOAD, I_SAVE, I_BLOAD, I_BSAVE, I_LIST, I_NEW, I_REM, I_LET, I_CLV,
  I_LRUN, I_FILES, I_EXPORT, I_CONFIG, I_SAVECONFIG, I_ERASE, I_INFO,
  // 表示切替コマンド (3)
  I_SCREEN, I_WIDTH, I_CONSOLE,
  // フラッシュバンク参照・書き込みコマンド (2)
  I_BANK, I_FWRITE,
  // 日本語SJISフォントコマンド・関数 (4)
  I_KFONT, I_ZEN, I_SETKANJI, I_KANJI,
  // ダイレクト専用システムコマンド (4)
  I_RENUM, I_RUN, I_DELETE, I_OK,

  // 内部専用トークンコード (予約語テーブル範囲外)
  I_NUM,      // 10進整数リテラル (後続2バイト: リトルエンディアン16bit値)
  I_STR,      // 文字列リテラル   (後続1バイト長 + Nバイト文字列)
  I_HEXNUM,   // 16進整数リテラル ($XXXX: 後続2バイト)
  I_BINNUM,   // 2進整数リテラル  (`XXXX: 後続2バイト)
  I_VAR,      // 通常変数         (インデックス 0～255: 後続1バイト)
  I_VAR_EXT,  // 拡張変数         (インデックス 256～285: 後続1バイト = idx - 256)
  I_EOL,      // 行終端マーカー
};

// kwtbl と enum ICode の要素数ずれをコンパイル時に厳密検出
static_assert((size_t)I_NUM == SIZE_KWTBL, "kwtbl and enum ICode count mismatch");
static_assert((size_t)(I_PC15 - I_PA0) == TB_MAX_PIN_NO, "Pin constant count mismatch");

// 非アライン16bitリトルエンディアン安全読み書き (Cortex-M3 では1命令 LDRH/STRH に最適化)
static TB_ALWAYS_INLINE uint16_t read_u16_le(const uint8_t* p) {
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
  uint16_t v;
  memcpy(&v, p, sizeof(v));
  return v;
#else
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
#endif
}

static TB_ALWAYS_INLINE void write_u16_le(uint8_t* p, uint16_t v) {
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
  memcpy(p, &v, sizeof(v));
#else
  p[0] = (uint8_t)(v & 0xFFU);
  p[1] = (uint8_t)(v >> 8);
#endif
}

// 整数リテラルトークン判定 (I_NUM / I_HEXNUM / I_BINNUM、既存バイナリP-CODEと完全互換)
static TB_ALWAYS_INLINE bool is_num_token(uint8_t op) {
  return op == I_NUM || op == I_HEXNUM || op == I_BINNUM;
}

// 変数インデックス復号共通ヘルパ (I_VAR: 0..255, I_VAR_EXT: 256..511)
static TB_ALWAYS_INLINE uint16_t decodeVarIndex(uint8_t op, uint8_t raw) {
  return (op == I_VAR_EXT) ? (uint16_t)(256U + raw) : (uint16_t)raw;
}

// 英字始まり予約語の頭文字 ('A'～'Z') 別インデックス表をコンパイル時生成 (ROM配置・RAM 0B)
// I2CW / I2CR / I2CCLK のような2文字目が非英字の予約語も漏れなくビットマスク自動算出
struct AlphaKwIndex {
  uint8_t off[27];
  uint8_t ids[SIZE_KWTBL];
  uint32_t nonalpha_2nd_mask;
};

static constexpr AlphaKwIndex buildAlphaKwIndex(void) {
  AlphaKwIndex idx = {{}, {}, 0UL};
  uint8_t count[26] = {};
  for (size_t i = 0; i < SIZE_KWTBL; ++i) {
    const char* kw = kwtbl[i];
    if (kw[0] >= 'A' && kw[0] <= 'Z') {
      uint8_t b = (uint8_t)(kw[0] - 'A');
      count[b]++;
      if (kw[1] < 'A' || kw[1] > 'Z') {
        idx.nonalpha_2nd_mask |= (1UL << b);
      }
    }
  }
  uint8_t pos = 0;
  for (uint8_t b = 0; b < 26U; ++b) {
    idx.off[b] = pos;
    pos = (uint8_t)(pos + count[b]);
  }
  idx.off[26] = pos;

  uint8_t cur[26] = {};
  for (uint8_t b = 0; b < 26U; ++b) cur[b] = idx.off[b];
  for (size_t i = 0; i < SIZE_KWTBL; ++i) {
    const char* kw = kwtbl[i];
    if (kw[0] >= 'A' && kw[0] <= 'Z') {
      uint8_t b = (uint8_t)(kw[0] - 'A');
      idx.ids[cur[b]++] = (uint8_t)i;
    }
  }
  return idx;
}

static constexpr AlphaKwIndex kAlphaKw = buildAlphaKwIndex();

// 2項演算子の優先順位テーブル (I_MINUS=14 ～ I_XOR=39 の26バイトのみをROM参照)
// 戻り値: 4(乗除・シフト・ビット論理), 3(加減), 2(比較), 1(AND/OR), 0(2項演算子以外=式終端)
static TB_ALWAYS_INLINE uint8_t get_op_prec(uint8_t op) {
  uint8_t idx = (uint8_t)(op - I_MINUS);
  if (idx > (uint8_t)(I_XOR - I_MINUS)) return 0;
  static const uint8_t prec_tbl[I_XOR - I_MINUS + 1] = {
      3, 3,          // I_MINUS, I_PLUS
      4, 4, 4,       // I_MUL, I_DIV, I_DIVR
      0, 0, 0, 0,    // I_OPEN, I_CLOSE, I_DOLLAR, I_APOST
      4, 4, 4, 4,    // I_LSHIFT, I_RSHIFT, I_OR, I_AND
      2, 2, 2, 2,    // I_GTE, I_SHARP, I_GT, I_EQ
      2, 2, 2, 2,    // I_LTE, I_NEQ, I_NEQ2, I_LT
      1, 1,          // I_LAND, I_LOR
      0, 0,          // I_LNOT, I_BITREV
      4              // I_XOR
  };
  return prec_tbl[idx];
}

// 式の終端判定 (2項演算子以外はすべて式の終端と判定し、IF条件式直後の文頭等もO(1)認識)
static TB_ALWAYS_INLINE bool is_expr_term(uint8_t c) {
  return get_op_prec(c) == 0;
}

// ステートメント引数の省略(文末)判定 (行末・コロン・ELSE・コメント開始)
static TB_ALWAYS_INLINE bool is_stmt_end(uint8_t c) {
  return c == I_EOL || c == I_COLON || c == I_ELSE || c == I_SQUOT;
}

// 文字列式（リテラルまたは文字列関数）開始トークン判定 (ファイル名引数識別用)
static TB_ALWAYS_INLINE bool is_str_token(uint8_t c) {
  return c == I_STR || c == I_STRREF || c == I_CHR ||
         c == I_HEX || c == I_BIN || c == I_DMP;
}

// ----------------------------------------------------------------------------
// LIST出力時の空白挿入ルール用 O(1) コンパイル時ビットマップ (32バイト/セット)
// 従来の線形探索ループ sstyle() と可変長配列(計219B)を 32B×3 = 96B の定数ビット表へ圧縮
// ----------------------------------------------------------------------------
struct ICodeBitSet {
  uint32_t words[8];  // 256ビット (ICode 0～255 を1ビットずつ保持)

  template <size_t N>
  constexpr ICodeBitSet(const uint8_t (&list)[N]) : words{0, 0, 0, 0, 0, 0, 0, 0} {
    for (size_t i = 0; i < N; ++i) {
      uint8_t c = list[i];
      words[c >> 5] |= (uint32_t)(1UL << (c & 31U));
    }
  }

  constexpr TB_ALWAYS_INLINE bool test(uint8_t c) const {
    return (words[c >> 5] & (uint32_t)(1UL << (c & 31U))) != 0U;
  }
};

// 後ろに空白を入れない中間コード集合
static constexpr ICodeBitSet kNsaSet({
    I_RETURN, I_END, I_CLT, I_HIGH, I_LOW, I_ON, I_OFF,
    I_CW, I_CH, I_GW, I_GH, I_UP, I_DOWN, I_RIGHT, I_LEFT,
    I_INKEY, I_VPEEK, I_CHR, I_ASC, I_HEX, I_BIN, I_LEN, I_BYTE, I_STRREF, I_GETS,
    I_COMMA, I_SEMI, I_COLON, I_SQUOT, I_QUEST,
    I_MINUS, I_PLUS, I_MUL, I_DIV, I_DIVR, I_OPEN, I_CLOSE, I_DOLLAR, I_APOST,
    I_LSHIFT, I_RSHIFT, I_OR, I_AND, I_GTE, I_SHARP, I_GT, I_EQ,
    I_LTE, I_NEQ, I_NEQ2, I_LT, I_LNOT, I_BITREV, I_XOR, I_ARRAY,
    I_RND, I_ABS, I_FREE, I_TICK, I_PEEK, I_I2CW, I_I2CR,
    I_OUTPUT_OPEN_DRAIN, I_OUTPUT, I_INPUT_PULLUP, I_INPUT_PULLDOWN,
    I_INPUT_ANALOG, I_INPUT_F, I_PWM,
    I_DIN, I_ANA, I_SHIFTIN, I_PULSEIN, I_MAP, I_DMP,
    I_PA0, I_PA1, I_PA2, I_PA3, I_PA4, I_PA5, I_PA6, I_PA7, I_PA8, I_PA9,
    I_PA10, I_PA11, I_PA12, I_PA13, I_PA14, I_PA15,
    I_PB0, I_PB1, I_PB2, I_PB3, I_PB4, I_PB5, I_PB6, I_PB7, I_PB8, I_PB9,
    I_PB10, I_PB11, I_PB12, I_PB13, I_PB14, I_PB15, I_PC13, I_PC14, I_PC15,
    I_LSB, I_MSB, I_MEM, I_VRAM, I_MVAR, I_MARRAY, I_EEPREAD,
    I_MPRG, I_MFNT, I_GRAM, I_MPRG2,
    I_SREAD, I_SREADY, I_GPEEK, I_GINP, I_RGB, I_STRCMP, I_KFONT, I_ZEN,
});

// 前が定数または変数のとき直前の空白を省略する中間コード集合
static constexpr ICodeBitSet kNsbSet({
    I_MINUS, I_PLUS, I_MUL, I_DIV, I_DIVR, I_OPEN, I_CLOSE,
    I_LSHIFT, I_RSHIFT, I_OR, I_AND, I_GTE, I_SHARP, I_GT, I_EQ,
    I_LTE, I_NEQ, I_NEQ2, I_LT, I_LNOT, I_BITREV, I_XOR,
    I_COMMA, I_SEMI, I_COLON, I_SQUOT, I_EOL,
});

// 直前に必ず空白を入れる中間コード集合
static constexpr ICodeBitSet kSfSet({
    I_ATTR, I_CLS, I_COLOR, I_DATE, I_END, I_FILES, I_TO, I_STEP, I_QUEST,
    I_LAND, I_LOR, I_GETDATE, I_GETTIME, I_GOSUB, I_GOTO, I_GPIO, I_INKEY,
    I_INPUT, I_LET, I_LIST, I_ELSE, I_LOAD, I_LOCATE, I_NEW, I_DOUT, I_POKE,
    I_PRINT, I_REFLESH, I_REM, I_RENUM, I_CLT, I_RETURN, I_RUN, I_SAVE,
    I_SETDATE, I_SHIFTOUT, I_WAIT, I_EEPFORMAT, I_EEPWRITE,
    I_PSET, I_LINE, I_RECT, I_CIRCLE, I_BITMAP,
    I_SWRITE, I_SPRINT, I_SOPEN, I_SCLOSE, I_SMODE,
    I_TONE, I_NOTONE, I_PLAY, I_CSCROLL, I_GSCROLL, I_EXPORT, I_I2CCLK,
    I_BANK, I_FWRITE, I_SETKANJI, I_KANJI, I_GCLS, I_GCOLOR,
});

// ============================================================================
// セクション3: 論理入出力・ブレーク監視・仮想メモリ空間変換・数値入出力
// ============================================================================

// メモリ文字列展開バッファ (tbuf) への1文字書き込み (常にNUL終端を保証)
static TB_ALWAYS_INLINE void mem_putch(uint8_t c) {
  if (c == 0U) {
    tbuf[tbuf_pos] = '\0';
    return;
  }
  if (tbuf_pos < SIZE_LINE - 1) {
    tbuf[tbuf_pos++] = (char)c;
    tbuf[tbuf_pos] = '\0';
  }
}

// メモリ文字列展開バッファのO(1)リセット (256バイト全体のmemsetを廃止し2命令で初期化)
static TB_ALWAYS_INLINE void cleartbuf(void) {
  tbuf_pos = 0;
  tbuf[0] = '\0';
}

// 論理デバイスへの1文字出力 (CDEV_MEMORY はHALを介さずインライン直書き)
static inline void c_putch(uint8_t c, uint8_t devno = CDEV_SCREEN) {
  if (TB_UNLIKELY(devno == CDEV_MEMORY)) {
    mem_putch(c);
  } else {
    tb_hal_putch(c, devno);
  }
}

// 論理デバイスへの文字列出力
static inline void c_puts(const char* s, uint8_t devno = CDEV_SCREEN) {
  if (TB_UNLIKELY(devno == CDEV_MEMORY)) {
    while (*s) {
      mem_putch((uint8_t)*s++);
    }
  } else {
    tb_hal_puts(s, devno);
  }
}

// 論理デバイスへの改行出力
static inline void newline(uint8_t devno = CDEV_SCREEN) {
  if (TB_UNLIKELY(devno == CDEV_MEMORY)) {
    mem_putch('\n');
  } else {
    tb_hal_newline(devno);
  }
}

// 実行中断キー ([Ctrl+C] または [ESC]) の押下確認
// 通常キーが押されていた場合は prevPressKey に退避し、INKEY() での取りこぼしを防ぎます。
static uint8_t isBreak(void) {
  uint8_t c = tb_hal_kbhit();
  if (c) {
    if (c == TB_KEY_CTRL_C || c == TB_KEY_ESC) {
      err = ERR_CTR_C;
      prevPressKey = 0;
    } else {
      prevPressKey = c;
    }
  }
  return err;
}

// 文字列末尾の半角スペースを除去
static char* tlimR(char* str) {
  size_t len = strlen(str);
  while (len > 0 && str[len - 1] == ' ') {
    str[--len] = '\0';
  }
  return str;
}

// 変数名 (A～Z, A0～Z9) の共通出力ヘルパ
static void putVarName(uint16_t vidx, uint8_t devno = CDEV_SCREEN) {
  c_putch((uint8_t)((vidx % 26U) + 'A'), devno);
  uint16_t suffix = vidx / 26U;
  if (suffix > 0U) {
    c_putch((uint8_t)(suffix + '0' - 1U), devno);
  }
}

// ----------------------------------------------------------------------------
// 仮想アドレス空間上の連続領域 [vadr, vadr + bytes) の安全検証と実アドレス変換
//   - 同一仮想領域内に bytes バイトが連続収容されることを検証し、領域跨ぎ・
//     実確保VRAM/GRAMサイズ超過・ROM領域 (FNT / PRG2) への書き込みを全て遮断します。
//   - out_avail が非NULLのとき、vadr から当該領域末尾までの利用可能バイト数を返します。
// ----------------------------------------------------------------------------
static TB_ALWAYS_INLINE bool isVprgAddr(uint16_t vadr) {
  return vadr >= V_PRG_TOP && vadr < (uint16_t)(V_PRG_TOP + SIZE_LIST);
}

static uint8_t* v2realRange(uint16_t vadr, uint16_t bytes, bool writable,
                            uint16_t* out_avail = NULL) {
  uint8_t* base = NULL;
  uint16_t avail = 0;

  if (vadr >= V_VAR_TOP) {
    if (vadr < V_FNT_TOP) {
      if (vadr >= V_MEM_TOP) {
        uint16_t off = (uint16_t)(vadr - V_MEM_TOP);
        if (off < sizeof(mem)) {
          base = mem + off;
          avail = (uint16_t)(sizeof(mem) - off);
        }
      } else if (vadr >= V_PRG_TOP) {
        uint16_t off = (uint16_t)(vadr - V_PRG_TOP);
        if (off < sizeof(listbuf)) {
          base = listbuf + off;
          avail = (uint16_t)(sizeof(listbuf) - off);
        }
      } else if (vadr >= V_ARRAY_TOP) {
        uint16_t off = (uint16_t)(vadr - V_ARRAY_TOP);
        if (off < sizeof(arr)) {
          base = (uint8_t*)arr + off;
          avail = (uint16_t)(sizeof(arr) - off);
        }
      } else {
        uint16_t off = (uint16_t)(vadr - V_VAR_TOP);
        if (off < sizeof(var)) {
          base = (uint8_t*)var + off;
          avail = (uint16_t)(sizeof(var) - off);
        }
      }
    } else if (vadr < V_GRAM_TOP) {
      if (!writable) {
        uint16_t off = (uint16_t)(vadr - V_FNT_TOP);
        if (off < V_FNT_SIZE) {
          base = tb_hal_get_font_rom(off);
          if (base) avail = (uint16_t)(V_FNT_SIZE - off);
        }
      }
    } else if (vadr < (uint16_t)(V_GRAM_TOP + V_GRAM_SIZE)) {
      uint16_t off = (uint16_t)(vadr - V_GRAM_TOP);
      uint16_t gsize = tb_hal_get_gram_size();
      if (gsize > V_GRAM_SIZE) gsize = V_GRAM_SIZE;
      if (off < gsize) {
        base = tb_hal_get_gram(off);
        if (base) avail = (uint16_t)(gsize - off);
      }
    } else if (vadr >= V_PRG2_TOP && vadr < (uint16_t)(V_PRG2_TOP + V_PRG2_SIZE)) {
      if (!writable) {
        uint16_t off = (uint16_t)(vadr - V_PRG2_TOP);
        base = tb_hal_get_prg2(BankNo, off);
        if (base) avail = (uint16_t)(V_PRG2_SIZE - off);
      }
    }
  } else {
    // テキストVRAM領域 (0x0000 ～ V_VAR_TOP-1)
    uint16_t vsize = tb_hal_get_vram_size();
    if (vsize > V_VAR_TOP) vsize = V_VAR_TOP;
    if (vadr < vsize) {
      base = tb_hal_get_vram(vadr);
      if (base) avail = (uint16_t)(vsize - vadr);
    }
  }

  if (!base || bytes > avail) {
    if (out_avail) *out_avail = 0;
    return NULL;
  }
  if (out_avail) *out_avail = avail;
  return base;
}

static TB_ALWAYS_INLINE uint8_t* v2realAddr(uint16_t vadr) {
  return v2realRange(vadr, 1, false);
}

// 10進符号なし整数の高速テキスト出力 (putlist での 32768 等を符号反転せず正確に出力)
static void putunum(uint16_t uval, uint8_t devno = CDEV_SCREEN) {
  char num_buf[6];
  uint8_t dig = 5;
  num_buf[5] = '\0';
  do {
    num_buf[--dig] = (char)((uval % 10U) + '0');
    uval /= 10U;
  } while (uval > 0U);
  c_puts(&num_buf[dig], devno);
}

// 10進整数の桁揃えテキスト出力 (d < 0 の場合は '0' 埋め、d > 0 の場合は空白埋め)
// d は [-64..64] にクランプし、d == -32768 の符号反転UBおよび過大パディングフリーズを防止
static void putnum(int16_t value, int16_t d, uint8_t devno = CDEV_SCREEN) {
  char pad = ' ';
  if (d < -64) d = -64;
  else if (d > 64) d = 64;
  if (d < 0) {
    d = (int16_t)(-d);
    pad = '0';
  }

  uint8_t sign = 0;
  uint16_t uval;
  if (value < 0) {
    sign = 1;
    uval = (uint16_t)(0U - (uint16_t)value);
  } else {
    uval = (uint16_t)value;
  }

  char num_buf[8];
  uint8_t dig = 6;
  num_buf[6] = '\0';
  do {
    num_buf[--dig] = (char)((uval % 10U) + '0');
    uval /= 10U;
  } while (uval > 0U);

  uint8_t num_len = (uint8_t)(6U - dig);
  uint8_t total_len = (uint8_t)(num_len + sign);
  int16_t pad_cnt = (d > (int16_t)total_len) ? (int16_t)(d - (int16_t)total_len) : 0;

  if (pad_cnt <= 16) {
    char out_buf[24];
    uint8_t pos = 0;
    if (sign && pad == '0') {
      out_buf[pos++] = '-';
      for (int16_t i = 0; i < pad_cnt; ++i) out_buf[pos++] = '0';
    } else {
      for (int16_t i = 0; i < pad_cnt; ++i) out_buf[pos++] = pad;
      if (sign) out_buf[pos++] = '-';
    }
    memcpy(&out_buf[pos], &num_buf[dig], num_len);
    pos = (uint8_t)(pos + num_len);
    out_buf[pos] = '\0';
    c_puts(out_buf, devno);
  } else {
    if (sign && pad == '0') c_putch('-', devno);
    for (int16_t i = 0; i < pad_cnt; ++i) c_putch((uint8_t)pad, devno);
    if (sign && pad != '0') c_putch('-', devno);
    c_puts(&num_buf[dig], devno);
  }
}

// 16進整数のゼロ埋めテキスト出力 (最大4桁 + 追加ゼロパディング対応)
static void putHexnum(int16_t value, uint8_t d, uint8_t devno = CDEV_SCREEN) {
  uint16_t hex = (uint16_t)value;
  uint8_t dig = (hex >= 0x1000U) ? 4 : (hex >= 0x0100U) ? 3 : (hex >= 0x0010U) ? 2 : 1;
  char hex_buf[5];

  if (d > 4U) {
    for (uint8_t i = 0; i < (uint8_t)(d - 4U); i++) {
      c_putch('0', devno);
    }
    dig = 4;
  } else if (d > dig) {
    dig = d;
  }

  for (uint8_t i = 0; i < 4U; i++) {
    uint8_t h = (uint8_t)((hex >> (12U - i * 4U)) & 0x0FU);
    hex_buf[i] = (char)((h <= 9U) ? (h + '0') : (h + 'A' - 10U));
  }
  hex_buf[4] = '\0';
  c_puts(&hex_buf[4U - dig], devno);
}

// 2進整数のゼロ埋めテキスト出力 (最大16桁・CLZ＋バッファ一括出力で高速化)
static void putBinnum(int16_t value, uint8_t d, uint8_t devno = CDEV_SCREEN) {
  uint16_t bin = (uint16_t)value;
#if defined(__GNUC__) || defined(__clang__)
  uint8_t dig = (bin == 0U) ? 1U : (uint8_t)(32U - (uint8_t)__builtin_clz((unsigned int)bin));
#else
  uint8_t dig = 1;
  for (uint16_t t = (uint16_t)(bin >> 1); t != 0U; t >>= 1) dig++;
#endif

  if (d > 16U) d = 16U;
  if (d > dig) dig = d;

  char bin_buf[17];
  for (uint8_t i = 0; i < dig; i++) {
    bin_buf[i] = (bin & (uint16_t)(1U << (dig - 1U - i))) ? '1' : '0';
  }
  bin_buf[dig] = '\0';
  c_puts(bin_buf, devno);
}

// コンソールからの対話的10進整数入力 (INPUT コマンド用・ローカルバッファ＋オーバーフロー検証)
static int16_t getnum(void) {
  char nbuf[8];
  uint8_t len = 0;
  uint8_t sign = 0;

  while (1) {
    uint8_t c = tb_hal_getch();
    if (c == TB_KEY_ENTER && len > 0U &&
        !(len == 1U && (nbuf[0] == '+' || nbuf[0] == '-'))) {
      break;
    } else if (c == TB_KEY_CTRL_C || c == TB_KEY_ESC) {
      err = ERR_CTR_C;
      break;
    } else if ((c == TB_KEY_BS || c == TB_KEY_DEL) && len > 0U) {
      len--;
      tb_hal_bs_char();
    } else if ((len == 0U && (c == '+' || c == '-')) || (len < 6U && tb_isdigit(c))) {
      nbuf[len++] = (char)c;
      c_putch(c);
    } else {
      tb_hal_beep();
    }
  }
  newline();
  if (err) return 0;
  nbuf[len] = '\0';

  uint8_t pos = 0;
  if (nbuf[0] == '-') {
    sign = 1;
    pos = 1;
  } else if (nbuf[0] == '+') {
    pos = 1;
  }
  if (pos >= len) {
    err = ERR_VALUE;
    return 0;
  }

  int32_t acc = 0;
  while (nbuf[pos]) {
    acc = acc * 10 + (int32_t)(nbuf[pos++] - '0');
    if (acc > 32768) {
      err = ERR_VOF;
      return 0;
    }
  }
  if (!sign && acc > 32767) {
    err = ERR_VOF;
    return 0;
  }
  return sign ? (int16_t)(-acc) : (int16_t)acc;
}

// ============================================================================
// セクション4: 字句解析 (トークナイザ) とプログラムリスト管理
// ============================================================================

// 予約語・演算子の最長一致検索
// 【高速化・バグ修正】:
//   - 英字予約語はコンパイル時生成の頭文字バケット kAlphaKw で平均約7件のみ照合 (約25倍高速化)。
//   - 2文字目が非英字の英字予約語 (I2CW / I2CR / I2CCLK) をビットマスクで認識するため、
//     従来の「2文字目非英字を一律変数扱い」バグを解消しつつ変数名 (A～Z, A0～Z9) を O(1) 除外。
//   - '?' は O(1) で I_QUEST を即返却、非英字記号は演算子区間 [I_COMMA..I_ARRAY] のみ走査。
static int16_t lookup(const char* str, uint8_t* matched_len) {
  if (!str || !str[0]) return -1;
  const char s0 = tb_toupper(str[0]);

  if (tb_isdigit((uint8_t)s0) || s0 == '"') return -1;

  int16_t fd_id = -1;
  uint8_t fd_len = 0;

  if (s0 >= 'A' && s0 <= 'Z') {
    const uint8_t bucket = (uint8_t)(s0 - 'A');
    const char s1 = tb_toupper(str[1]);
    if ((s1 < 'A' || s1 > 'Z') && ((kAlphaKw.nonalpha_2nd_mask & (1UL << bucket)) == 0UL)) {
      return -1;  // 変数名 (A～Z, A0～Z9) を即除外
    }
    const uint8_t beg = kAlphaKw.off[bucket];
    const uint8_t end = kAlphaKw.off[bucket + 1U];
    for (uint8_t j = beg; j < end; j++) {
      const uint8_t id = kAlphaKw.ids[j];
      const char* kw = kwtbl[id];
      uint8_t k = 1;
      while (kw[k] && kw[k] == tb_toupper(str[k])) {
        k++;
      }
      if (kw[k] == '\0' && k > fd_len) {
        fd_id = (int16_t)id;
        fd_len = k;
      }
    }
  } else {
    if (s0 == '?') {
      if (matched_len) *matched_len = 1;
      return I_QUEST;
    }
    // 非英字トークンは演算子・記号範囲 (I_COMMA..I_ARRAY) にしか存在しない
    for (uint16_t i = I_COMMA; i <= I_ARRAY; i++) {
      const char* kw = kwtbl[i];
      if (kw[0] != s0) continue;
      uint8_t k = 1;
      while (kw[k] && kw[k] == tb_toupper(str[k])) {
        k++;
      }
      if (kw[k] == '\0' && k > fd_len) {
        fd_id = (int16_t)i;
        fd_len = k;
      }
    }
  }
  if (matched_len) *matched_len = fd_len;
  return fd_id;
}

// 入力行バッファ (lbuf) のテキストを中間コード列 (ibuf) へ変換
// 戻り値: 生成された中間コードのバイト数 (エラー発生時は 0)
// 【安全対策】:
//   - uint16_t 長カウンタ + 行長上限 kMaxIbufLen(<=255) + 末尾 I_EOL 予約により
//     uint8_t ラップおよび ibuf バッファオーバーフローを完全防止。
//   - 直前トークン prev_tok / prev2_tok を明示追跡し、`32768` の誤許容や変数連続誤爆を根絶。
static uint8_t toktoi(void) {
  static constexpr uint16_t kMaxIbufLen = (SIZE_IBUF < 255U) ? (uint16_t)SIZE_IBUF : 255U;
  uint16_t len = 0;
  uint8_t prev_tok = I_EOL;
  uint8_t prev2_tok = I_EOL;
  char* s = lbuf;

  while (*s) {
    while (tb_isspace((uint8_t)*s)) s++;
    if (!*s) break;

    uint8_t kw_len = 0;
    int16_t key = lookup(s, &kw_len);
    if (key >= 0) {
      if (len + 2U > kMaxIbufLen) {
        err = ERR_IBUFOF;
        return 0;
      }
      ibuf[len++] = (uint8_t)key;
      s += kw_len;
    }

    // 16進数リテラル ($XXXX) の変換
    if (key == I_DOLLAR && tb_isxdigit((uint8_t)*s)) {
      uint16_t hex = 0;
      uint16_t hcnt = 0;
      do {
        hex = (uint16_t)((hex << 4) + tb_hex2val((uint8_t)*s++));
        hcnt++;
      } while (tb_isxdigit((uint8_t)*s));

      if (hcnt > 4U) {
        err = ERR_VOF;
        return 0;
      }
      // len は I_DOLLAR 分+1 済みなので、I_HEXNUM+2B+I_EOL で合計 len+3 が上限
      if (len + 3U > kMaxIbufLen) {
        err = ERR_IBUFOF;
        return 0;
      }
      len--;  // 直前に格納した I_DOLLAR を I_HEXNUM に置換
      ibuf[len++] = I_HEXNUM;
      write_u16_le(&ibuf[len], hex);
      len += 2U;
      prev2_tok = prev_tok;
      prev_tok = I_HEXNUM;
      continue;
    }

    // 2進数リテラル (`XXXX) の変換
    if (key == I_APOST && (*s == '0' || *s == '1')) {
      uint16_t bin = 0;
      uint16_t bcnt = 0;
      do {
        bin = (uint16_t)((bin << 1) + (uint16_t)(*s++ - '0'));
        bcnt++;
      } while (*s == '0' || *s == '1');

      if (bcnt > 16U) {
        err = ERR_VOF;
        return 0;
      }
      if (len + 3U > kMaxIbufLen) {
        err = ERR_IBUFOF;
        return 0;
      }
      len--;  // 直前に格納した I_APOST を I_BINNUM に置換
      ibuf[len++] = I_BINNUM;
      write_u16_le(&ibuf[len], bin);
      len += 2U;
      prev2_tok = prev_tok;
      prev_tok = I_BINNUM;
      continue;
    }

    // コメント (REM または ') の生テキスト格納
    if (key == I_REM || key == I_SQUOT) {
      while (tb_isspace((uint8_t)*s)) s++;
      size_t clen = strlen(s);
      if (len + clen + 2U > kMaxIbufLen) {
        err = ERR_IBUFOF;
        return 0;
      }
      ibuf[len++] = (uint8_t)clen;
      memcpy(&ibuf[len], s, clen);
      len = (uint16_t)(len + clen);
      break;
    }

    if (key >= 0) {
      prev2_tok = prev_tok;
      prev_tok = (uint8_t)key;
      continue;
    }

    // 10進整数リテラルの変換
    char* ptok = s;
    if (tb_isdigit((uint8_t)*ptok)) {
      uint32_t value = 0;
      do {
        uint32_t tmp = 10UL * value + (uint32_t)((uint8_t)*ptok++ - '0');
        if (tmp > 32768UL) {
          err = ERR_VOF;
          return 0;
        }
        value = tmp;
      } while (tb_isdigit((uint8_t)*ptok));

      if (len + 4U > kMaxIbufLen) {
        err = ERR_IBUFOF;
        return 0;
      }
      // 32768 は直前トークンが '-' の場合 (-32768) のみ許容 (行番号や単体32768を拒否)
      if (value == 32768UL && prev_tok != I_MINUS) {
        err = ERR_VOF;
        return 0;
      }
      s = ptok;
      ibuf[len++] = I_NUM;
      write_u16_le(&ibuf[len], (uint16_t)value);
      len += 2U;
      prev2_tok = prev_tok;
      prev_tok = I_NUM;
    } else if (*s == '"') {
      // 文字列リテラルの変換
      char quote = *s++;
      ptok = s;
      uint16_t slen = 0;
      while (*ptok != quote && tb_isprint_byte((uint8_t)*ptok)) {
        ptok++;
        slen++;
      }
      if (len + slen + 3U > kMaxIbufLen) {
        err = ERR_IBUFOF;
        return 0;
      }
      ibuf[len++] = I_STR;
      ibuf[len++] = (uint8_t)slen;
      memcpy(&ibuf[len], s, slen);
      len = (uint16_t)(len + slen);
      s = ptok;
      if (*s == quote) s++;
      prev2_tok = prev_tok;
      prev_tok = I_STR;
    } else if (tb_isalpha((uint8_t)*ptok)) {
      // 変数名 (A～Z, A0～Z9: 計286個) の変換
      if (len + 3U > kMaxIbufLen) {
        err = ERR_IBUFOF;
        return 0;
      }
      uint16_t v0 = (uint16_t)(tb_toupper(*ptok) - 'A');
      uint16_t v1 = 0;
      uint8_t var_len = 1;
      if (tb_isdigit((uint8_t)ptok[1])) {
        v1 = (uint16_t)((uint8_t)ptok[1] - '0' + 1U);
        var_len = 2;
      }

      // 変数が3個連続した場合は構文エラー (例: "ABC" のタイポ検出)
      if ((prev_tok == I_VAR || prev_tok == I_VAR_EXT) &&
          (prev2_tok == I_VAR || prev2_tok == I_VAR_EXT)) {
        err = ERR_SYNTAX;
        return 0;
      }

      uint16_t var_idx = (uint16_t)(v0 + v1 * 26U);
      uint8_t vtok;
      if (var_idx < 256U) {
        vtok = I_VAR;
        ibuf[len++] = I_VAR;
        ibuf[len++] = (uint8_t)var_idx;
      } else {
        vtok = I_VAR_EXT;
        ibuf[len++] = I_VAR_EXT;
        ibuf[len++] = (uint8_t)(var_idx - 256U);
      }
      prev2_tok = prev_tok;
      prev_tok = vtok;
      s += var_len;
    } else {
      err = ERR_SYNTAX;
      return 0;
    }
  }

  ibuf[len++] = I_EOL;
  return (uint8_t)len;
}

// プログラム終端 (0x00) ポインタの O(1) 取得 (キャッシュ無効時のみ走査)
static uint8_t* getListEnd(void) {
  if (TB_UNLIKELY(list_end == NULL)) {
    uint8_t* lp = listbuf;
    const uint8_t* limit = listbuf + SIZE_LIST - 1;
    while (lp < limit && *lp) {
      if ((size_t)(limit - lp) < (size_t)(*lp)) break;
      lp += *lp;
    }
    list_end = lp;
  }
  return list_end;
}

// プログラム保存領域 (listbuf) の残り空きバイト数を O(1) で取得
static int16_t getsize(void) {
  return (int16_t)((listbuf + SIZE_LIST) - getListEnd() - 1);
}

// 行ポインタから16ビット行番号を取得 (終端の場合は -1)
static TB_ALWAYS_INLINE int16_t getlineno(const uint8_t* lp) {
  if (*lp == 0U) return -1;
  return (int16_t)read_u16_le(lp + 1);
}

// ----------------------------------------------------------------------------
// 2-Way セットアソシアティブ行番号キャッシュ (8セット×2ウェイ = 64B) +
// ラベルジャンプキャッシュ (4エントリ = 32B)
// ----------------------------------------------------------------------------
#define LINE_CACHE_SETS  8U
#define LINE_CACHE_SIZE  (LINE_CACHE_SETS * 2U)
#define LABEL_CACHE_SIZE 4U

struct LabelCacheEntry {
  const uint8_t* call_site;
  uint8_t* target_lp;
};

static uint8_t* line_cache[LINE_CACHE_SIZE];
static LabelCacheEntry label_cache[LABEL_CACHE_SIZE];
static uint8_t label_cache_next = 0;

static inline void clearLineCache(void) {
  memset(line_cache, 0, sizeof(line_cache));
  memset(label_cache, 0, sizeof(label_cache));
  label_cache_next = 0;
}

static inline void invalidateProgramCache(void) {
  clearLineCache();
  list_end = NULL;
}

// バイナリロード後のプログラムバッファ整合性1パス検証
// 不正なレコード長・終端欠落・文字列/コメント長超過を検出した場合はその位置で安全終端する
static bool sanitizeProgramBuffer(uint8_t* start_lp) {
  if (!start_lp || start_lp < listbuf || start_lp >= (listbuf + SIZE_LIST)) {
    return false;
  }
  uint8_t* lp = start_lp;
  uint8_t* limit = listbuf + SIZE_LIST - 1;
  bool ok = true;

  while (lp < limit && *lp != 0U) {
    uint8_t rec_len = *lp;
    if (rec_len < 4U || (size_t)(limit - lp) < (size_t)rec_len || lp[rec_len - 1U] != I_EOL) {
      *lp = 0U;
      ok = false;
      break;
    }
    // 本文 [3 .. rec_len-2] の可変長トークン境界検証
    uint16_t i = 3U;
    uint16_t end_i = (uint16_t)(rec_len - 1U);
    while (i < end_i) {
      uint8_t tok = lp[i];
      if (tok == I_STR || tok == I_REM || tok == I_SQUOT) {
        if ((uint16_t)(i + 1U) >= end_i) {
          ok = false;
          break;
        }
        uint16_t slen = lp[i + 1U];
        if ((uint16_t)(i + 2U + slen) > end_i) {
          ok = false;
          break;
        }
        if (tok == I_REM || tok == I_SQUOT) {
          i = end_i;
          break;
        }
        i = (uint16_t)(i + 2U + slen);
      } else if (tok == I_NUM || tok == I_HEXNUM || tok == I_BINNUM) {
        if ((uint16_t)(i + 3U) > end_i) {
          ok = false;
          break;
        }
        i = (uint16_t)(i + 3U);
      } else if (tok == I_VAR || tok == I_VAR_EXT) {
        if ((uint16_t)(i + 2U) > end_i) {
          ok = false;
          break;
        }
        i = (uint16_t)(i + 2U);
      } else {
        i++;
      }
    }
    if (!ok) {
      *lp = 0U;
      break;
    }
    lp += rec_len;
  }
  *lp = 0U;
  list_end = lp;
  return ok;
}

// 指定行番号以上の最初のプログラム行ポインタを高速検索
static uint8_t* getlp(int16_t lineno) {
  // 乗算ハッシュにより 10, 20, 30... 等の等間隔行番号の衝突を最小化
  uint8_t idx = (uint8_t)(((((uint16_t)lineno * 0x9E37U) >> 13) & (LINE_CACHE_SETS - 1U)) << 1);

  // 1. 2-Way キャッシュの O(1) 照合
  uint8_t* p0 = line_cache[idx];
  if (p0 && *p0 && getlineno(p0) == lineno) {
    return p0;
  }
  uint8_t* p1 = line_cache[idx + 1];
  if (p1 && *p1 && getlineno(p1) == lineno) {
    line_cache[idx + 1] = p0;
    line_cache[idx] = p1;
    return p1;
  }

  // 2. キャッシュ未ヒット時: 現在実行中の行 (clp) 以降への前方分岐なら先頭走査を省略
  uint8_t* lp = listbuf;
  if (clp >= listbuf && clp < (listbuf + SIZE_LIST) && *clp && getlineno(clp) <= lineno) {
    lp = clp;
  }

  for (; *lp; lp += *lp) {
    int16_t cur_no = getlineno(lp);
    if (cur_no >= lineno) {
      if (cur_no == lineno) {
        line_cache[idx + 1] = p0;
        line_cache[idx] = lp;
      }
      return lp;
    }
  }
  return lp;
}

// 行頭文字列ラベル (`100 "LOOP"`) から行ポインタをキャッシュ付き高速検索
// pLabel は `[I_STR][長さ][文字列...]` の位置を指すポインタ
static uint8_t* getlpByLabel(const uint8_t* pLabel) {
  const bool cacheable = (pLabel >= listbuf && pLabel < (listbuf + SIZE_LIST));
  if (TB_LIKELY(cacheable)) {
    for (uint8_t i = 0; i < LABEL_CACHE_SIZE; ++i) {
      if (label_cache[i].call_site == pLabel) {
        return label_cache[i].target_lp;
      }
    }
  }

  uint8_t len = pLabel[1];
  const uint8_t* name = pLabel + 2;

  for (uint8_t* lp = listbuf; *lp; lp += *lp) {
    if (lp[3] == I_STR && lp[4] == len) {
      if (memcmp(name, lp + 5, len) == 0) {
        if (TB_LIKELY(cacheable)) {
          label_cache[label_cache_next] = {pLabel, lp};
          label_cache_next = (uint8_t)((label_cache_next + 1U) & (LABEL_CACHE_SIZE - 1U));
        }
        return lp;
      }
    }
  }
  return NULL;
}

// 行番号から0始まりの行インデックスを取得 (RENUM 用、未存在時は 32767)
static uint16_t getlineIndex(uint16_t lineno) {
  uint16_t index = 0;
  for (uint8_t* lp = listbuf; *lp; lp += *lp) {
    if ((uint16_t)getlineno(lp) >= lineno) {
      return index;
    }
    index++;
  }
  return 32767U;
}

// 指定範囲内の総行数をカウント
static uint16_t countLines(int16_t st = 0, int16_t ed = 32767) {
  uint16_t cnt = 0;
  for (uint8_t* lp = listbuf; *lp; lp += *lp) {
    int16_t lineno = getlineno(lp);
    if (lineno < 0) break;
    if (lineno >= st && lineno <= ed) cnt++;
  }
  return cnt;
}

// ----------------------------------------------------------------------------
// プログラム行の挿入・上書き・単一行削除 (1パス memmove + list_end キャッシュ最適化版)
// ----------------------------------------------------------------------------
static void inslist(void) {
  clearLineCache();
  clp = listbuf;  // 構造変更前にダングリング clp 参照をリセット

  int16_t target_line = getlineno(ibuf);
  uint8_t* insp = getlp(target_line);
  bool exists = (*insp != 0U && getlineno(insp) == target_line);
  uint16_t exist_len = exists ? *insp : 0U;

  // プログラム末尾 (終端 0x00 の位置) を O(1) 取得
  uint8_t* endp = getListEnd();

  // 行番号のみ入力 (`*ibuf == 4`: [len=4][lo][hi][I_EOL]) の場合は該当行を削除
  if (*ibuf == 4U) {
    if (exists) {
      uint8_t* tail_src = insp + exist_len;
      size_t tail_bytes = (size_t)(endp - tail_src) + 1U;
      memmove(insp, tail_src, tail_bytes);
      memset(insp + tail_bytes, 0, exist_len);
      list_end = endp - exist_len;
    }
    return;
  }

  // 差分サイズによる空き容量事前検査 (容量不足時は既存行を一切破壊せず復帰)
  int16_t cur_free = (int16_t)((listbuf + SIZE_LIST) - endp - 1);
  int16_t diff = (int16_t)(*ibuf) - (int16_t)exist_len;
  if (diff > cur_free) {
    err = ERR_LBUFOF;
    return;
  }

  // 後続データの1パスシフトと新規行コピー
  uint8_t* tail_src = insp + exist_len;
  uint8_t* tail_dst = insp + *ibuf;
  size_t tail_bytes = (size_t)(endp - tail_src) + 1U;
  if (diff != 0) {
    memmove(tail_dst, tail_src, tail_bytes);
    if (diff < 0) {
      memset(tail_dst + tail_bytes, 0, (size_t)(-diff));
    }
  }
  memcpy(insp, ibuf, *ibuf);
  list_end = endp + diff;
}

// DELETE コマンド: 指定行範囲 [sNo..eNo] を1回の領域シフトで高速一括削除
static void idelete(void) {
  clearLineCache();
  clp = listbuf;
  int16_t sNo, eNo;

  sNo = iexp();
  if (err) return;
  if (*cip == I_COMMA) {
    cip++;
    eNo = iexp();
    if (err) return;
  } else {
    eNo = sNo;
  }

  if (eNo < sNo) {
    err = ERR_VALUE;
    return;
  }

  uint8_t* p_start = getlp(sNo);
  uint8_t* p_end = p_start;
  while (*p_end && getlineno(p_end) <= eNo) {
    p_end += *p_end;
  }

  if (p_end > p_start) {
    uint8_t* endp = getListEnd();
    size_t tail_bytes = (size_t)(endp - p_end) + 1U;
    size_t del_bytes = (size_t)(p_end - p_start);
    memmove(p_start, p_end, tail_bytes);
    memset(p_start + tail_bytes, 0, del_bytes);
    list_end = endp - del_bytes;
  }
  clp = listbuf;
}

// RENUM コマンド: 行番号の振り直しと GOTO / GOSUB 飛び先行番号の自動追従更新
// 【バグ修正】: 行ヘッダ(長さ1B+行番号2B)をスキップし、本文 `lp + 3` から境界付き走査を実施
static void irenum(void) {
  clearLineCache();
  uint16_t startLineNo = 10;
  uint16_t increase = 10;

  if (*cip == I_NUM) {
    startLineNo = read_u16_le(cip + 1);
    cip += 3;
    if (*cip == I_COMMA) {
      cip++;
      if (*cip == I_NUM) {
        increase = read_u16_le(cip + 1);
        cip += 3;
      } else {
        err = ERR_SYNTAX;
        return;
      }
    }
  }

  uint16_t total = countLines();
  if (total == 0U) return;
  uint16_t cnt = (uint16_t)(total - 1U);
  if (startLineNo == 0U || increase == 0U ||
      (uint32_t)startLineNo + (uint32_t)increase * (uint32_t)cnt > 32767UL) {
    err = ERR_VALUE;
    return;
  }

  // 第1パス: プログラム中の GOTO / GOSUB 定数飛び先行番号を新行番号へ書き換え
  for (uint8_t* lp = listbuf; *lp; lp += *lp) {
    uint16_t len = *lp;
    if (len < 4U) break;
    uint8_t* ptr = lp + 3;
    uint16_t body_len = (uint16_t)(len - 3U);
    uint16_t i = 0;

    while (i < body_len) {
      switch (ptr[i]) {
        case I_GOTO:
        case I_GOSUB:
          i++;
          if ((uint16_t)(i + 2U) < body_len && ptr[i] == I_NUM) {
            uint16_t num = read_u16_le(&ptr[i + 1]);
            uint16_t idx = getlineIndex(num);
            if (idx != 32767U) {
              uint16_t newnum = (uint16_t)(startLineNo + increase * idx);
              write_u16_le(&ptr[i + 1], newnum);
            }
            i += 3U;
            continue;
          }
          break;
        case I_STR:
          if ((uint16_t)(i + 1U) >= body_len) {
            i = body_len;
          } else {
            i = (uint16_t)(i + 2U + ptr[i + 1]);
          }
          break;
        case I_REM:
        case I_SQUOT:
          i = body_len;
          break;
        case I_NUM:
        case I_HEXNUM:
        case I_BINNUM:
          i += 3U;
          break;
        case I_VAR:
        case I_VAR_EXT:
          i += 2U;
          break;
        default:
          i++;
          break;
      }
    }
  }

  // 第2パス: 各行ヘッダの行番号自体を新行番号へ更新
  uint16_t index = 0;
  for (uint8_t* lp = listbuf; *lp; lp += *lp) {
    uint16_t newnum = (uint16_t)(startLineNo + increase * index);
    write_u16_le(lp + 1, newnum);
    index++;
  }
  clp = listbuf;
  clearLineCache();
}

// 1行分の中間コード列 (行番号の後ろ `lp + 3` から) を人間可読テキストへ逆変換して出力
static void putlist(const uint8_t* ip, uint8_t devno = CDEV_SCREEN) {
  while (*ip != I_EOL) {
    if (*ip < SIZE_KWTBL) {
      // 予約語・演算子トークン
      uint8_t cur = *ip;
      uint8_t nxt = ip[1];
      c_puts(kwtbl[cur], devno);
      if (nxt != I_COLON) {
        if (((!kNsaSet.test(cur) || kSfSet.test(nxt)) && cur != I_COLON && cur != I_SQUOT) ||
            (cur == I_CLOSE && nxt != I_COLON && nxt != I_EOL && !kNsbSet.test(nxt))) {
          c_putch(' ', devno);
        }
      }
      if (cur == I_REM || cur == I_SQUOT) {
        ip++;
        uint8_t clen = *ip++;
        while (clen--) {
          c_putch(*ip++, devno);
        }
        return;
      }
      ip++;
    } else if (*ip == I_NUM) {
      // 10進定数 (0x8000 = 32768 も符号なし出力により "-32768" が "--32768" に化けるのを防止)
      ip++;
      putunum(read_u16_le(ip), devno);
      ip += 2;
      if (!kNsbSet.test(*ip)) c_putch(' ', devno);
    } else if (*ip == I_HEXNUM) {
      // 16進定数
      ip++;
      c_putch('$', devno);
      putHexnum((int16_t)read_u16_le(ip), 2, devno);
      ip += 2;
      if (!kNsbSet.test(*ip)) c_putch(' ', devno);
    } else if (*ip == I_BINNUM) {
      // 2進定数
      ip++;
      c_putch('`', devno);
      if (ip[1]) {
        putBinnum((int16_t)read_u16_le(ip), 16, devno);
      } else {
        putBinnum((int16_t)ip[0], 8, devno);
      }
      ip += 2;
      if (!kNsbSet.test(*ip)) c_putch(' ', devno);
    } else if (*ip == I_VAR || *ip == I_VAR_EXT) {
      // 変数名 (A～Z, A0～Z9)
      uint8_t op = *ip++;
      uint16_t var_code = decodeVarIndex(op, *ip++);
      putVarName(var_code, devno);
      if (!kNsbSet.test(*ip)) c_putch(' ', devno);
    } else if (*ip == I_STR) {
      // 文字列リテラル (内部に '"' を含む場合はシングルクォート括りで出力)
      char quote = '"';
      ip++;
      uint8_t slen = *ip;
      for (uint8_t i = slen; i > 0U; i--) {
        if (ip[i] == '"') {
          quote = '\'';
          break;
        }
      }
      c_putch((uint8_t)quote, devno);
      slen = *ip++;
      while (slen--) {
        c_putch(*ip++, devno);
      }
      c_putch((uint8_t)quote, devno);
      if (*ip == I_VAR || *ip == I_VAR_EXT || *ip == I_ELSE) {
        c_putch(' ', devno);
      }
    } else {
      err = ERR_SYS;
      return;
    }
  }
}

// プログラム・変数の初期化 (mode 0: 全消去, 1: プログラムのみ消去, 2: 変数・配列のみ消去)
static void inew(uint8_t mode = 0) {
  prevPressKey = 0;
  if (mode == 0U || mode == 2U) {
    memset(var, 0, sizeof(var));
    memset(arr, 0, sizeof(arr));
  }
  if (mode != 2U) {
    clearLineCache();
    gstki = 0;
    lstki = 0;
    memset(listbuf, 0, sizeof(listbuf));
    clp = listbuf;
    list_end = listbuf;
  }
}

// ----------------------------------------------------------------------------
// スクリーンエディタ連携用 公開API群 (`tinybasic.h` 外部リンケージ)
// ----------------------------------------------------------------------------

// VRAM行先頭から行番号を読み取る内部共通ヘルパー
static int16_t parseVramLineNo(const uint8_t* ptr, int16_t max_cols) {
  if (!ptr || max_cols <= 0) return -1;
  uint32_t n = 0;
  int16_t col = 0;
  while (col < max_cols && tb_isdigit(*ptr)) {
    n = n * 10UL + (uint32_t)(*ptr - '0');
    if (n > 32767UL) {
      n = 0;
      break;
    }
    ptr++;
    col++;
  }
  return (n == 0UL) ? -1 : (int16_t)n;
}

int16_t getTopLineNum(void) {
  return parseVramLineNo(tb_hal_get_vram(0), tb_hal_get_cwidth());
}

int16_t getBottomLineNum(void) {
  int16_t w = tb_hal_get_cwidth();
  int16_t h = tb_hal_get_cheight();
  if (w <= 0 || h <= 0) return -1;
  return parseVramLineNo(tb_hal_get_vram((uint16_t)(w * (h - 1))), w);
}

int16_t getPrevLineNo(int16_t lineno) {
  uint8_t* prv_lp = NULL;
  for (uint8_t* lp = listbuf; *lp && getlineno(lp) < lineno; lp += *lp) {
    prv_lp = lp;
  }
  return prv_lp ? getlineno(prv_lp) : -1;
}

int16_t getNextLineNo(int16_t lineno) {
  uint8_t* lp = getlp(lineno);
  if (*lp && lineno == getlineno(lp)) {
    lp += *lp;
    return getlineno(lp);
  }
  return -1;
}

char* getLineStr(int16_t lineno) {
  uint8_t* lp = getlp(lineno);
  if (!*lp || lineno != getlineno(lp)) return NULL;

  cleartbuf();
  putnum(lineno, 0, CDEV_MEMORY);
  c_putch(' ', CDEV_MEMORY);
  putlist(lp + 3, CDEV_MEMORY);
  c_putch(0, CDEV_MEMORY);
  return tbuf;
}

// ============================================================================
// セクション5: 高速数式評価エンジン (Precedence Climbing + レジスタ直結評価)
// ============================================================================

// コマンド引数取得ヘルパー群 (範囲検証および後続カンマ検証付き)
static inline uint8_t getParam(int16_t& prm, int16_t v_min, int16_t v_max, uint8_t flgCmma) {
  prm = iexp();
  if (!err && (prm < v_min || prm > v_max)) {
    err = ERR_VALUE;
  } else if (!err && flgCmma && *cip++ != I_COMMA) {
    err = ERR_SYNTAX;
  }
  return err;
}

static inline uint8_t getParam(uint16_t& prm, uint8_t flgCmma) {
  prm = (uint16_t)iexp();
  if (!err && flgCmma && *cip++ != I_COMMA) {
    err = ERR_SYNTAX;
  }
  return err;
}

static inline uint8_t getParam(int16_t& prm, uint8_t flgCmma) {
  prm = iexp();
  if (!err && flgCmma && *cip++ != I_COMMA) {
    err = ERR_SYNTAX;
  }
  return err;
}

static inline uint8_t getParam(int32_t& prm, uint8_t flgCmma) {
  prm = iexp();
  if (!err && flgCmma && *cip++ != I_COMMA) {
    err = ERR_SYNTAX;
  }
  return err;
}

// 関数呼び出しの開き括弧 '(' 検査
static TB_ALWAYS_INLINE uint8_t checkOpen(void) {
  if (*cip != I_OPEN) {
    err = ERR_PAREN;
  } else {
    cip++;
  }
  return err;
}

// 関数呼び出しの閉じ括弧 ')' 検査
static TB_ALWAYS_INLINE uint8_t checkClose(void) {
  if (*cip != I_CLOSE) {
    err = ERR_PAREN;
  } else {
    cip++;
  }
  return err;
}

// 単一括弧引数 `(式)` の評価
static int16_t getparam(void) {
  int16_t value;
  if (checkOpen()) return 0;
  if (getParam(value, 0)) return 0;
  if (checkClose()) return 0;
  return value;
}

// ivalue() から呼び出される組み込み関数の前方宣言
static int16_t ipeek(void);
static int16_t ivpeek(void);
static int16_t igpeek(void);
static int16_t iginp(void);
static int16_t imap(void);
static int16_t iasc(void);
static int16_t iRGB(void);
static int16_t ilen(uint8_t flgZen = 0);
static int16_t itick(void);
static int16_t iinkey(void);
static int16_t ii2cw(void);
static int16_t ii2cr(void);
static int16_t ishiftIn(void);
static int16_t ipulseIn(void);
static int16_t igets(void);
static int16_t ikfont(void);
static int16_t izen(void);
static int16_t istrcmp(void);
static int16_t ieepread(uint16_t adr);

// 式評価の再帰深度 RAII ガード (スタック破壊防止・あらゆる早期returnで確実に復元)
struct ExprDepthGuard {
  bool ok;
  TB_ALWAYS_INLINE ExprDepthGuard() {
    if (TB_UNLIKELY(expr_depth >= MAX_EXPR_DEPTH)) {
      err = ERR_SYS;
      ok = false;
    } else {
      expr_depth++;
      ok = true;
    }
  }
  TB_ALWAYS_INLINE ~ExprDepthGuard() {
    if (ok) expr_depth--;
  }
};

// ----------------------------------------------------------------------------
// 構文木の葉ノード評価 (単項演算子・括弧式・組み込み関数・システム定数)
// 連続する定数トークン群 (ピン番号・仮想アドレス・GPIOモード・方向・論理値) は
// 区間演算と小規模定数テーブルへ集約し、ジャンプテーブルのFlash消費を圧縮しています。
// ----------------------------------------------------------------------------
static int16_t ivalue(void) {
  int16_t value = 0;
  uint8_t op = *cip++;

  switch (op) {
    // 整数リテラル (10進 / 16進 / 2進)
    case I_NUM:
    case I_HEXNUM:
    case I_BINNUM:
      value = (int16_t)read_u16_le(cip);
      cip += 2;
      break;

    // 単項演算子 (+, -, !, ~): 深ネスト連打によるスタック枯渇をガード
    case I_PLUS:
    case I_MINUS:
    case I_LNOT:
    case I_BITREV: {
      ExprDepthGuard guard;
      if (TB_UNLIKELY(!guard.ok)) return 0;
      int16_t inner = ivalue();
      if (err) return 0;
      if (op == I_MINUS) {
        value = (int16_t)(0U - (uint16_t)inner);
      } else if (op == I_LNOT) {
        value = !inner;
      } else if (op == I_BITREV) {
        value = (int16_t)(~((uint16_t)inner));
      } else {
        value = inner;
      }
      break;
    }

    // 変数参照 (境界保護付き)
    case I_VAR:
    case I_VAR_EXT: {
      uint16_t vidx = decodeVarIndex(op, *cip++);
      if (TB_UNLIKELY(vidx >= SIZE_VAR)) {
        err = ERR_SOR;
      } else {
        value = var[vidx];
      }
      break;
    }

    // 括弧付き部分式
    case I_OPEN:
      value = iexp();
      if (!err && *cip++ != I_CLOSE) {
        err = ERR_PAREN;
      }
      break;

    // 配列要素参照 `@(式)`
    case I_ARRAY:
      value = getparam();
      if (!err) {
        if ((uint16_t)value >= SIZE_ARRY) {
          err = ERR_SOR;
        } else {
          value = arr[value];
        }
      }
      break;

    // 組み込み数値関数群
    case I_RND:
      value = getparam();
      if (!err) {
        if (value < 0) {
          err = ERR_VALUE;
        } else {
          value = tb_hal_random(value);
        }
      }
      break;

    case I_ABS:
      value = getparam();
      if (value == -32768) {
        err = ERR_VOF;
      }
      if (!err && value < 0) {
        value = (int16_t)(-value);
      }
      break;

    case I_FREE:
      if (!checkOpen() && !checkClose()) {
        value = getsize();
      }
      break;

    case I_INKEY:
      if (!checkOpen() && !checkClose()) {
        value = iinkey();
      }
      break;

    case I_VPEEK:   value = ivpeek();   break;
    case I_GPEEK:   value = igpeek();   break;
    case I_GINP:    value = iginp();    break;
    case I_MAP:     value = imap();     break;
    case I_ASC:     value = iasc();     break;
    case I_RGB:     value = iRGB();     break;
    case I_BYTE:    value = ilen(0);    break;
    case I_LEN:     value = ilen(1);    break;
    case I_TICK:    value = itick();    break;
    case I_PEEK:    value = ipeek();    break;
    case I_I2CW:    value = ii2cw();    break;
    case I_I2CR:    value = ii2cr();    break;
    case I_SHIFTIN: value = ishiftIn(); break;
    case I_PULSEIN: value = ipulseIn(); break;
    case I_GETS:    value = igets();    break;
    case I_KFONT:   value = ikfont();   break;
    case I_ZEN:     value = izen();     break;
    case I_STRCMP:  value = istrcmp();  break;

    // ハードウェア入力関数
    case I_DIN:
      if (!checkOpen() && !getParam(value, 0, TB_MAX_PIN_NO, 0) && !checkClose()) {
        value = tb_hal_gpio_read((uint8_t)value, &err);
      }
      break;

    case I_ANA:
      if (!checkOpen() && !getParam(value, 0, TB_MAX_PIN_NO, 0) && !checkClose()) {
        value = tb_hal_adc_read((uint8_t)value);
      }
      break;

    case I_EEPREAD:
      value = getparam();
      if (!err) {
        value = ieepread((uint16_t)value);
      }
      break;

    case I_SREAD:
      if (!checkOpen() && !checkClose()) {
        value = tb_hal_serial_read();
      }
      break;

    case I_SREADY:
      if (!checkOpen() && !checkClose()) {
        value = tb_hal_serial_available();
      }
      break;

    // 画面サイズ動取得定数・ビット順定数
    case I_CW:  value = tb_hal_get_cwidth();  break;
    case I_CH:  value = tb_hal_get_cheight(); break;
    case I_GW:  value = tb_hal_get_gwidth();  break;
    case I_GH:  value = tb_hal_get_gheight(); break;
    case I_LSB: value = TB_CONST_LSB;         break;
    case I_MSB: value = TB_CONST_MSB;         break;

    default:
      // 連続配置されたシステム定数群を区間判定で省メモリ解決
      if (op >= I_PA0 && op <= I_PC15) {
        return (int16_t)(op - I_PA0);
      }
      if (op >= I_HIGH && op <= I_OFF) {
        // I_HIGH(1), I_LOW(0), I_ON(1), I_OFF(0)
        return (int16_t)(((op - I_HIGH) & 1U) ^ 1U);
      }
      if (op >= I_MEM && op <= I_MPRG2) {
        static const uint16_t vmem_tbl[8] = {
            V_MEM_TOP, V_VRAM_TOP, V_VAR_TOP, V_ARRAY_TOP,
            V_PRG_TOP, V_FNT_TOP,  V_GRAM_TOP, V_PRG2_TOP};
        return (int16_t)vmem_tbl[op - I_MEM];
      }
      if (op >= I_UP && op <= I_LEFT) {
        return (int16_t)(op - I_UP);
      }
      if (op >= I_OUTPUT_OPEN_DRAIN && op <= I_PWM) {
        static const uint8_t pm_tbl[7] = {
            TB_PM_OUTPUT_OD,    TB_PM_OUTPUT,       TB_PM_INPUT_PULLUP,
            TB_PM_INPUT_PULLDOWN, TB_PM_INPUT_ANALOG, TB_PM_INPUT,
            TB_PM_PWM};
        return (int16_t)pm_tbl[op - I_OUTPUT_OPEN_DRAIN];
      }
      cip--;
      err = ERR_SYNTAX;
      break;
  }
  return value;
}

// 最頻出オペランド (変数・数値定数・配列 `@(変数)` / `@(定数)`) のインライン直接取得
static TB_ALWAYS_INLINE int16_t fast_atom(void) {
  uint8_t op = *cip;
  if (op == I_VAR) {
    uint8_t vidx = cip[1];
    cip += 2;
    if (TB_UNLIKELY(vidx >= SIZE_VAR)) {
      err = ERR_SOR;
      return 0;
    }
    return var[vidx];
  }
  if (is_num_token(op)) {
    int16_t v = (int16_t)read_u16_le(cip + 1);
    cip += 3;
    return v;
  }
  if (op == I_VAR_EXT) {
    uint16_t vidx = (uint16_t)(256U + cip[1]);
    cip += 2;
    if (TB_UNLIKELY(vidx >= SIZE_VAR)) {
      err = ERR_SOR;
      return 0;
    }
    return var[vidx];
  }
  if (op == I_ARRAY && cip[1] == I_OPEN) {
    uint8_t idx_op = cip[2];
    if ((idx_op == I_VAR || idx_op == I_VAR_EXT) && cip[4] == I_CLOSE) {
      uint16_t vidx = decodeVarIndex(idx_op, cip[3]);
      if (TB_LIKELY(vidx < SIZE_VAR)) {
        int16_t idx = var[vidx];
        cip += 5;
        if (TB_UNLIKELY((uint16_t)idx >= SIZE_ARRY)) {
          err = ERR_SOR;
          return 0;
        }
        return arr[idx];
      }
    } else if (is_num_token(idx_op) && cip[5] == I_CLOSE) {
      int16_t idx = (int16_t)read_u16_le(cip + 3);
      cip += 6;
      if (TB_UNLIKELY((uint16_t)idx >= SIZE_ARRY)) {
        err = ERR_SOR;
        return 0;
      }
      return arr[idx];
    }
  }
  return ivalue();
}

// 優先順位上昇法 (Precedence Climbing) による2項演算の右辺結合ループ
static int16_t eval_rhs(int16_t lhs, uint8_t min_prec) {
  while (1) {
    uint8_t op = *cip;
    uint8_t prec = get_op_prec(op);
    if (prec < min_prec) break;
    cip++;

    int16_t rhs = fast_atom();
    if (err) return -1;

    uint8_t next_prec = get_op_prec(*cip);
    if (next_prec > prec) {
      rhs = eval_rhs(rhs, (uint8_t)(prec + 1U));
      if (err) return -1;
    }

    switch (op) {
      case I_PLUS:   lhs = (int16_t)((uint16_t)lhs + (uint16_t)rhs); break;
      case I_MINUS:  lhs = (int16_t)((uint16_t)lhs - (uint16_t)rhs); break;
      case I_MUL:    lhs = (int16_t)((uint16_t)lhs * (uint16_t)rhs); break;
      case I_DIV:
        if (TB_UNLIKELY(rhs == 0)) { err = ERR_DIVBY0; return -1; }
        if (TB_UNLIKELY(lhs == -32768 && rhs == -1)) { err = ERR_VOF; return -1; }
        lhs = (int16_t)(lhs / rhs);
        break;
      case I_DIVR:
        if (TB_UNLIKELY(rhs == 0)) { err = ERR_DIVBY0; return -1; }
        if (TB_UNLIKELY(lhs == -32768 && rhs == -1)) { err = ERR_VOF; return -1; }
        lhs = (int16_t)(lhs % rhs);
        break;
      case I_LSHIFT:
        lhs = ((uint16_t)rhs >= 16U) ? 0 : (int16_t)(((uint16_t)lhs) << rhs);
        break;
      case I_RSHIFT:
        lhs = ((uint16_t)rhs >= 16U) ? 0 : (int16_t)(((uint16_t)lhs) >> rhs);
        break;
      case I_AND:    lhs = (int16_t)(((uint16_t)lhs) & ((uint16_t)rhs)); break;
      case I_OR:     lhs = (int16_t)(((uint16_t)lhs) | ((uint16_t)rhs)); break;
      case I_XOR:    lhs = (int16_t)(((uint16_t)lhs) ^ ((uint16_t)rhs)); break;
      case I_EQ:     lhs = (lhs == rhs); break;
      case I_NEQ:
      case I_NEQ2:
      case I_SHARP:  lhs = (lhs != rhs); break;
      case I_LT:     lhs = (lhs < rhs);  break;
      case I_LTE:    lhs = (lhs <= rhs); break;
      case I_GT:     lhs = (lhs > rhs);  break;
      case I_GTE:    lhs = (lhs >= rhs); break;
      case I_LAND:   lhs = (lhs && rhs); break;
      case I_LOR:    lhs = (lhs || rhs); break;
      default:       break;
    }
  }
  return lhs;
}

// 数式評価エントリポイント (単一項の場合は関数コールなしで即座に値を返却)
static int16_t iexp(void) {
  ExprDepthGuard guard;
  if (TB_UNLIKELY(!guard.ok)) return -1;
  int16_t lhs = fast_atom();
  if (err) return -1;
  if (get_op_prec(*cip) == 0U) return lhs;
  return eval_rhs(lhs, 1);
}

// ============================================================================
// セクション6: 変数・配列・メモリ操作・文字列関数・標準入出力ハンドラ
// ============================================================================

// 変数への代入処理 (`A = 式` または `A = "文字列"`)
static void ivar(void) {
  uint8_t op = *(cip - 1);
  uint16_t index = decodeVarIndex(op, *cip++);
  if (TB_UNLIKELY(index >= SIZE_VAR)) {
    err = ERR_SOR;
    return;
  }
  if (TB_UNLIKELY(*cip != I_EQ)) {
    err = ERR_VWOEQ;
    return;
  }
  cip++;

  // 文字列リテラルの仮想アドレス代入 (プログラム領域内のみ許可しダイレクトモードのゴミ参照を防止)
  if (TB_UNLIKELY(*cip == I_STR)) {
    cip++;
    if (cip < listbuf || cip >= (listbuf + SIZE_LIST)) {
      err = ERR_COM;
      return;
    }
    var[index] = (int16_t)((uintptr_t)cip - (uintptr_t)listbuf + (uintptr_t)V_PRG_TOP);
    cip += *cip + 1;
    return;
  }

  int16_t value = iexp();
  if (!err) {
    var[index] = value;
  }
}

// 配列要素への代入処理 (`@(idx) = 式 [, 式2, ...]`)
static void iarray(void) {
  int16_t index = getparam();
  if (err) return;
  if (TB_UNLIKELY((uint16_t)index >= SIZE_ARRY)) {
    err = ERR_SOR;
    return;
  }
  if (TB_UNLIKELY(*cip != I_EQ)) {
    err = ERR_VWOEQ;
    return;
  }

  do {
    cip++;
    int16_t value;
    if (TB_UNLIKELY(*cip == I_STR)) {
      cip++;
      if (cip < listbuf || cip >= (listbuf + SIZE_LIST)) {
        err = ERR_COM;
        return;
      }
      value = (int16_t)((uintptr_t)cip - (uintptr_t)listbuf + (uintptr_t)V_PRG_TOP);
      cip += *cip + 1;
    } else {
      value = iexp();
      if (err) return;
    }
    if (TB_UNLIKELY((uint16_t)index >= SIZE_ARRY)) {
      err = ERR_SOR;
      return;
    }
    arr[index++] = value;
  } while (*cip == I_COMMA);
}

// LET コマンド
static void ilet(void) {
  switch (*cip) {
    case I_VAR:
    case I_VAR_EXT:
      cip++;
      ivar();
      break;
    case I_ARRAY:
      cip++;
      iarray();
      break;
    default:
      err = ERR_LETWOV;
      break;
  }
}

// INPUT コマンド (`INPUT ["プロンプト",] 変数|@(添字) [, オーバーフロー時既定値]`)
static void iinput(void) {
  int16_t value;
  int16_t index;
  uint8_t prompt = 1;
  int16_t ofvalue = 0;
  uint8_t flgofset = 0;

  tb_hal_show_curs(1);

  if (*cip == I_STR) {
    cip++;
    uint8_t slen = *cip++;
    while (slen--) {
      c_putch(*cip++);
    }
    prompt = 0;
    if (*cip != I_COMMA) {
      err = ERR_SYNTAX;
      goto DONE;
    }
    cip++;
  }

  {
    uint8_t in_op = *cip++;
    switch (in_op) {
      case I_VAR:
      case I_VAR_EXT: {
        index = (int16_t)decodeVarIndex(in_op, *cip++);
        if (index >= SIZE_VAR) {
          err = ERR_SOR;
          goto DONE;
        }
        if (*cip == I_COMMA) {
          cip++;
          ofvalue = iexp();
          if (err) goto DONE;
          flgofset = 1;
        }
        if (prompt) {
          putVarName((uint16_t)index);
          c_putch(':');
        }
        value = getnum();
        if (err) {
          if (err == ERR_VOF && flgofset) {
            err = ERR_OK;
            value = ofvalue;
          } else {
            goto DONE;
          }
        }
        var[index] = value;
        break;
      }

      case I_ARRAY:
        index = getparam();
        if (err) goto DONE;
        if ((uint16_t)index >= SIZE_ARRY) {
          err = ERR_SOR;
          goto DONE;
        }
        if (*cip == I_COMMA) {
          cip++;
          ofvalue = iexp();
          if (err) goto DONE;
          flgofset = 1;
        }
        if (prompt) {
          c_puts("@(");
          putnum(index, 0);
          c_puts("):");
        }
        value = getnum();
        if (err) {
          if (err == ERR_VOF && flgofset) {
            err = ERR_OK;
            value = ofvalue;
          } else {
            goto DONE;
          }
        }
        arr[index] = value;
        break;

      default:
        err = ERR_SYNTAX;
        goto DONE;
    }
  }
DONE:
  tb_hal_show_curs(0);
}

// POKE コマンド (`POKE 仮想アドレス, データ [, データ2, ...]`: ROM領域への誤書込・領域外防御付き)
static void ipoke(void) {
  int16_t vadr_i = iexp();
  if (err) return;
  if (vadr_i < 0) {
    err = ERR_VALUE;
    return;
  }
  if (*cip != I_COMMA) {
    err = ERR_SYNTAX;
    return;
  }

  uint32_t uv = (uint32_t)(uint16_t)vadr_i;
  bool touched_prg = false;
  do {
    if (uv > 0xFFFFUL) {
      err = ERR_RANGE;
      break;
    }
    uint8_t* adr = v2realRange((uint16_t)uv, 1, true);
    if (!adr) {
      err = ERR_RANGE;
      break;
    }
    cip++;
    int16_t value = iexp();
    if (err) break;
    *adr = (uint8_t)value;
    if (isVprgAddr((uint16_t)uv)) touched_prg = true;
    uv++;
  } while (*cip == I_COMMA);

  if (touched_prg) {
    invalidateProgramCache();
  }
}

// PEEK(仮想アドレス) 関数
static int16_t ipeek(void) {
  int16_t vadr;
  if (checkOpen()) return 0;
  if (getParam(vadr, 0)) return 0;
  if (checkClose()) return 0;
  uint8_t* radr = v2realAddr((uint16_t)vadr);
  if (!radr) {
    err = ERR_RANGE;
    return 0;
  }
  return (int16_t)(*radr);
}

// VPEEK(x, y) 関数: テキスト画面上の文字コード取得
static int16_t ivpeek(void) {
  int16_t x, y;
  if (checkOpen()) return 0;
  if (getParam(x, 1)) return 0;
  if (getParam(y, 0)) return 0;
  if (checkClose()) return 0;
  return tb_hal_vpeek(x, y);
}

// HEX$(数値 [, 桁数]) 文字列出力関数
static void ihex(uint8_t devno = CDEV_SCREEN) {
  int16_t value;
  int16_t d = 0;
  if (checkOpen()) return;
  if (getParam(value, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(d, 0, 4, 0)) return;
  }
  if (checkClose()) return;
  putHexnum(value, (uint8_t)d, devno);
}

// BIN$(数値 [, 桁数]) 文字列出力関数
static void ibin(uint8_t devno = CDEV_SCREEN) {
  int16_t value;
  int16_t d = 0;
  if (checkOpen()) return;
  if (getParam(value, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(d, 0, 16, 0)) return;
  }
  if (checkClose()) return;
  putBinnum(value, (uint8_t)d, devno);
}

// CHR$(コード1 [, コード2, ...]) 文字列出力関数 (Shift-JIS 2バイト全角コード対応)
static void ichr(uint8_t devno = CDEV_SCREEN) {
  uint16_t value;
  if (checkOpen()) return;
  for (;;) {
    if (getParam(value, 0)) return;
    if (value <= 0x00FFU) {
      c_putch((uint8_t)value, devno);
    } else {
      c_putch((uint8_t)(value >> 8), devno);
      c_putch((uint8_t)(value & 0xFFU), devno);
    }
    if (*cip == I_COMMA) {
      cip++;
      continue;
    }
    break;
  }
  checkClose();
}

// DMP$(数値 [, 小数部桁数 [, 整数部桁数]]) 固定小数点フォーマット出力関数
static void idmp(uint8_t devno = CDEV_SCREEN) {
  int32_t value;
  int16_t n = 2;
  int16_t dn = 0;
  uint32_t base = 1;

  if (checkOpen()) return;
  if (getParam(value, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(n, 0, 4, 0)) return;
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(dn, -6, 6, 0)) return;
    }
  }
  if (checkClose()) return;

  for (int16_t i = 0; i < n; i++) {
    base *= 10UL;
  }
  uint8_t neg = (value < 0) ? 1U : 0U;
  uint32_t uval = neg ? (uint32_t)(-value) : (uint32_t)value;
  uint16_t u1 = (uint16_t)(uval / base);
  uint16_t u2 = (uint16_t)(uval % base);

  // 負の 0.xx を含むすべての符号＋パディング位置を統一出力
  char pad = ' ';
  int16_t width = dn;
  if (width < 0) {
    width = (int16_t)(-width);
    pad = '0';
  }
  char int_buf[8];
  uint8_t dig = 6;
  int_buf[6] = '\0';
  uint16_t t = u1;
  do {
    int_buf[--dig] = (char)((t % 10U) + '0');
    t /= 10U;
  } while (t > 0U);
  uint8_t num_len = (uint8_t)(6U - dig);
  int16_t pad_cnt = (width > (int16_t)(num_len + neg)) ? (int16_t)(width - (int16_t)(num_len + neg)) : 0;

  char out_buf[16];
  uint8_t pos = 0;
  if (neg && pad == '0') {
    out_buf[pos++] = '-';
    for (int16_t i = 0; i < pad_cnt; ++i) out_buf[pos++] = '0';
  } else {
    for (int16_t i = 0; i < pad_cnt; ++i) out_buf[pos++] = pad;
    if (neg) out_buf[pos++] = '-';
  }
  memcpy(&out_buf[pos], &int_buf[dig], num_len);
  pos = (uint8_t)(pos + num_len);
  out_buf[pos] = '\0';
  c_puts(out_buf, devno);

  if (n > 0) {
    c_putch('.', devno);
    putnum((int16_t)u2, (int16_t)(-n), devno);
  }
}

// 文字列引数（リテラル・変数参照・配列参照）の先頭ポインタとバイト長を解決する共通ヘルパー
// 【脆弱性対策】: 長さバイト *p が仮想領域の残り容量を超過する場合に ERR_RANGE で遮断
static uint8_t getStrParam(uint8_t*& str_ptr, int16_t& str_len) {
  if (*cip == I_STR) {
    cip++;
    str_len = *cip++;
    str_ptr = cip;
    cip += str_len;
    return 0;
  }
  uint16_t vadr;
  if (*cip == I_VAR || *cip == I_VAR_EXT) {
    uint8_t op = *cip++;
    uint16_t vidx = decodeVarIndex(op, *cip++);
    if (vidx >= SIZE_VAR) {
      err = ERR_SOR;
      return 1;
    }
    vadr = (uint16_t)var[vidx];
  } else if (*cip == I_ARRAY) {
    cip++;
    int16_t index = getparam();
    if (err) return 1;
    if ((uint16_t)index >= SIZE_ARRY) {
      err = ERR_SOR;
      return 1;
    }
    vadr = (uint16_t)arr[index];
  } else {
    err = ERR_SYNTAX;
    return 1;
  }
  uint16_t avail = 0;
  uint8_t* p = v2realRange(vadr, 1, false, &avail);
  if (!p) {
    err = ERR_RANGE;
    return 1;
  }
  uint8_t slen = *p;
  if ((uint16_t)(1U + slen) > avail) {
    err = ERR_RANGE;
    return 1;
  }
  str_len = (int16_t)slen;
  str_ptr = p + 1;
  return 0;
}

// STR$(文字列 [, 開始文字位置, 文字数]) 部分文字列参照出力 (Shift-JIS 全角文字単位対応)
static void istrref(uint8_t devno = CDEV_SCREEN) {
  int16_t len;
  uint8_t* ptr;

  if (checkOpen()) return;
  if (getStrParam(ptr, len)) return;
  int16_t top = 1;
  int16_t n = len;
  uint8_t has_slice = 0;
  if (*cip == I_COMMA) {
    cip++;
    has_slice = 1;
    if (getParam(top, 1, len, 1)) return;
    if (getParam(n, 1, (int16_t)(len - top + 1), 0)) return;
  }
  if (checkClose()) return;

  if (len == 0 && !has_slice) return;

  int16_t i;
  int16_t wtop = 1;
  for (i = 0; i < len; i++) {
    if (wtop == top) break;
    if (tb_is_zenkaku(ptr[i]) && (i + 1) < len) i++;
    wtop++;
  }
  if (wtop == top && i < len) {
    top = (int16_t)(i + 1);
  } else {
    err = ERR_VALUE;
    return;
  }

  int16_t cnt = 0;
  for (int16_t pos = (int16_t)(top - 1); pos < len; pos++) {
    if (cnt == n) break;
    c_putch(ptr[pos], devno);
    if (tb_is_zenkaku(ptr[pos]) && (pos + 1) < len) {
      pos++;
      c_putch(ptr[pos], devno);
    }
    cnt++;
  }
}

// LEN(文字列) / BYTE(文字列) 関数 (flgZen=1 で全角を1文字カウント、0 でバイト数カウント)
static int16_t ilen(uint8_t flgZen) {
  int16_t len = 0;
  uint8_t* str;
  if (checkOpen()) return 0;
  if (getStrParam(str, len)) return 0;
  if (checkClose()) return 0;

  if (!flgZen) return len;

  int16_t wlen = 0;
  int16_t pos = 0;
  while (pos < len) {
    if (tb_is_zenkaku(str[pos]) && (pos + 1) < len) {
      pos++;
    }
    wlen++;
    pos++;
  }
  return wlen;
}

// ASC(文字列 [, 文字位置]) 文字コード取得関数 (Shift-JIS 全角2バイトコード対応)
static int16_t iasc(void) {
  uint16_t value = 0;
  int16_t len;
  int16_t pos = 1;
  uint8_t* str;

  if (checkOpen()) return 0;
  if (getStrParam(str, len)) return 0;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(pos, 1, len, 0)) return 0;
  }

  int16_t tmpPos = 0;
  int16_t i;
  for (i = 0; i < len; i++) {
    if (pos == tmpPos + 1) break;
    if (tb_is_zenkaku(str[i]) && (i + 1) < len) i++;
    tmpPos++;
  }
  if (pos == tmpPos + 1 && i < len) {
    value = str[i];
    if (tb_is_zenkaku(str[i]) && (i + 1) < len) {
      value = (uint16_t)((value << 8) + str[i + 1]);
    }
  }
  checkClose();
  return (int16_t)value;
}

// STRCMP(文字列1, 文字列2 [, 比較バイト長]) 関数 (一致: 1, 不一致: 0)
static int16_t istrcmp(void) {
  int16_t len[2];
  uint8_t* str[2];
  int16_t optlen = -1;

  if (checkOpen()) return -1;
  for (uint8_t i = 0; i < 2U; i++) {
    if (getStrParam(str[i], len[i])) return -1;
    if (i == 0U) {
      if (*cip != I_COMMA) {
        err = ERR_SYNTAX;
        return -1;
      }
      cip++;
    }
  }
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(optlen, 0, 32767, 0)) return -1;
  }
  if (checkClose()) return -1;

  if (optlen == -1) {
    if (len[0] != len[1]) return 0;
    return (memcmp(str[0], str[1], (size_t)len[0]) == 0) ? 1 : 0;
  }
  if (optlen > len[0] || optlen > len[1]) return 0;
  return (memcmp(str[0], str[1], (size_t)optlen) == 0) ? 1 : 0;
}

// RGB(r, g, b) 関数: 5-6-5 ビット 16bit カラーコード変換 (Arduino非標準 B11111 マクロ非使用)
static int16_t iRGB(void) {
  int16_t r, g, b;
  if (checkOpen()) return 0;
  if (getParam(r, 0, 31, 1) || getParam(g, 0, 63, 1) || getParam(b, 0, 31, 0)) {
    return 0;
  }
  if (checkClose()) return 0;
  uint16_t rc = (uint16_t)(((r & 0x1F) << 11) | ((g & 0x3F) << 5) | (b & 0x1F));
  return (int16_t)rc;
}

// MAP(値, 入力下限, 入力上限, 出力下限, 出力上限) スケーリング関数 (符号なし32bit演算でUB完全回避)
static int16_t imap(void) {
  int32_t value, l1, h1, l2, h2;
  if (checkOpen()) return 0;
  if (getParam(value, 1) || getParam(l1, 1) || getParam(h1, 1) ||
      getParam(l2, 1) || getParam(h2, 0)) {
    return 0;
  }
  if (checkClose()) return 0;
  if (l1 >= h1 || l2 >= h2 || value < l1 || value > h1) {
    err = ERR_VALUE;
    return 0;
  }
  uint32_t num = (uint32_t)(value - l1) * (uint32_t)(h2 - l2);
  uint32_t den = (uint32_t)(h1 - l1);
  return (int16_t)((int32_t)(num / den) + l2);
}

// Shift-JIS 文字列 str の指定位置 nPos が「分断された全角第1バイト」かどうかを判定
// (外部の tTermscreen.cpp 内の isJMS() に依存せずコア内部でポータブルに完結)
static bool isSjisLeadAt(const uint8_t* str, uint16_t nPos) {
  uint8_t state = 0;  // 0: ANK, 1: 全角第1バイト, 2: 全角第2バイト
  for (uint16_t i = 0; str[i] != '\0'; i++) {
    uint8_t c = str[i];
    if (state == 1U) {
      state = (c >= 0x40U && c <= 0xFCU && c != 0x7FU) ? 2U : 0U;
    } else {
      state = tb_is_zenkaku(c) ? 1U : 0U;
    }
    if (i == nPos) return state == 1U;
  }
  return false;
}

// GETS(格納仮想アドレス [, 最大長 [, モード [, コピー元仮想アドレス]]]) 文字列入力・領域確保関数
// 【脆弱性対策】:
//   - maxlen 上限を 255 (かつ SIZE_LINE-1) に制限し、adr[0] の uint8_t ラップ破損を防止。
//   - v2realRange() で書き込み可否 (ROM拒否) および mode=0 の終端NUL分 (+2B) を厳密検証。
//   - mode=1 コピー元の未終端オーバーリードを境界付き走査+memmove で完全防止。
static int16_t igets(void) {
  static constexpr int16_t kMaxGetsLen = ((SIZE_LINE - 1) < 255) ? (SIZE_LINE - 1) : 255;
  int16_t vadr;
  int16_t maxlen = 32;
  int16_t value = -1;
  int16_t mode = 0;
  int16_t src_vadr = -1;
  uint8_t* src_adr = NULL;
  uint16_t src_avail = 0;

  if (checkOpen()) return 0;
  if (getParam(vadr, 0, 32767, 0)) return value;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(maxlen, 1, kMaxGetsLen, 0)) return value;
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(mode, 0, 1, 0)) return value;
      if (*cip == I_COMMA) {
        cip++;
        if (getParam(src_vadr, 0, 32767, 0)) return value;
      }
    }
  }
  if (checkClose()) return value;

  // mode==0 は [長さ1B][本文maxlen B][NUL 1B] の計 maxlen+2 バイト、mode==1 は maxlen+1 バイト必要
  uint16_t need_bytes = (uint16_t)(maxlen + ((mode == 0) ? 2 : 1));
  uint8_t* adr = v2realRange((uint16_t)vadr, need_bytes, true);
  if (!adr) {
    err = ERR_RANGE;
    return 0;
  }
  if (src_vadr != -1) {
    src_adr = v2realRange((uint16_t)src_vadr, 1, false, &src_avail);
    if (!src_adr) {
      err = ERR_RANGE;
      return 0;
    }
  }

  if (mode == 0) {
    char* text = NULL;
    if (!tb_hal_edit_line(&text) || !text) {
      adr[0] = 0;
      adr[1] = '\0';
      err = ERR_CTR_C;
      newline();
      return value;
    }
    int16_t len = (int16_t)strlen(text);
    if (len > 0) {
      if (len > maxlen) len = maxlen;
      memcpy(&adr[1], text, (size_t)len);
      adr[1 + len] = '\0';
      tlimR((char*)&adr[1]);
      len = (int16_t)strlen((char*)&adr[1]);
      // 最大長切り詰めにより末尾に全角第1バイトだけが取り残された場合は安全に除去
      if (len > 0 && isSjisLeadAt(&adr[1], (uint16_t)(len - 1))) {
        adr[len] = '\0';
        len--;
      }
    }
    adr[0] = (uint8_t)len;
    adr[1 + len] = '\0';
    newline();
  } else {
    if (src_vadr == -1) {
      adr[0] = (uint8_t)maxlen;
      memset(adr + 1, 0, (size_t)maxlen);
    } else {
      uint16_t limit = ((uint16_t)maxlen < src_avail) ? (uint16_t)maxlen : src_avail;
      uint16_t copy_len = 0;
      while (copy_len < limit && src_adr[copy_len] != '\0') {
        copy_len++;
      }
      if (copy_len > 0U) {
        memmove(adr + 1, src_adr, copy_len);
      }
      adr[0] = (uint8_t)copy_len;
    }
  }
  if (isVprgAddr((uint16_t)vadr)) {
    invalidateProgramCache();
  }
  return vadr;
}

// PRINT / ? / SPRINT / GPRINT / 内部メモリ文字列評価の共通出力ハンドラ
static void iprint(uint8_t devno, uint8_t nonewln) {
  int16_t len = 0;

  while (*cip != I_COLON && *cip != I_EOL) {
    switch (*cip++) {
      case I_STR: {
        uint8_t slen = *cip++;
        while (slen--) {
          c_putch(*cip++, devno);
        }
        break;
      }
      case I_SHARP:
        len = iexp();
        if (err) return;
        break;

      case I_CHR:    ichr(devno);    break;
      case I_HEX:    ihex(devno);    break;
      case I_BIN:    ibin(devno);    break;
      case I_DMP:    idmp(devno);    break;
      case I_STRREF: istrref(devno); break;

      case I_ELSE:
        newline(devno);
        goto END_PRINT;

      default: {
        cip--;
        int16_t value = iexp();
        if (err) {
          newline();
          return;
        }
        putnum(value, len, devno);
        break;
      }
    }

    if (err) {
      newline(devno);
      return;
    }
    if (nonewln && *cip == I_COMMA) {
      return;
    }
    if (*cip == I_ELSE) {
      newline(devno);
      goto END_PRINT;
    } else if (*cip == I_COMMA || *cip == I_SEMI) {
      cip++;
      if (*cip == I_COLON || *cip == I_EOL || *cip == I_ELSE) {
        goto END_PRINT;
      }
    } else if (*cip != I_COLON && *cip != I_EOL) {
      err = ERR_SYNTAX;
      newline(devno);
      return;
    }
  }
  if (!nonewln) {
    newline(devno);
  }
END_PRINT:
  if (devno != CDEV_MEMORY) {
    tb_hal_flush(devno);
  }
}

// ============================================================================
// セクション7: 時間・画面・グラフィック・日本語・I/O・MML・RTC コマンド群
// ============================================================================

// CLT コマンド: 経過時間カウンタのリセット
static void iclt(void) {
  tick_offset = tb_hal_millis();
}

// TICK([モード]) 関数: CLT からの経過時間取得 (0: ミリ秒, 1: 秒)
static int16_t itick(void) {
  int16_t mode;
  if (cip[0] == I_OPEN && cip[1] == I_CLOSE) {
    mode = 0;
    cip += 2;
  } else {
    mode = getparam();
    if (err) return 0;
  }
  uint32_t elapsed = tb_hal_millis() - tick_offset;
  if (mode == 0) return (int16_t)(elapsed & 0x7FFFUL);
  if (mode == 1) return (int16_t)((elapsed / 1000UL) & 0x7FFFUL);
  err = ERR_VALUE;
  return 0;
}

// 中断可能な待機ヘルパー (WAIT / MML休符共通: 20ms刻みで Ctrl+C / ESC を監視)
static void waitWithBreak(uint32_t ms) {
  while (ms > 0UL) {
    uint32_t step = (ms > 20UL) ? 20UL : ms;
    tb_hal_delay_ms(step);
    ms -= step;
    if (isBreak()) return;
  }
}

// WAIT ミリ秒 コマンド
static void iwait(void) {
  int16_t tm;
  if (getParam(tm, 0, 32767, 0)) return;
  waitWithBreak((uint32_t)tm);
}

// INKEY() 関数: ノンブロッキングキー入力取得
// tb_hal_kbhit() は文字コードを消費して返すため、戻り値をそのまま返却する
static int16_t iinkey(void) {
  if (prevPressKey) {
    uint8_t k = prevPressKey;
    prevPressKey = 0;
    return (int16_t)k;
  }
  return (int16_t)tb_hal_kbhit();
}

// CLS [モード] コマンド
static void icls(void) {
  int16_t mode = 0;
  uint8_t has_mode = 0;
  if (!is_stmt_end(*cip)) {
    if (getParam(mode, 0, 1, 0)) return;
    has_mode = 1;
  }
  err = tb_hal_cls(mode, has_mode);
}

// GCLS コマンド
static void igcls(void) {
  tb_hal_gcls();
}

// LOCATE x, y コマンド
static void ilocate(void) {
  int16_t x, y;
  if (getParam(x, 1) || getParam(y, 0)) return;
  tb_hal_locate(x, y);
}

// COLOR 前景色 [, 背景色] コマンド
static void icolor(void) {
  int16_t fc, bc = 0;
  if (getParam(fc, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(bc, 0)) return;
  }
  err = tb_hal_color(fc, bc);
}

// GCOLOR 前景色 [, 背景色] コマンド
static void igcolor(void) {
  int16_t fc, bc = 0;
  if (getParam(fc, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(bc, 0)) return;
  }
  err = tb_hal_gcolor(fc, bc);
}

// ATTR 属性値 コマンド
static void iattr(void) {
  int16_t attr;
  if (getParam(attr, 0, 4, 0)) return;
  tb_hal_attr(attr);
}

// CSCROLL x1, y1, x2, y2, 方向 コマンド
static void icscroll(void) {
  int16_t x1, y1, x2, y2, d;
  if (getParam(x1, 1) || getParam(y1, 1) || getParam(x2, 1) ||
      getParam(y2, 1) || getParam(d, 0)) {
    return;
  }
  err = tb_hal_cscroll(x1, y1, x2, y2, d);
}

// GSCROLL x1, y1, x2, y2, 方向 コマンド
static void igscroll(void) {
  int16_t x1, y1, x2, y2, d;
  if (getParam(x1, 1) || getParam(y1, 1) || getParam(x2, 1) ||
      getParam(y2, 1) || getParam(d, 0)) {
    return;
  }
  err = tb_hal_gscroll(x1, y1, x2, y2, d);
}

// WIDTH 幅, 高さ コマンド
static void iwidth(void) {
  int16_t w, h;
  if (getParam(w, 16, SIZE_LINE, 1) || getParam(h, 10, 45, 0)) return;
  err = tb_hal_width(w, h);
}

// SCREEN モード [, 回転向き] コマンド
static void iscreen(void) {
  int16_t mode, rt = -1;
  if (getParam(mode, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(rt, 0)) return;
  }
  err = tb_hal_screen(mode, rt);
}

// CONSOLE モード コマンド
static void iconsole(void) {
  int16_t mode;
  if (getParam(mode, CON_MODE_DEVICE, CON_MODE_SERIAL, 0)) return;
  err = tb_hal_console(mode);
}

// CONFIG 項目番号, 設定値 [, 補正値2, 補正値3] コマンド
static void iconfig(void) {
  int16_t itemNo, value, value2 = 0, value3 = 0;
  uint8_t has_ext = 0;
  if (getParam(itemNo, 1) || getParam(value, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(value2, -32, 32, 1) || getParam(value3, -32, 32, 0)) return;
    has_ext = 1;
  }
  err = tb_hal_config(itemNo, value, value2, value3, has_ext);
}

// SAVECONFIG コマンド
static void isaveconfig(void) {
  err = tb_hal_saveconfig();
}

// GPIO ピン番号, モード コマンド (`PA0, OUTPUT` のような GPIO 省略記法にも対応)
static void igpio(void) {
  int16_t pinno;
  int16_t pmode;
  if (getParam(pinno, 0, TB_MAX_PIN_NO, 1)) return;
  if (getParam(pmode, 0, 255, 0)) return;
  err = tb_hal_gpio_mode((uint8_t)pinno, (uint8_t)pmode);
}

// OUT ピン番号, 出力値 コマンド
static void idwrite(void) {
  int16_t pinno, data;
  if (getParam(pinno, 0, TB_MAX_PIN_NO, 1) || getParam(data, 0)) return;
  err = tb_hal_gpio_write((uint8_t)pinno, data ? 1U : 0U);
}

// POUT ピン番号, デューティ比(0..4095) [, 周波数Hz] コマンド
static void ipwm(void) {
  int16_t pinno, duty, freq = 490;
  if (getParam(pinno, 0, TB_MAX_PIN_NO, 1) || getParam(duty, 0, 4095, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(freq, 0, 32767, 0)) return;
  }
  err = tb_hal_pwm_write((uint8_t)pinno, (uint16_t)freq, (uint16_t)duty);
}

// SHIFTOUT データピン, クロックピン, ビット順, 値 コマンド
static void ishiftOut(void) {
  int16_t dataPin, clockPin, bitOrder, data;
  if (getParam(dataPin, 0, TB_MAX_PIN_NO, 1) ||
      getParam(clockPin, 0, TB_MAX_PIN_NO, 1) ||
      getParam(bitOrder, 0, 1, 1) ||
      getParam(data, 0, 255, 0)) {
    return;
  }
  err = tb_hal_shift_out((uint8_t)dataPin, (uint8_t)clockPin, (uint8_t)bitOrder, (uint8_t)data);
}

// SHIFTIN(データピン, クロックピン, ビット順 [, クロック極性]) 関数
static int16_t ishiftIn(void) {
  int16_t dataPin, clockPin, bitOrder, lgc = TB_CONST_HIGH;
  if (checkOpen()) return 0;
  if (getParam(dataPin, 0, TB_MAX_PIN_NO, 1) ||
      getParam(clockPin, 0, TB_MAX_PIN_NO, 1) ||
      getParam(bitOrder, 0, 1, 0)) {
    return 0;
  }
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(lgc, TB_CONST_LOW, TB_CONST_HIGH, 0)) return 0;
  }
  if (checkClose()) return 0;
  return tb_hal_shift_in((uint8_t)dataPin, (uint8_t)clockPin, (uint8_t)bitOrder, (uint8_t)lgc);
}

// PULSEIN(ピン, 検出レベル, タイムアウトms [, 除数スケール]) 関数
static int16_t ipulseIn(void) {
  int16_t dataPin, mode, tmout, scale = 1;
  if (checkOpen()) return 0;
  if (getParam(dataPin, 0, TB_MAX_PIN_NO, 1) ||
      getParam(mode, TB_CONST_LOW, TB_CONST_HIGH, 1) ||
      getParam(tmout, 0, 32767, 0)) {
    return 0;
  }
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(scale, 1, 32767, 0)) return 0;
  }
  if (checkClose()) return 0;
  return tb_hal_pulse_in((uint8_t)dataPin, (uint8_t)mode, (uint16_t)tmout, (uint16_t)scale);
}

// I2CW(I2Cアドレス, コマンド仮想番地, コマンド長, データ仮想番地, データ長) 関数
static int16_t ii2cw(void) {
  int16_t i2cAdr, ctop, clen, top, len;
  if (checkOpen()) return 0;
  if (getParam(i2cAdr, 0, 0x7F, 1) ||
      getParam(ctop, 0, 32767, 1) ||
      getParam(clen, 0, 32767, 1) ||
      getParam(top, 0, 32767, 1) ||
      getParam(len, 0, 32767, 0)) {
    return 0;
  }
  if (checkClose()) return 0;

  uint8_t* ptr = v2realRange((uint16_t)top, (uint16_t)len, false);
  uint8_t* cptr = v2realRange((uint16_t)ctop, (uint16_t)clen, false);
  if (!ptr || !cptr) {
    err = ERR_RANGE;
    return 0;
  }
  return tb_hal_i2c_write((uint8_t)i2cAdr, cptr, (uint16_t)clen, ptr, (uint16_t)len);
}

// I2CR(I2Cアドレス, 送信仮想番地, 送信長, 受信仮想番地, 受信長) 関数
static int16_t ii2cr(void) {
  int16_t i2cAdr, sdtop, sdlen, rdtop, rdlen;
  if (checkOpen()) return 0;
  if (getParam(i2cAdr, 0, 0x7F, 1) ||
      getParam(sdtop, 0, 32767, 1) ||
      getParam(sdlen, 0, 32767, 1) ||
      getParam(rdtop, 0, 32767, 1) ||
      getParam(rdlen, 0, 32767, 0)) {
    return 0;
  }
  if (checkClose()) return 0;

  uint8_t* sdptr = v2realRange((uint16_t)sdtop, (uint16_t)sdlen, false);
  uint8_t* rdptr = v2realRange((uint16_t)rdtop, (uint16_t)rdlen, true);
  if (!sdptr || !rdptr) {
    err = ERR_RANGE;
    return 0;
  }
  int16_t rc = tb_hal_i2c_read((uint8_t)i2cAdr, sdptr, (uint16_t)sdlen, rdptr, (uint16_t)rdlen);
  if (rdlen > 0 && isVprgAddr((uint16_t)rdtop)) {
    invalidateProgramCache();
  }
  return rc;
}

// I2CCLK [100 | 400] コマンド: I2Cバスクロック周波数(kHz)の設定
static void ii2cclk(void) {
  int16_t prm_clk = 400;
  if (!is_stmt_end(*cip)) {
    if (getParam(prm_clk, 100, 400, 0)) return;
    if (prm_clk != 100 && prm_clk != 400) {
      err = ERR_VALUE;
      return;
    }
  }
  tb_hal_i2c_clock((uint16_t)prm_clk);
}

// SMODE / SOPEN 共通: 文字列リテラル ("115200" 等) からボーレート数値を安全に解析
static uint8_t parseBaudStr(uint32_t& out_baud) {
  if (*cip != I_STR) {
    err = ERR_VALUE;
    return 1;
  }
  cip++;
  uint8_t ln = *cip++;
  if (ln == 0U || ln > 8U) {
    err = ERR_VALUE;
    return 1;
  }
  uint32_t baud = 0;
  for (uint8_t i = 0; i < ln; i++) {
    uint8_t ch = *cip++;
    if (!tb_isdigit(ch)) {
      err = ERR_VALUE;
      return 1;
    }
    baud = baud * 10UL + (uint32_t)(ch - '0');
    if (baud > 10000000UL) {
      err = ERR_VALUE;
      return 1;
    }
  }
  if (baud == 0UL) {
    err = ERR_VALUE;
    return 1;
  }
  out_baud = baud;
  return 0;
}

// SWRITE データ コマンド
static void iswrite(void) {
  int16_t c;
  if (getParam(c, 0)) return;
  tb_hal_serial_write((uint8_t)c);
}

// SMODE モード [, "ボーレート" | 制御コード許可フラグ] コマンド
static void ismode(void) {
  int16_t mode;
  uint32_t baud = 0;

  if (getParam(mode, 0, 3, 0)) return;
  if (mode == 1) {
    if (*cip != I_COMMA) {
      err = ERR_SYNTAX;
      return;
    }
    cip++;
    if (parseBaudStr(baud)) return;
  } else if (mode == 3) {
    if (*cip != I_COMMA) {
      err = ERR_SYNTAX;
      return;
    }
    cip++;
    int16_t flg;
    if (getParam(flg, 0, 1, 0)) return;
    tb_hal_serial_allow_ctrl((uint8_t)flg);
    return;
  }
  tb_hal_serial_mode((uint8_t)mode, baud);
}

// SCLOSE コマンド
static void isclose(void) {
  tb_hal_serial_close();
}

// SOPEN "ボーレート" コマンド
static void isopen(void) {
  uint32_t baud = 0;
  if (parseBaudStr(baud)) return;
  tb_hal_serial_open(baud);
}

// TONE 周波数Hz [, 時間ms [, 音量0..15]] コマンド
static void itone(void) {
  int16_t freq, tm = 0, vol = 15;
  if (getParam(freq, 0, 32767, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(tm, 0, 32767, 0)) return;
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(vol, 0, 15, 0)) return;
    }
  }
  tb_hal_tone((uint16_t)freq, (uint16_t)tm, (uint8_t)vol);
}

// NOTONE コマンド
static void inotone(void) {
  tb_hal_notone();
}

// TEMPO テンポ値(32..500) コマンド
static void itempo(void) {
  int16_t tempo;
  if (getParam(tempo, 32, 500, 0)) return;
  global_tempo = (uint16_t)tempo;
}

// MML 文字列中の10進数値読み取り共通ヘルパー (桁溢れラップ防止付き)
static uint8_t parseMmlUint(const char*& ptr, uint32_t& out_val, uint8_t flgdbug) {
  const char* start = ptr;
  uint32_t v = 0;
  while (tb_isdigit((uint8_t)*ptr)) {
    if (flgdbug) c_putch((uint8_t)*ptr);
    if (v < 100000UL) {
      v = v * 10UL + (uint32_t)((uint8_t)*ptr - '0');
    }
    ptr++;
  }
  out_val = v;
  return (ptr != start) ? 1U : 0U;
}

// MML 音長 (1, 2, 4, 8, 16, 32, 64 の2のべき乗) の3命令ビット判定
static TB_ALWAYS_INLINE bool isValidMmlLen(uint32_t v) {
  return v >= 1UL && v <= 64UL && (v & (v - 1UL)) == 0UL;
}

// MML 音符・休符の発音時間(ms) 算出共通ヘルパ
static uint32_t calcMmlDuration(uint16_t len, uint8_t has_dot) {
  uint32_t duration = 240000UL / (uint32_t)global_tempo / (uint32_t)len;
  if (has_dot) duration += duration >> 1;
  return duration;
}

// PLAY MML文字列式 コマンド (B#音階・L4.付点バグ修正済・休符中Break対応)
static void iplay(void) {
  const char* ptr = tbuf;
  uint8_t flgdbug = 0;

  cleartbuf();
  iprint(CDEV_MEMORY, 1);
  if (err) return;

  while (*ptr) {
    if (flgdbug) c_putch((uint8_t)*ptr);
    if (isBreak()) return;

    uint8_t flgExtlen = global_dot;
    uint16_t local_len = global_len;
    uint8_t local_oct = global_oct;
    char cmd = tb_toupper(*ptr);

    if (cmd == ' ' || cmd == '&') {
      ptr++;
      continue;
    }
    if (cmd == '?') {
      flgdbug = 1;
      ptr++;
      continue;
    }

    uint32_t tmpVal = 0;
    if (cmd >= 'A' && cmd <= 'G') {
      int8_t scale = (int8_t)mml_scaleBase[cmd - 'A'];
      ptr++;

      // 半音上げ (# / +) または半音下げ (-)
      if (*ptr == '#' || *ptr == '+') {
        if (flgdbug) c_putch((uint8_t)*ptr);
        if (scale < MML_B_BASE) {
          scale++;
        } else if (local_oct < 8U) {
          scale = MML_C_BASE;
          local_oct++;
        }
        ptr++;
      } else if (*ptr == '-') {
        if (flgdbug) c_putch((uint8_t)*ptr);
        if (scale > MML_C_BASE) {
          scale--;
        } else if (local_oct > 1U) {
          scale = MML_B_BASE;
          local_oct--;
        }
        ptr++;
      }

      if (parseMmlUint(ptr, tmpVal, flgdbug)) {
        if (!isValidMmlLen(tmpVal)) {
          err = ERR_MML;
          return;
        }
        local_len = (uint16_t)tmpVal;
        flgExtlen = 0;  // 音長明示時はデフォルト付点を上書き
      }
      if (*ptr == '.') {
        if (flgdbug) c_putch('.');
        ptr++;
        flgExtlen = 1;
      }

      uint32_t duration = calcMmlDuration(local_len, flgExtlen);
      uint16_t freq = (uint16_t)(mml_scale[(uint8_t)scale] >> (8U - local_oct));
      tb_hal_tone(freq, (uint16_t)duration, global_vol);
    } else if (cmd == 'L') {
      ptr++;
      global_dot = 0;
      if (parseMmlUint(ptr, tmpVal, flgdbug)) {
        if (!isValidMmlLen(tmpVal)) {
          err = ERR_MML;
          return;
        }
        global_len = (uint16_t)tmpVal;
        if (*ptr == '.') {
          if (flgdbug) c_putch('.');
          ptr++;
          global_dot = 1;
        }
      } else {
        global_len = TB_MML_LEN_DEFAULT;
      }
    } else if (cmd == 'V') {
      ptr++;
      parseMmlUint(ptr, tmpVal, flgdbug);
      if (tmpVal > 15UL) {
        err = ERR_MML;
        return;
      }
      global_vol = (uint8_t)tmpVal;
    } else if (cmd == 'O') {
      ptr++;
      parseMmlUint(ptr, tmpVal, flgdbug);
      if (tmpVal < 1UL || tmpVal > 8UL) {
        err = ERR_MML;
        return;
      }
      global_oct = (uint8_t)tmpVal;
    } else if (cmd == 'R') {
      ptr++;
      if (parseMmlUint(ptr, tmpVal, flgdbug)) {
        if (!isValidMmlLen(tmpVal)) {
          err = ERR_MML;
          return;
        }
        local_len = (uint16_t)tmpVal;
        flgExtlen = 0;
      }
      if (*ptr == '.') {
        if (flgdbug) c_putch('.');
        ptr++;
        flgExtlen = 1;
      }
      waitWithBreak(calcMmlDuration(local_len, flgExtlen));
      if (err) return;
    } else if (cmd == '>') {
      if (global_oct < 8U) global_oct++;
      ptr++;
    } else if (cmd == '<') {
      if (global_oct > 1U) global_oct--;
      ptr++;
    } else if (cmd == 'T') {
      ptr++;
      if (!parseMmlUint(ptr, tmpVal, flgdbug) || tmpVal < 32UL || tmpVal > 255UL) {
        err = ERR_MML;
        return;
      }
      global_tempo = (uint16_t)tmpVal;
    } else {
      err = ERR_MML;
      return;
    }
  }
}

// --- RTC (リアルタイムクロック) 日時設定・取得コマンド ---

// SETDATE 年, 月, 日, 時, 分, 秒 コマンド
static void isetDate(void) {
  int16_t p_year, p_mon, p_day, p_hour, p_min, p_sec;
  if (getParam(p_year, 1970, 2105, 1) ||
      getParam(p_mon, 1, 12, 1) ||
      getParam(p_day, 1, 31, 1) ||
      getParam(p_hour, 0, 23, 1) ||
      getParam(p_min, 0, 59, 1) ||
      getParam(p_sec, 0, 61, 0)) {
    return;
  }

  struct tm t;
  memset(&t, 0, sizeof(t));
  t.tm_year = p_year - 1900;
  t.tm_mon = p_mon - 1;
  t.tm_mday = p_day;
  t.tm_hour = p_hour;
  t.tm_min = p_min;
  t.tm_sec = p_sec;
  t.tm_isdst = -1;
  err = tb_hal_rtc_set(&t);
}

// カンマ区切りの変数・配列引数リストへ配列値を順次書き込む共通ヘルパー
static void assignVarOrArrayList(const int16_t* v, uint8_t count) {
  for (uint8_t i = 0; i < count; i++) {
    if (*cip == I_VAR || *cip == I_VAR_EXT) {
      uint8_t op = *cip++;
      uint16_t vidx = decodeVarIndex(op, *cip++);
      if (vidx >= SIZE_VAR) {
        err = ERR_SOR;
        return;
      }
      var[vidx] = v[i];
    } else if (*cip == I_ARRAY) {
      cip++;
      int16_t index = getparam();
      if (err) return;
      if ((uint16_t)index >= SIZE_ARRY) {
        err = ERR_SOR;
        return;
      }
      arr[index] = v[i];
    } else {
      err = ERR_SYNTAX;
      return;
    }
    if ((uint8_t)(i + 1U) < count) {
      if (*cip != I_COMMA) {
        err = ERR_SYNTAX;
        return;
      }
      cip++;
    }
  }
}

// GETDATE 年変数, 月変数, 日変数, 曜日変数 コマンド
static void igetDate(void) {
  struct tm st;
  memset(&st, 0, sizeof(st));
  err = tb_hal_rtc_get(&st);
  if (err) return;

  int16_t v[4] = {
      (int16_t)(1900 + st.tm_year),
      (int16_t)(st.tm_mon + 1),
      (int16_t)st.tm_mday,
      (int16_t)st.tm_wday};
  assignVarOrArrayList(v, 4);
}

// GETTIME 時変数, 分変数, 秒変数 コマンド
static void igetTime(void) {
  struct tm st;
  memset(&st, 0, sizeof(st));
  err = tb_hal_rtc_get(&st);
  if (err) return;

  int16_t v[3] = {
      (int16_t)st.tm_hour,
      (int16_t)st.tm_min,
      (int16_t)st.tm_sec};
  assignVarOrArrayList(v, 3);
}

// DATE コマンド: 現在日時を `YYYY/MM/DD [Wdy] HH:MM:SS` 形式で表示
static void idate(void) {
  static const char* const wday[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  struct tm st;
  memset(&st, 0, sizeof(st));
  err = tb_hal_rtc_get(&st);
  if (err) return;

  putnum((int16_t)(st.tm_year + 1900), -4);
  c_putch('/');
  putnum((int16_t)(st.tm_mon + 1), -2);
  c_putch('/');
  putnum((int16_t)st.tm_mday, -2);
  c_puts(" [");
  uint8_t wd = ((uint8_t)st.tm_wday < 7U) ? (uint8_t)st.tm_wday : 0U;
  c_puts(wday[wd]);
  c_puts("] ");
  putnum((int16_t)st.tm_hour, -2);
  c_putch(':');
  putnum((int16_t)st.tm_min, -2);
  c_putch(':');
  putnum((int16_t)st.tm_sec, -2);
  newline();
}

// --- 2Dグラフィック描画・日本語SJISフォント表示コマンド群 ---

// PSET x, y [, 色] コマンド
static void ipset(void) {
  if (!tb_hal_is_gfx_active()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }
  int16_t x, y, c = 1;
  if (getParam(x, 1) || getParam(y, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(c, 0)) return;
  }
  err = tb_hal_pset(x, y, c);
}

// LINE x1, y1, x2, y2 [, 色] コマンド
static void iline(void) {
  if (!tb_hal_is_gfx_active()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }
  int16_t x1, y1, x2, y2, c = 1;
  if (getParam(x1, 1) || getParam(y1, 1) || getParam(x2, 1) || getParam(y2, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(c, 0)) return;
  }
  err = tb_hal_line(x1, y1, x2, y2, c);
}

// CIRCLE x, y, 半径 [, 色 [, 塗り潰し]] コマンド
static void icircle(void) {
  if (!tb_hal_is_gfx_active()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }
  int16_t x, y, r, c = 1, f = 0;
  if (getParam(x, 1) || getParam(y, 1) || getParam(r, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(c, 0)) return;
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(f, 0)) return;
    }
  }
  err = tb_hal_circle(x, y, r, c, f);
}

// RECT x1, y1, x2, y2 [, 色 [, 塗り潰し]] コマンド
static void irect(void) {
  if (!tb_hal_is_gfx_active()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }
  int16_t x1, y1, x2, y2, c = 1, f = 0;
  if (getParam(x1, 1) || getParam(y1, 1) || getParam(x2, 1) || getParam(y2, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(c, 0)) return;
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(f, 0)) return;
    }
  }
  err = tb_hal_rect(x1, y1, x2, y2, c, f);
}

// BITMAP x, y, 仮想アドレス, インデックス, 幅, 高さ [, 倍率 [, 色 [, モード]]] コマンド
static void ibitmap(void) {
  if (!tb_hal_is_gfx_active()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }
  int16_t x, y, vadr, index, w, h, d = 1, rgb = 7, mode = 0;
  if (getParam(x, 1) || getParam(y, 1) || getParam(vadr, 0, 32767, 1) ||
      getParam(index, 0, 32767, 1) || getParam(w, 1, 32767, 1) || getParam(h, 1, 32767, 0)) {
    return;
  }
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(d, 1, 32767, 0)) return;
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(rgb, 0)) return;
      if (*cip == I_COMMA) {
        cip++;
        if (getParam(mode, 0, 1, 0)) return;
      }
    }
  }
  // モノクロ(mode==0): ((w+7)>>3) * h * (index+1) B / カラー(mode==1): w * h * (index+1) B
  uint32_t stride = (mode == 0) ? (((uint32_t)w + 7UL) >> 3) : (uint32_t)w;
  uint32_t frame_bytes = stride * (uint32_t)h;
  uint32_t count = (uint32_t)index + 1UL;
  if (frame_bytes == 0UL || frame_bytes > 0xFFFFUL || count > (0xFFFFUL / frame_bytes)) {
    err = ERR_RANGE;
    return;
  }
  uint32_t total_bytes = frame_bytes * count;
  uint8_t* adr = v2realRange((uint16_t)vadr, (uint16_t)total_bytes, false);
  if (!adr) {
    err = ERR_RANGE;
    return;
  }
  err = tb_hal_bitmap(x, y, adr, index, w, h, d, rgb, mode);
}

// GPEEK(x, y) 関数
static int16_t igpeek(void) {
  int16_t x, y;
  if (checkOpen()) return 0;
  if (getParam(x, 1) || getParam(y, 0)) return 0;
  if (checkClose()) return 0;
  return tb_hal_gpeek(x, y, &err);
}

// GINP(x, y, w, h, 色) 関数
static int16_t iginp(void) {
  int16_t x, y, w, h;
  uint16_t c;
  if (checkOpen()) return 0;
  if (getParam(x, 1) || getParam(y, 1) || getParam(w, 1) ||
      getParam(h, 1) || getParam(c, 0)) {
    return 0;
  }
  if (checkClose()) return 0;
  return tb_hal_ginp(x, y, w, h, c, &err);
}

// GPRINT x, y, 出力式... コマンド
static void igprint(void) {
  if (!tb_hal_is_gfx_active()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }
  int16_t x, y;
  if (getParam(x, 1) || getParam(y, 1)) return;
  err = tb_hal_gprint_begin(x, y);
  if (err) return;
  iprint(CDEV_GSCREEN, 0);
  // iprint() 内でエラー早期 return しても確実にバッチモードを解除・反映
  tb_hal_flush(CDEV_GSCREEN);
}

// KFONT(格納先仮想アドレス, SJIS文字コード, フォントサイズ) 関数
static int16_t ikfont(void) {
  int16_t vadr, fsize;
  uint16_t sjis;
  if (checkOpen()) return 0;
  if (getParam(vadr, 0, 32767, 1) ||
      getParam(sjis, 1) ||
      getParam(fsize, 8, 24, 0)) {
    return 0;
  }
  if (checkClose()) return 0;

  uint16_t avail = 0;
  uint8_t* radr = v2realRange((uint16_t)vadr, 1, true, &avail);
  if (!radr) {
    err = ERR_RANGE;
    return 0;
  }
  int16_t rc = tb_hal_kfont(radr, avail, sjis, fsize, &err);
  if (!err && isVprgAddr((uint16_t)vadr)) {
    invalidateProgramCache();
  }
  return rc;
}

// ZEN(半角文字コード) 関数: 半角→Shift-JIS全角コード変換
static int16_t izen(void) {
  uint16_t sjis;
  if (checkOpen()) return 0;
  if (getParam(sjis, 0)) return 0;
  if (checkClose()) return 0;
  return (int16_t)tb_hal_hantozen(sjis);
}

// SETKANJI サイズ [, 倍率 [, 横間隔, 縦行間 [, 右端折り返しX座標]]] コマンド
static void isetkanji(void) {
  int16_t fsize, xtd = -1, d_w = -1, d_h = -1, pos_x = -1;
  if (getParam(fsize, 8, 24, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(xtd, 1, 16, 0)) return;
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(d_w, 0, 16, 1) || getParam(d_h, 0, 16, 0)) return;
      if (*cip == I_COMMA) {
        cip++;
        if (getParam(pos_x, 0)) return;
      }
    }
  }
  err = tb_hal_setkanji(fsize, xtd, d_w, d_h, pos_x);
}

// KANJI x, y, 文字列式... コマンド
static void ikanji(void) {
  if (!tb_hal_is_gfx_active()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }
  int16_t x, y;
  if (getParam(x, 1) || getParam(y, 1)) return;
  err = tb_hal_gprint_begin(x, y);
  if (err) return;

  cleartbuf();
  iprint(CDEV_MEMORY, 1);
  if (!err) {
    err = tb_hal_draw_kanji(x, y, tbuf);
  }
  tb_hal_flush(CDEV_GSCREEN);
}

// SYSINFO コマンド: プラットフォームメモリ診断と登録済み中間コード総数を表示
static void iinfo(void) {
  tb_hal_sysinfo();
  c_puts("symbol Num:");
  putnum((int16_t)I_EOL, 0);
  newline();
}

// ============================================================================
// セクション8: プログラム表示・不揮発ストレージ (Flash / EEPROM / SD) コマンド群
// ============================================================================

// LIST [開始行番号 [, 終了行番号]] コマンド (グローバル clp を破壊せずローカル lp で走査)
static void ilist(uint8_t devno = CDEV_SCREEN) {
  int16_t lineno = 0;
  int16_t endlineno = 32767;

  if (!is_stmt_end(*cip)) {
    if (getParam(lineno, 0, 32767, 0)) return;
    endlineno = lineno;
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(endlineno, lineno, 32767, 0)) return;
    }
  }

  const uint8_t* lp = listbuf;
  while (*lp && getlineno(lp) < lineno) {
    lp += *lp;
  }

  while (*lp) {
    if (isBreak()) return;
    int16_t prnlineno = getlineno(lp);
    if (prnlineno > endlineno) break;

    putnum(prnlineno, 0, devno);
    c_putch(' ', devno);
    putlist(lp + 3, devno);
    if (err) break;
    newline(devno);
    lp += *lp;
  }
}

// EXPORT [開始スロット [, 終了スロット]] コマンド: 内蔵Flash保存プログラムの一括テキスト出力
static void iexport(void) {
  int16_t s_pno = 0;
  int16_t e_pno = ((int16_t)tb_hal_flash_slot_num() - 1);

  if (!is_stmt_end(*cip)) {
    if (getParam(s_pno, 0, ((int16_t)tb_hal_flash_slot_num() - 1), 0)) return;
    e_pno = s_pno;
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(e_pno, s_pno, ((int16_t)tb_hal_flash_slot_num() - 1), 0)) return;
    }
  }

  for (int16_t i = s_pno; i <= e_pno; i++) {
    if (!tb_hal_flash_is_exist((uint8_t)i)) continue;
    const uint8_t* exclp = tb_hal_flash_get_addr((uint8_t)i);
    if (!exclp) continue;
    const uint8_t* end_exclp = exclp + V_PRG2_SIZE;

    c_puts("NEW");
    newline();

    while (exclp < end_exclp && *exclp >= 4U && *exclp != 0xFFU &&
           (size_t)(end_exclp - exclp) >= (size_t)(*exclp)) {
      if (isBreak()) return;
      int16_t prnlineno = getlineno(exclp);
      if (prnlineno < 0) break;
      putnum(prnlineno, 0);
      c_putch(' ');
      putlist(exclp + 3);
      if (err) break;
      newline();
      exclp += *exclp;
    }
    err = ERR_OK;
    c_puts("SAVE ");
    putnum(i, 0);
    newline();
    newline();
  }
}

// EEPFORMAT コマンド: 仮想EEPROM領域の初期化
static void ieepformat(void) {
  err = tb_hal_eeprom_format();
}

// EEPWRITE アドレス, データ コマンド
static void ieepwrite(void) {
  int16_t adr;
  uint16_t data;
  if (getParam(adr, 0, 32767, 1) || getParam(data, 0)) return;
  err = tb_hal_eeprom_write((uint16_t)adr, data);
}

// EEPREAD(アドレス) 関数
static int16_t ieepread(uint16_t adr) {
  if (adr > 32767U) {
    err = ERR_VALUE;
    return 0;
  }
  uint16_t data = 0;
  err = tb_hal_eeprom_read(adr, &data);
  return (int16_t)data;
}

// BANK バンク番号 コマンド: PRG2 仮想アドレスが参照するFlashスロット番号の切替
static void ibank(void) {
  int16_t bnk;
  if (getParam(bnk, 0, ((int16_t)tb_hal_flash_slot_num() - 1), 0)) return;
  BankNo = (uint16_t)bnk;
}

// FWRITE 仮想アドレス, 16bitデータ コマンド: PRG2 バンク領域への1ワード書き込み
static void ifwrite(void) {
  int16_t vadr;
  uint16_t data;
  if (getParam(vadr, V_PRG2_TOP, (int16_t)(V_PRG2_TOP + V_PRG2_SIZE - 1), 1) || (vadr & 1)) {
    err = ERR_BAD_ADDRESS;
    return;
  }
  if (getParam(data, 0)) return;
  tb_hal_flash_write_word(BankNo, (uint16_t)(vadr - V_PRG2_TOP), data);
}

// ファイルパス文字列引数を tbuf に展開して検証する共通ヘルパー
static char* getParamFname(void) {
  cleartbuf();
  iprint(CDEV_MEMORY, 1);
  if (strlen(tbuf) >= TB_PATH_MAX_LEN) {
    err = ERR_LONGPATH;
  }
  if (err) {
    if (err == ERR_RANGE) err = ERR_LONGPATH;
    return NULL;
  }
  return tbuf;
}

// SAVE [スロット番号 | "ファイル名" [, テキスト保存フラグ]] コマンド
static void isave(void) {
  int16_t prgno = 0;
  int16_t ascii = 1;
  char* fname = NULL;
  uint8_t is_sd = 0;

  if (!is_stmt_end(*cip)) {
    if (is_str_token(*cip)) {
      fname = getParamFname();
      if (!fname) return;
      is_sd = 1;
      if (*cip == I_COMMA) {
        cip++;
        if (getParam(ascii, 0, 1, 0)) return;
      }
    } else if (getParam(prgno, 0, ((int16_t)tb_hal_flash_slot_num() - 1), 0)) {
      return;
    }
  }

  if (is_sd) {
    if (!tb_hal_sd_is_enabled()) {
      err = ERR_NOT_SUPPORTED;
      return;
    }
    if (ascii) {
      err = tb_hal_sd_open_write(fname);
      if (err) return;
      ilist(CDEV_SDFILES);
      tb_hal_sd_close();
    } else {
      err = tb_hal_sd_save_bin(fname, listbuf, SIZE_LIST);
    }
  } else {
    err = tb_hal_flash_save((uint8_t)prgno, listbuf);
  }
}

// ERASE 開始スロット [, 終了スロット] コマンド
static void ierase(void) {
  int16_t s_prgno, e_prgno;
  if (getParam(s_prgno, 0, ((int16_t)tb_hal_flash_slot_num() - 1), 0)) return;
  e_prgno = s_prgno;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(e_prgno, s_prgno, ((int16_t)tb_hal_flash_slot_num() - 1), 0)) return;
  }
  for (int16_t prgno = s_prgno; prgno <= e_prgno; prgno++) {
    err = tb_hal_flash_erase((uint8_t)prgno);
    if (err) return;
  }
}

// SDカード上のテキスト形式 BASIC プログラムを1行ずつトークン化してロード
static uint8_t loadPrgText(char* fname, uint8_t newmode = 0) {
  if (!tb_hal_sd_is_enabled()) {
    err = ERR_NOT_SUPPORTED;
    return 1;
  }
  err = tb_hal_sd_open_read(fname);
  if (err) return 1;

  if (newmode != 2U) {
    inew(newmode);
  }
  int16_t rlen;
  while ((rlen = tb_hal_sd_read_line(lbuf, sizeof(lbuf))) >= 0) {
    if (rlen == 0) continue;  // 空行は安全にスキップして続行
    tlimR(lbuf);
    if (lbuf[0] == '\0') continue;
    uint8_t len = toktoi();
    if (err) {
      c_puts(lbuf);
      newline();
      error(0);
      continue;
    }
    if (*ibuf == I_NUM) {
      *ibuf = len;
      inslist();
      if (err) {
        uint8_t saved_err = err;
        error(1);
        if (saved_err == ERR_LBUFOF) {
          err = ERR_LBUFOF;
          tb_hal_sd_close();
          return 1;
        }
      }
    }
  }
  tb_hal_sd_close();
  invalidateProgramCache();
  return 0;
}

// 内蔵Flashスロットからプログラムをロード (0: 成功, 1: 未保存/読込エラー)
static uint8_t loadPrg(uint16_t prgno, uint8_t newmode = 0) {
  if (!tb_hal_flash_is_exist((uint8_t)prgno)) {
    err = ERR_NOPRG;
    return 1;
  }
  inew(newmode);
  err = tb_hal_flash_load((uint8_t)prgno, listbuf);
  invalidateProgramCache();
  if (!err && !sanitizeProgramBuffer(listbuf)) {
    err = ERR_FILE_READ;
  }
  return err ? 1U : 0U;
}

// LOAD / LRUN コマンド共通ハンドラ (戻り値 1: 正常, 0: エラー)
static uint8_t ilrun(void) {
  invalidateProgramCache();
  int16_t prgno = 0;
  int16_t lineno = -1;
  uint8_t label[34];
  uint8_t is_sd = 0;
  uint8_t islrun = 1;
  uint8_t newmode = 1;
  char* fname = NULL;
  int16_t flgMerge = 0;
  uint8_t flgPrm2 = 0;

  if (*(cip - 1) == I_LOAD) {
    islrun = 0;
    lineno = 0;
    newmode = 0;
  }

  if (is_str_token(*cip)) {
    fname = getParamFname();
    if (!fname) return 0;
    is_sd = 1;
  } else if (!is_stmt_end(*cip)) {
    if (getParam(prgno, 0, ((int16_t)tb_hal_flash_slot_num() - 1), 0)) return 0;
  }

  if (islrun) {
    if (*cip == I_COMMA) {
      cip++;
      if (*cip == I_STR) {
        cip++;
        uint8_t slen = (*cip <= 32U) ? *cip : 32U;
        label[0] = I_STR;
        label[1] = slen;
        memcpy(label + 2, cip + 1, slen);
        cip += *cip + 1;
      } else {
        if (getParam(lineno, 0, 32767, 0)) return 0;
      }
    } else {
      lineno = 0;
    }
  } else {
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(flgMerge, 0, 1, 0)) return 0;
      flgPrm2 = 1;
      newmode = (flgMerge == 0) ? 0U : 2U;
    }
  }

  if (!is_sd) {
    if (!islrun && flgPrm2) {
      err = ERR_SYNTAX;
      return 0;
    }
    if (loadPrg((uint16_t)prgno, newmode)) return 0;
  } else {
    if (!tb_hal_sd_is_enabled()) {
      err = ERR_NOT_SUPPORTED;
      return 0;
    }
    int8_t fg = tb_hal_sd_is_text(fname, &err);
    if (fg < 0) return 0;
    if (fg == 0) {
      uint8_t* ptr = listbuf;
      uint16_t sz = SIZE_LIST;
      if (newmode != 2U) {
        inew(newmode);
      } else {
        ptr = getListEnd();
        uint8_t* end_limit = listbuf + SIZE_LIST - 1;
        if (ptr >= end_limit) {
          err = ERR_LBUFOF;
          return 0;
        }
        sz = (uint16_t)(end_limit - ptr);
      }
      err = tb_hal_sd_load_bin(fname, ptr, sz);
      invalidateProgramCache();
      if (!err && !sanitizeProgramBuffer(ptr)) {
        err = ERR_FILE_READ;
      }
    } else if (fg == 1) {
      if (loadPrgText(fname, newmode)) {
        if (!err) err = ERR_FILE_READ;
      }
    }
    if (err) return 0;
  }

  clp = listbuf;
  if (lineno == 0) {
    clp = listbuf;
  } else if (lineno == -1) {
    uint8_t* lp = getlpByLabel(label);
    if (!lp) {
      err = ERR_ULN;
      return 0;
    }
    clp = lp;
  } else {
    uint8_t* lp = getlp(lineno);
    if (!*lp || lineno != getlineno(lp)) {
      err = ERR_ULN;
      return 0;
    }
    clp = lp;
  }

  if (!err && (islrun || (cip >= listbuf && cip < listbuf + SIZE_LIST))) {
    if (*clp) {
      cip = clp + 3;
    } else {
      cip = &kEolDummy;
    }
  }
  return 1;
}

// FILES ["パス/ワイルドカード" | 開始スロット [, 終了スロット]] コマンド
static void ifiles(void) {
  if (is_str_token(*cip)) {
    char* fname = getParamFname();
    if (!fname) return;

    char wildcard[TB_PATH_MAX_LEN];
    char* wcard = NULL;
    char* slash = NULL;
    uint8_t flgwildcard = 0;

    size_t flen = strlen(fname);
    for (size_t i = 0; i < flen; i++) {
      fname[i] = tb_toupper(fname[i]);
    }
    if (flen > 0U) {
      for (int16_t i = (int16_t)flen - 1; i >= 0; i--) {
        if (fname[i] == '/') {
          slash = &fname[i];
          break;
        }
        if (fname[i] == '*' || fname[i] == '?' || fname[i] == '.') {
          flgwildcard = 1;
        }
      }
      if (slash != NULL && flgwildcard) {
        strncpy(wildcard, slash + 1, sizeof(wildcard) - 1);
        wildcard[sizeof(wildcard) - 1] = '\0';
        wcard = wildcard;
        *(slash + 1) = '\0';
      } else if (slash == NULL && flgwildcard) {
        strncpy(wildcard, fname, sizeof(wildcard) - 1);
        wildcard[sizeof(wildcard) - 1] = '\0';
        wcard = wildcard;
        fname[0] = '/';
        fname[1] = '\0';
      }
    }
    err = tb_hal_sd_flist(fname, wcard);
    return;
  }

  int16_t startNo = 0;
  int16_t endNo = ((int16_t)tb_hal_flash_slot_num() - 1);
  if (!is_stmt_end(*cip)) {
    if (getParam(startNo, 0, ((int16_t)tb_hal_flash_slot_num() - 1), 0)) return;
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(endNo, startNo, ((int16_t)tb_hal_flash_slot_num() - 1), 0)) return;
    } else {
      endNo = startNo;
    }
  }

  for (int16_t i = startNo; i <= endNo; i++) {
    putnum(i, 1);
    c_putch(':');
    if (!tb_hal_flash_is_exist((uint8_t)i)) {
      c_puts("(none)");
    } else {
      const uint8_t* flp = tb_hal_flash_get_addr((uint8_t)i);
      if (flp && *flp >= 4U && *flp != 0xFFU) {
        putlist(flp + 3);
      }
    }
    newline();
  }
}

// LDBMP "ファイル名", 格納仮想アドレス, x, y, w, h [, モード] コマンド
static void ildbmp(void) {
  char* fname = getParamFname();
  if (!fname) return;
  if (*cip != I_COMMA) {
    err = ERR_SYNTAX;
    return;
  }
  cip++;

  int16_t adr, x, y, w, h, mode = 0;
  if (getParam(adr, 0, 32767, 1) ||
      getParam(x, 0, 32767, 1) ||
      getParam(y, 0, 32767, 1) ||
      getParam(w, 1, 32767, 1) ||
      getParam(h, 1, 32767, 0)) {
    return;
  }
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(mode, 0, 1, 0)) return;
  }

  uint32_t need = (((uint32_t)w + 7UL) >> 3) * (uint32_t)h;
  if (need == 0UL || need > 0xFFFFUL) {
    err = ERR_RANGE;
    return;
  }
  uint8_t* ptr = v2realRange((uint16_t)adr, (uint16_t)need, true);
  if (!ptr) {
    err = ERR_RANGE;
    return;
  }
  err = tb_hal_sd_load_bmp(fname, ptr, x, y, w, h, mode);
  if (!err && isVprgAddr((uint16_t)adr)) {
    invalidateProgramCache();
  }
}

// DWBMP "ファイル名", x, y [, bx, by, w, h [, モード]] コマンド
static void idwbmp(void) {
  if (!tb_hal_sd_is_enabled() || !tb_hal_is_gfx_active()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }
  char* fname = getParamFname();
  if (!fname) return;
  if (*cip != I_COMMA) {
    err = ERR_SYNTAX;
    return;
  }
  cip++;

  int16_t x, y, bx = 0, by = 0, w = 0, h = 0, mode = 0;
  uint8_t has_crop = 0;
  if (getParam(x, 1) || getParam(y, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    has_crop = 1;
    if (getParam(bx, 0, 32767, 1) ||
        getParam(by, 0, 32767, 1) ||
        getParam(w, 1) ||
        getParam(h, 0)) {
      return;
    }
    if (*cip == I_COMMA) {
      cip++;
      if (getParam(mode, 0, 1, 0)) return;
    }
  }
  err = tb_hal_sd_draw_bmp(fname, x, y, bx, by, w, h, mode, has_crop);
}

// MKDIR "ディレクトリ名" コマンド
static void imkdir(void) {
  char* fname = getParamFname();
  if (!fname) return;
  err = tb_hal_sd_mkdir(fname);
}

// RMDIR "ディレクトリ名" コマンド
static void irmdir(void) {
  char* fname = getParamFname();
  if (!fname) return;
  err = tb_hal_sd_rmdir(fname);
}

// REMOVE "ファイル名" コマンド
static void iremove(void) {
  char* fname = getParamFname();
  if (!fname) return;
  err = tb_hal_sd_remove(fname);
}

// BSAVE "ファイル名", 仮想アドレス, バイト数 [, ファイル位置] コマンド
static void ibsave(void) {
  char* fname = getParamFname();
  if (!fname) return;
  if (*cip != I_COMMA) {
    err = ERR_SYNTAX;
    return;
  }
  cip++;

  int16_t vadr, len, pos = 0;
  if (getParam(vadr, 0, (int16_t)(V_PRG2_TOP + V_PRG2_SIZE - 1), 1)) return;
  if (getParam(len, 0, 32767, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(pos, 0, 32767, 0)) return;
  }
  if (!tb_hal_sd_is_enabled()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }
  const uint8_t* src = v2realRange((uint16_t)vadr, (uint16_t)len, false);
  if (!src) {
    err = ERR_RANGE;
    return;
  }

  err = tb_hal_sd_open_write(fname);
  if (err) return;

  if (pos > 0 && !tb_hal_sd_seek((uint32_t)pos)) {
    err = ERR_FILE_WRITE;
    goto DONE;
  }
  for (int16_t i = 0; i < len; i++) {
    err = tb_hal_sd_write_byte(src[i]);
    if (err) goto DONE;
  }
DONE:
  tb_hal_sd_close();
}

// BLOAD "ファイル名", 仮想アドレス, バイト数 [, ファイル位置] コマンド
static void ibload(void) {
  char* fname = getParamFname();
  if (!fname) return;
  if (*cip != I_COMMA) {
    err = ERR_SYNTAX;
    return;
  }
  cip++;

  int16_t vadr, len, pos = 0;
  if (getParam(vadr, 0, (int16_t)(V_PRG2_TOP + V_PRG2_SIZE - 1), 1)) return;
  if (getParam(len, 0, 32767, 0)) return;
  if (*cip == I_COMMA) {
    cip++;
    if (getParam(pos, 0, 32767, 0)) return;
  }
  if (!tb_hal_sd_is_enabled()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }

  uint8_t is_flash = ((uint32_t)vadr >= (uint32_t)V_PRG2_TOP) ? 1U : 0U;
  uint8_t* dst = NULL;
  if (is_flash) {
    if (((uint32_t)vadr & 1U) || ((uint32_t)len & 1U) ||
        !v2realRange((uint16_t)vadr, (uint16_t)len, false)) {
      err = ERR_RANGE;
      return;
    }
  } else {
    dst = v2realRange((uint16_t)vadr, (uint16_t)len, true);
    if (!dst) {
      err = ERR_RANGE;
      return;
    }
  }

  err = tb_hal_sd_open_read(fname);
  if (err) return;

  if (pos > 0 && !tb_hal_sd_seek((uint32_t)pos)) {
    err = ERR_FILE_READ;
    goto DONE;
  }

  if (!is_flash) {
    for (int16_t i = 0; i < len; i++) {
      int16_t c = tb_hal_sd_read_byte();
      if (c < 0) {
        err = ERR_FILE_READ;
        goto DONE;
      }
      dst[i] = (uint8_t)c;
    }
    if (len > 0 && isVprgAddr((uint16_t)vadr)) {
      invalidateProgramCache();
    }
  } else {
    uint16_t cur_vadr = (uint16_t)vadr;
    for (int16_t i = 0; i < len; i += 2) {
      int16_t c1 = tb_hal_sd_read_byte();
      int16_t c2 = tb_hal_sd_read_byte();
      if (c1 < 0 || c2 < 0) {
        err = ERR_FILE_READ;
        goto DONE;
      }
      uint16_t word = (uint16_t)(((uint16_t)c2 << 8) | (uint16_t)c1);
      tb_hal_flash_write_word(BankNo, (uint16_t)(cur_vadr - V_PRG2_TOP), word);
      cur_vadr = (uint16_t)(cur_vadr + 2U);
    }
  }
DONE:
  tb_hal_sd_close();
}

// CAT "ファイル名" コマンド: テキストファイルのページ送り表示
static void icat(void) {
  char* fname = getParamFname();
  if (!fname) return;
  if (!tb_hal_sd_is_enabled()) {
    err = ERR_NOT_SUPPORTED;
    return;
  }

  int16_t line = 0;
  while (1) {
    int16_t rc = tb_hal_sd_text_out(fname, line, &err);
    if (rc <= 0) break;

    c_puts("== More?('Y' or SPACE key) ==");
    newline();
    uint8_t c = tb_hal_getch();
    if (c != 'y' && c != 'Y' && c != ' ') break;
    line = (int16_t)(line + tb_hal_get_cheight());
  }
}

// ============================================================================
// セクション9: P-CODE 制御構文・高速ディスパッチャ・REPLメインループ
// ============================================================================

// 行頭文字列ラベル定義の読み飛ばし
static TB_ALWAYS_INLINE void ilabel(void) {
  cip += *cip + 1;
}

// GOTO / GOSUB 共通の分岐先行ポインタ解決 (定数行番号・ラベルキャッシュの高速解決付き)
static TB_ALWAYS_INLINE uint8_t* resolveJumpTarget(void) {
  uint8_t* lp;
  if (*cip == I_STR) {
    lp = getlpByLabel(cip);
    if (!lp) {
      err = ERR_ULN;
      return NULL;
    }
    cip += cip[1] + 2;  // 戻り先(GOSUB)がラベル文字列自体を再解釈しないよう前進
    return lp;
  }

  int16_t lineno;
  if (*cip == I_NUM && is_expr_term(cip[3])) {
    lineno = (int16_t)read_u16_le(cip + 1);
    cip += 3;
  } else {
    lineno = iexp();
    if (err) return NULL;
  }
  if (TB_UNLIKELY(lineno < 0)) {
    err = ERR_ULN;
    return NULL;
  }
  lp = getlp(lineno);
  if (TB_UNLIKELY(!*lp || lineno != getlineno(lp))) {
    err = ERR_ULN;
    return NULL;
  }
  return lp;
}

// GOTO 行番号|"ラベル"
static TB_ALWAYS_INLINE void igoto(void) {
  uint8_t* lp = resolveJumpTarget();
  if (!lp) return;
  clp = lp;
  cip = clp + 3;
}

// GOSUB 行番号|"ラベル"
static inline void igosub(void) {
  uint8_t* lp = resolveJumpTarget();
  if (!lp) return;

  if (TB_UNLIKELY(gstki >= MAX_GSTK)) {
    err = ERR_GSTKOF;
    return;
  }
  gstk[gstki++] = {clp, cip};
  clp = lp;
  cip = clp + 3;
}

// RETURN
static TB_ALWAYS_INLINE void ireturn(void) {
  if (TB_UNLIKELY(gstki == 0U)) {
    err = ERR_GSTKUF;
    return;
  }
  --gstki;
  clp = gstk[gstki].clp;
  cip = gstk[gstki].cip;
}

// FOR 変数 = 開始値 TO 終了値 [STEP 増分]
// 【高速化】: NEXT 復帰時に毎ループ `:` や行末遷移・コメントを処理する無駄を省くため、
//             FOR 登録時点でループ本体先頭コマンドのアドレスを事前解決して保存します。
static void ifor(void) {
  uint8_t op = *cip++;
  if (op != I_VAR && op != I_VAR_EXT) {
    err = ERR_FORWOV;
    return;
  }
  uint16_t index = decodeVarIndex(op, *cip);
  ivar();
  if (err) return;

  if (*cip != I_TO) {
    err = ERR_FORWOTO;
    return;
  }
  cip++;
  int16_t vto = iexp();
  if (err) return;

  int16_t vstep = 1;
  if (*cip == I_STEP) {
    cip++;
    vstep = iexp();
    if (err) return;
  }

  if (TB_UNLIKELY(lstki >= MAX_LSTK)) {
    err = ERR_LSTKOF;
    return;
  }

  uint8_t* loop_clp = clp;
  uint8_t* loop_cip = cip;
  if (*cip == I_COLON) {
    loop_cip = cip + 1;
  } else if ((*cip == I_EOL || *cip == I_REM || *cip == I_SQUOT) &&
             cip >= listbuf && cip < (listbuf + SIZE_LIST) && *clp) {
    uint8_t* next_clp = clp + *clp;
    if (*next_clp && getlineno(next_clp) > getlineno(clp)) {
      loop_clp = next_clp;
      loop_cip = next_clp + 3;
    }
  }
  lstk[lstki++] = {loop_clp, loop_cip, vto, vstep, index};
}

// NEXT 変数 (int32_t 加算判定により 32767/-32768 境界での16bitラップ暴走を完全防止)
static TB_ALWAYS_INLINE void inext(void) {
  if (TB_UNLIKELY(lstki == 0U)) {
    err = ERR_LSTKUF;
    return;
  }

  ForStack& f = lstk[lstki - 1];
  uint8_t op = *cip++;
  if (op != I_VAR && op != I_VAR_EXT) {
    err = ERR_NEXTWOV;
    return;
  }
  uint16_t next_index = decodeVarIndex(op, *cip++);
  if (TB_UNLIKELY(next_index != f.index)) {
    err = ERR_NEXTUM;
    return;
  }

  int32_t vstep = (int32_t)f.vstep;
  int32_t next_val = (int32_t)var[f.index] + vstep;
  if (vstep > 0 ? (next_val > (int32_t)f.vto) : (vstep < 0 && next_val < (int32_t)f.vto)) {
    if (next_val > 32767) next_val = 32767;
    else if (next_val < -32768) next_val = -32768;
    var[f.index] = (int16_t)next_val;
    --lstki;
    return;
  }
  var[f.index] = (int16_t)next_val;
  clp = f.clp;
  cip = f.cip;
}

// 現在行の末尾 (I_EOL) まで高速スキップ
// プログラム領域内では行長 (*clp) を用いて O(1) で直接ジャンプし、
// ダイレクトモードでも I_REM / I_SQUOT 生コメント本文の OOB 暴走を防止します。
static void iskip(void) {
  if (TB_LIKELY(cip >= listbuf && cip < (listbuf + SIZE_LIST) && *clp)) {
    cip = clp + *clp - 1;
    return;
  }
  while (*cip != I_EOL) {
    switch (*cip) {
      case I_REM:
      case I_SQUOT:
        cip += cip[1] + 2;
        return;
      case I_STR:
        cip += cip[1] + 2;
        break;
      case I_NUM:
      case I_HEXNUM:
      case I_BINNUM:
        cip += 3;
        break;
      case I_VAR:
      case I_VAR_EXT:
        cip += 2;
        break;
      default:
        cip++;
        break;
    }
  }
}

// IF 条件式 ステートメント [ELSE ステートメント] (1パス高速トークン走査)
static inline void iif(void) {
  int16_t condition = iexp();
  if (err) {
    err = ERR_IFWOC;
    return;
  }
  if (condition) return;

  while (*cip != I_EOL) {
    switch (*cip) {
      case I_ELSE:
        cip++;
        return;
      case I_IF:
        iskip();
        return;
      case I_REM:
      case I_SQUOT:
        cip += cip[1] + 2;
        return;
      case I_STR:
        cip += cip[1] + 2;
        break;
      case I_NUM:
      case I_HEXNUM:
      case I_BINNUM:
        cip += 3;
        break;
      case I_VAR:
      case I_VAR_EXT:
        cip += 2;
        break;
      default:
        cip++;
        break;
    }
  }
}

// END コマンド: 行ポインタをプログラム終端へ O(1) 移動
static inline void iend(void) {
  clp = getListEnd();
}

// ----------------------------------------------------------------------------
// P-CODE 実行ディスパッチャ (iexe)
//   - 32ステートメント周期に間引いた軽量ブレーク監視へ一元化 (行毎の冗長ポーリング撤去)
//   - プログラム領域内でのインライン次行フォールスルー遷移によりループを高速実行
// ----------------------------------------------------------------------------
static uint8_t* iexe(void) {
  err = ERR_OK;
  expr_depth = 0;
  uint8_t break_tick = 0;

  while (1) {
    while (*cip != I_EOL) {
      if (TB_UNLIKELY((++break_tick & 0x1FU) == 0U) && isBreak()) {
        return NULL;
      }

      switch (*cip++) {
        case I_STR:        ilabel();       break;
        case I_GOTO:       igoto();        break;
        case I_GOSUB:      igosub();       break;
        case I_RETURN:     ireturn();      break;
        case I_FOR:        ifor();         break;
        case I_NEXT:       inext();        break;
        case I_IF:         iif();          break;
        case I_ELSE:       iskip();        break;
        case I_SQUOT:
        case I_REM:        cip += *cip + 1; break;
        case I_END:
          iend();
          return clp;

        case I_VAR:
        case I_VAR_EXT:    ivar();         break;
        case I_ARRAY:      iarray();       break;
        case I_LET:        ilet();         break;
        case I_QUEST:
        case I_PRINT:      iprint();       break;
        case I_INPUT:      iinput();       break;
        case I_POKE:       ipoke();        break;

        case I_CLS:        icls();         break;
        case I_GCLS:       igcls();        break;
        case I_WAIT:       iwait();        break;
        case I_CLT:        iclt();         break;
        case I_LOCATE:     ilocate();      break;
        case I_COLOR:      icolor();       break;
        case I_GCOLOR:     igcolor();      break;
        case I_ATTR:       iattr();        break;
        case I_REFLESH:    tb_hal_redraw(); break;
        case I_CSCROLL:    icscroll();     break;
        case I_GSCROLL:    igscroll();     break;
        case I_WIDTH:      iwidth();       break;
        case I_SCREEN:     iscreen();      break;
        case I_CONSOLE:    iconsole();     break;
        case I_CONFIG:     iconfig();      break;
        case I_SAVECONFIG: isaveconfig();  break;

        case I_GPIO:       igpio();        break;
        case I_DOUT:       idwrite();      break;
        case I_POUT:       ipwm();         break;
        case I_SHIFTOUT:   ishiftOut();    break;
        case I_I2CCLK:     ii2cclk();      break;
        case I_SWRITE:     iswrite();      break;
        case I_SPRINT:     iprint(CDEV_SERIAL); break;
        case I_SOPEN:      isopen();       break;
        case I_SCLOSE:     isclose();      break;
        case I_SMODE:      ismode();       break;

        case I_TONE:       itone();        break;
        case I_NOTONE:     inotone();      break;
        case I_PLAY:       iplay();        break;
        case I_TEMPO:      itempo();       break;

        case I_SETDATE:    isetDate();     break;
        case I_GETDATE:    igetDate();     break;
        case I_GETTIME:    igetTime();     break;
        case I_DATE:       idate();        break;

        case I_PSET:       ipset();        break;
        case I_LINE:       iline();        break;
        case I_CIRCLE:     icircle();      break;
        case I_RECT:       irect();        break;
        case I_BITMAP:     ibitmap();      break;
        case I_GPRINT:     igprint();      break;
        case I_SETKANJI:   isetkanji();    break;
        case I_KANJI:      ikanji();       break;

        case I_EEPFORMAT:  ieepformat();   break;
        case I_EEPWRITE:   ieepwrite();    break;
        case I_BANK:       ibank();        break;
        case I_FWRITE:     ifwrite();      break;
        case I_LDBMP:      ildbmp();       break;
        case I_DWBMP:      idwbmp();       break;
        case I_MKDIR:      imkdir();       break;
        case I_RMDIR:      irmdir();       break;
        case I_REMOVE:     iremove();      break;
        case I_BSAVE:      ibsave();       break;
        case I_BLOAD:      ibload();       break;
        case I_CAT:        icat();         break;

        case I_CLV:        inew(2);        break;
        case I_NEW:
          inew(0);
          return clp;
        case I_INFO:       iinfo();        break;
        case I_EXPORT:     iexport();      break;
        case I_FILES:      ifiles();       break;
        case I_ERASE:      ierase();       break;
        case I_SAVE:       isave();        break;
        case I_LOAD:
        case I_LRUN:       ilrun();        break;
        case I_LIST:
          tb_hal_show_curs(0);
          ilist();
          tb_hal_show_curs(1);
          break;

        case I_RUN:
        case I_RENUM:
        case I_DELETE:
          err = ERR_COM;
          return NULL;

        case I_COLON:
        case I_OK:
          break;

        default:
          cip--;
          if (*cip >= I_PA0 && *cip <= I_PC15) {
            igpio();
            break;
          }
          err = ERR_SYNTAX;
          break;
      }

      if (TB_UNLIKELY(err != ERR_OK)) {
        return NULL;
      }
    }

    // プログラム領域実行中は irun() へ戻らず、そのまま次の行へ直接フォールスルー遷移
    if (TB_LIKELY(cip >= listbuf && cip < (listbuf + SIZE_LIST) && *clp)) {
      uint8_t* next_clp = clp + *clp;
      if (TB_UNLIKELY(next_clp >= (listbuf + SIZE_LIST) || *next_clp == 0U ||
                      getlineno(next_clp) <= getlineno(clp))) {
        return next_clp;
      }
      clp = next_clp;
      cip = clp + 3;
      if (TB_UNLIKELY((++break_tick & 0x1FU) == 0U) && isBreak()) {
        return NULL;
      }
      continue;
    }
    break;
  }
  return clp + *clp;
}

// RUN プログラム実行制御ハンドラ
static void irun(uint8_t* start_clp = NULL) {
  clearLineCache();
  prevPressKey = 0;
  gstki = 0;
  lstki = 0;

  global_len = TB_MML_LEN_DEFAULT;
  global_dot = 0;
  global_oct = TB_MML_OCT_DEFAULT;
  global_vol = TB_MML_VOL_DEFAULT;

  clp = (start_clp != NULL) ? start_clp : listbuf;

  while (clp >= listbuf && clp < (listbuf + SIZE_LIST) && *clp >= 4U) {
    uint8_t* cur_clp = clp;
    int16_t cur_line = getlineno(clp);
    cip = clp + 3;
    uint8_t* lp = iexe();
    if (err || !lp) return;

    if (lp < listbuf || lp >= (listbuf + SIZE_LIST) || *lp == 0U) {
      break;
    }
    if (clp == cur_clp && lp == cur_clp + *cur_clp) {
      if (getlineno(lp) <= cur_line) {
        break;
      }
    }
    clp = lp;
  }
}

// ダイレクトモード（行番号なし即時入力）コマンドディスパッチャ
static uint8_t icom(void) {
  uint8_t rc = 1;
  cip = ibuf;

  switch (*cip++) {
    case I_LOAD:
      ilrun();
      break;
    case I_LRUN:
      if (ilrun()) {
        tb_hal_show_curs(0);
        irun(clp);
        tb_hal_show_curs(1);
      }
      break;
    case I_RUN:
      tb_hal_show_curs(0);
      irun();
      tb_hal_show_curs(1);
      break;
    case I_RENUM:
      irenum();
      break;
    case I_DELETE:
      idelete();
      break;
    case I_REM:
    case I_SQUOT:
    case I_OK:
      rc = 0;
      break;
    default:
      cip--;
      tb_hal_show_curs(0);
      iexe();
      tb_hal_show_curs(1);
      break;
  }
  return rc;
}

// エラーメッセージおよび「OK」プロンプトの出力
static void error(uint8_t flgCmd) {
  tb_hal_show_curs(0);
  if (err) {
    const char* msg = (err < ERR_COUNT) ? errmsg[err] : "Unknown error";
    if (cip >= listbuf && cip < (listbuf + SIZE_LIST) && clp && *clp && !flgCmd) {
      c_puts(msg);
      c_puts(" in ");
      putnum(getlineno(clp), 0);
      newline();

      putnum(getlineno(clp), 0);
      c_putch(' ');
      putlist(clp + 3);
      newline();
    } else {
      c_puts(msg);
      newline();
    }
  }
  c_puts(errmsg[ERR_OK]);
  newline();
  err = ERR_OK;
  tb_hal_show_curs(1);
}

// ============================================================================
// TinyBasic インタプリタ起動エントリポイント & REPL メインループ (`tinybasic.h`)
// ============================================================================
void basic(void) {
  // 1. プラットフォームHAL初期化とプログラム・変数領域のクリア
  kEolDummy = I_EOL;
  tb_hal_init();
  BOOT_STAGE(13, "inew(0) start");
  inew(0);

  // 2. 起動画面消去とバナー出力 (未設定cipを参照しない安全なHAL直接呼び出し)
  BOOT_STAGE(14, "banner output start");
  tb_hal_cls(0, 0);
  tb_hal_show_curs(0);
  c_puts("TOYOSHIKI TINY BASIC");
  newline();
  c_puts(TB_STR_EDITION " " TB_STR_VERSION);
  newline();
  err = ERR_OK;
  error(0);
  tb_hal_show_curs(1);

  // 3. 自動起動プログラム (CONFIG 2 で設定されたスロット) の実行
  int16_t autorun_no = tb_hal_get_autorun_prog();
  if (autorun_no >= 0 && loadPrg((uint16_t)autorun_no, 0) == 0) {
    tb_hal_show_curs(0);
    irun();

    newline();
    c_puts("Autorun No.");
    putnum(autorun_no, 0);
    c_puts(" done.");
    newline();
    err = ERR_OK;
  }

  // 4. REPL (Read - Eval - Print Loop) 対話入力ループ
  BOOT_STAGE(15, "REPL loop ready");
  tb_hal_show_curs(1);
  while (1) {
    char* textline = NULL;
    if (!tb_hal_edit_screen(&textline) || !textline) {
      continue;
    }

    size_t tlen = strlen(textline);
    if (tlen == 0U) {
      newline();
      continue;
    }
    if (tlen >= SIZE_LINE) {
      err = ERR_LONG;
      newline();
      error(0);
      continue;
    }

    memcpy(lbuf, textline, tlen + 1U);
    tlimR(lbuf);
    newline();

    // テキスト行を中間コード(P-CODE)へ変換
    uint8_t len = toktoi();
    if (err) {
      error(1);
      continue;
    }

    // 先頭が行番号ならプログラム領域へ登録・更新・削除
    if (*ibuf == I_NUM) {
      *ibuf = len;
      inslist();
      if (err) {
        error(0);
      }
      continue;
    }

    // 行番号なしの場合はダイレクトコマンドとして即時実行
    if (icom()) {
      error(0);
    }
  }
}
