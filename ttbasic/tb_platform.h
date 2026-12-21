// ============================================================================
// 豊四季Tiny BASIC プラットフォーム抽象化レイヤ (HAL) 標準インターフェース
// ファイル名: tb_platform.h
//
// 【移植ガイド】
//   TinyBasic本体 (tinybasic.cpp) は本ヘッダに宣言された `tb_hal_*` 関数群のみを
//   介してハードウェアへアクセスします。
//   STM32F103以外のマイコン (STM32F4/G4/H7, ESP32, RP2040, RISC-V, AVR) や
//   PC環境へ移植する際は、`tinybasic.cpp` を一切書き換えることなく、
//   `tb_platform_stm32.cpp` に相当するターゲット用実装ファイルを1つ作成するだけで
//   移植が完了します（未対応周辺機能は `ERR_NOT_SUPPORTED` を返すスタブで動作します）。
//
// 【高速化・省メモリ設計】
//   - 仮想関数テーブル(vtable)や動的コールバック登録を排し、静的リンクによる直接呼び出しを
//     採用することで、RAM消費ゼロ・最小コールオーバーヘッドを実現しています。
//   - P-CODE実行の最頻パス（算術演算・変数/配列アクセス・制御構文・メモリバッファ出力）は
//     HAL呼び出しを一切伴わず `tinybasic.cpp` 内部のレジスタ処理のみで完結します。
// ============================================================================

#ifndef TB_PLATFORM_H_
#define TB_PLATFORM_H_

#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include "tinybasic_config.h"

// エラーコード定義の読み込み (TTBAS_LIB非存在環境への単体移植時は標準定義へ自動フォールバック)
#if defined(__has_include)
  #if __has_include("ttbasic_error.h")
    #include "ttbasic_error.h"
    #define TB_HAS_EXT_ERROR_H 1
  #endif
#endif

#ifndef TB_HAS_EXT_ERROR_H
enum ErrorInfo : uint8_t {
  ERR_OK = 0,
  ERR_DIVBY0,
  ERR_VOF,
  ERR_SOR,
  ERR_IBUFOF, ERR_LBUFOF,
  ERR_GSTKOF, ERR_GSTKUF,
  ERR_LSTKOF, ERR_LSTKUF,
  ERR_NEXTWOV, ERR_NEXTUM, ERR_FORWOV, ERR_FORWOTO,
  ERR_LETWOV, ERR_IFWOC,
  ERR_ULN,
  ERR_PAREN, ERR_VWOEQ,
  ERR_COM,
  ERR_VALUE,
  ERR_RANGE,
  ERR_NOPRG,
  ERR_SYNTAX,
  ERR_SYS,
  ERR_CTR_C,
  ERR_LONG,
  ERR_EEPROM_OUT_SIZE,
  ERR_EEPROM_BAD_ADDRESS,
  ERR_EEPROM_BAD_FLASH,
  ERR_EEPROM_NOT_INIT,
  ERR_EEPROM_NO_VALID_PAGE,
  ERR_FILE_WRITE,
  ERR_FILE_READ,
  ERR_GPIO,
  ERR_LONGPATH,
  ERR_FILE_OPEN,
  ERR_SD_NOT_READY,
  ERR_BAD_FNAME,
  ERR_NOT_SUPPORTED,
  ERR_MML,
  ERR_BAD_ADDRESS,
  ERR_COUNT
};
extern const char* const errmsg[];
#endif

// ============================================================================
// 1. システム初期化・時間計測・乱数・メモリ診断
// ============================================================================

// ハードウェア一括初期化 (ピン設定・設定ロード・画面確保・サウンド/SD/I2C初期化)
void tb_hal_init(void);

// 起動時の自動実行プログラムスロット番号を取得 (-1: 自動起動なし, 0～: スロット番号)
int16_t tb_hal_get_autorun_prog(void);

// システム起動からの経過ミリ秒を取得 (TICK / CLT 用)
uint32_t tb_hal_millis(void);

// 指定ミリ秒のウェイトを実行 (WAIT / MML休符 用)
void tb_hal_delay_ms(uint32_t ms);

// 疑似乱数シードの設定・0 以上 max_val 未満の疑似乱数取得 (RND 用)
void tb_hal_random_seed(uint32_t seed);
int16_t tb_hal_random(int16_t max_val);

// プラットフォーム固有のメモリ情報(Stack/Heap/Free RAM等)をメイン画面へ出力 (SYSINFO 用)
void tb_hal_sysinfo(void);

// ============================================================================
// 2. コンソール・行エディタ・テキスト画面制御
// ============================================================================

// 指定論理デバイス (CDEV_SCREEN / CDEV_SERIAL / CDEV_GSCREEN / CDEV_SDFILES) へ1バイト出力
void tb_hal_putch(uint8_t c, uint8_t devno);

// 指定論理デバイスへNUL終端文字列を高速一括出力 (カーソル点滅抑止付き)
void tb_hal_puts(const char* s, uint8_t devno);

// 指定論理デバイスへ改行を出力
void tb_hal_newline(uint8_t devno);

// PRINT命令完了時の画面反映フック (OLEDフレームバッファ転送等、不要環境では空実装)
void tb_hal_flush(uint8_t devno);

// ブロッキング1文字キー入力 (入力があるまで待機して文字コードを返す)
uint8_t tb_hal_getch(void);

// ノンブロッキングキー入力確認 (押下中のキー文字コードを返す。未入力時は 0)
uint8_t tb_hal_kbhit(void);

// カーソル表示制御 (0: 非表示, 1: 表示)
void tb_hal_show_curs(uint8_t visible);

// 入力エラー時のビープ音出力
void tb_hal_beep(void);

// カーソルを1文字戻して削除 (INPUT数値入力時のBackSpace処理用)
void tb_hal_bs_char(void);

// フルスクリーン/行エディタ入力を実行し、確定時(戻り値!=0)に入力文字列ポインタを *out_text に返す
uint8_t tb_hal_edit_screen(char** out_text);

// 単一行テキスト入力を実行 (GETS関数用。Ctrl+C中断時は 0 を返す)
uint8_t tb_hal_edit_line(char** out_text);

// 画面消去 (CLS [mode]: 戻り値は ErrorInfo、正常時 ERR_OK)
uint8_t tb_hal_cls(int16_t mode, uint8_t has_mode);

// カーソル位置移動 (LOCATE x, y: 画面サイズに応じたクランプ処理を含む)
void tb_hal_locate(int16_t x, int16_t y);

// テキスト文字色・背景色の設定 (COLOR fc [, bc]: 戻り値は ErrorInfo)
uint8_t tb_hal_color(int16_t fc, int16_t bc);

// 文字表示属性の設定 (ATTR attr)
void tb_hal_attr(int16_t attr);

// 画面全体の再描画 (REDRAW)
void tb_hal_redraw(void);

// テキスト領域のスクロール (CSCROLL x1, y1, x2, y2, dir: 戻り値は ErrorInfo)
uint8_t tb_hal_cscroll(int16_t x1, int16_t y1, int16_t x2, int16_t y2, int16_t dir);

// 現在のテキスト画面サイズ取得 (CW, CH)
int16_t tb_hal_get_cwidth(void);
int16_t tb_hal_get_cheight(void);

// テキスト画面上の指定座標の文字コード取得 (VPEEK(x, y))
int16_t tb_hal_vpeek(int16_t x, int16_t y);

// シリアルターミナル画面サイズ変更 (WIDTH w, h: 戻り値は ErrorInfo)
uint8_t tb_hal_width(int16_t w, int16_t h);

// スクリーンモード・回転向きの切替 (SCREEN mode [, rt]: rt省略時は rt = -1)
uint8_t tb_hal_screen(int16_t mode, int16_t rt);

// コンソール出力先の切替 (CONSOLE mode: CON_MODE_DEVICE / CON_MODE_SERIAL)
uint8_t tb_hal_console(int16_t mode);

// システム環境設定値の変更・即時反映 (CONFIG item, val [, val2, val3])
uint8_t tb_hal_config(int16_t item, int16_t val, int16_t val2, int16_t val3, uint8_t has_ext);

// システム環境設定値の不揮発メモリ保存 (SAVECONFIG)
uint8_t tb_hal_saveconfig(void);

// ============================================================================
// 3. 仮想メモリ空間マッピング用ハードウェアバッファ参照
//    (範囲外または該当デバイス非搭載時は NULL を返す)
// ============================================================================

// テキストVRAM領域内のオフセット (0 ～) に対応する実メモリアドレスと実サイズを取得
uint8_t* tb_hal_get_vram(uint16_t offset);
uint16_t tb_hal_get_vram_size(void);

// フォントROM領域内のオフセット (0 ～) に対応する実メモリアドレスを取得
uint8_t* tb_hal_get_font_rom(uint16_t offset);

// グラフィックVRAM領域内のオフセット (0 ～) に対応する実アドレスと実サイズを取得
uint8_t* tb_hal_get_gram(uint16_t offset);
uint16_t tb_hal_get_gram_size(void);

// 不揮発プログラム保存バンク (bank_no, offset 0 ～ V_PRG2_SIZE-1) の実アドレスを取得
uint8_t* tb_hal_get_prg2(uint16_t bank_no, uint16_t offset);

// ============================================================================
// 4. 2Dグラフィック描画・日本語漢字フォント制御
// ============================================================================

// グラフィック画面のピクセル幅・高さ取得 (GW, GH: 無効時は 0)
int16_t tb_hal_get_gwidth(void);
int16_t tb_hal_get_gheight(void);

// グラフィック画面の消去 (GCLS)
void tb_hal_gcls(void);

// グラフィック描画色の設定 (GCOLOR fc, bc)
uint8_t tb_hal_gcolor(int16_t fc, int16_t bc);

// ピクセル描画 (PSET x, y, c)
uint8_t tb_hal_pset(int16_t x, int16_t y, int16_t c);

// 直線描画 (LINE x1, y1, x2, y2, c)
uint8_t tb_hal_line(int16_t x1, int16_t y1, int16_t x2, int16_t y2, int16_t c);

// 円描画 (CIRCLE x, y, r, c, fill)
uint8_t tb_hal_circle(int16_t x, int16_t y, int16_t r, int16_t c, int16_t fill);

// 矩形描画 (RECT x1, y1, x2, y2, c, fill)
uint8_t tb_hal_rect(int16_t x1, int16_t y1, int16_t x2, int16_t y2, int16_t c, int16_t fill);

// ビットマップ描画 (BITMAP x, y, adr, index, w, h, scale, color, mode)
uint8_t tb_hal_bitmap(int16_t x, int16_t y, uint8_t* adr, int16_t index,
                      int16_t w, int16_t h, int16_t scale, int16_t color, int16_t mode);

// グラフィック領域スクロール (GSCROLL x1, y1, x2, y2, dir)
uint8_t tb_hal_gscroll(int16_t x1, int16_t y1, int16_t x2, int16_t y2, int16_t dir);

// グラフィック画素読み取り・領域判定 (GPEEK / GINP)
int16_t tb_hal_gpeek(int16_t x, int16_t y, uint8_t* out_err);
int16_t tb_hal_ginp(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c, uint8_t* out_err);

// GPRINT 開始時のグラフィック有効判定および描画カーソル座標設定
uint8_t tb_hal_gprint_begin(int16_t x, int16_t y);
uint8_t tb_hal_is_gfx_active(void);

// 漢字フォントデータ取得 (KFONT)・半角全角変換 (ZEN)・漢字描画 (SETKANJI / KANJI)
int16_t tb_hal_kfont(uint8_t* dst, uint16_t dst_size, uint16_t sjis, int16_t fsize, uint8_t* out_err);
uint16_t tb_hal_hantozen(uint16_t sjis);
uint8_t tb_hal_setkanji(int16_t fsize, int16_t xtd, int16_t dw, int16_t dh, int16_t limit_x);
uint8_t tb_hal_draw_kanji(int16_t x, int16_t y, char* sjis_str);

// ============================================================================
// 5. GPIO・ADC・PWM・シリアル・I2C ペリフェラル制御
// ============================================================================

// GPIOピンモード設定 (pin: 0..TB_MAX_PIN_NO, mode: TbPinMode)
uint8_t tb_hal_gpio_mode(uint8_t pin, uint8_t mode);

// デジタル出力 (OUT pin, val)
uint8_t tb_hal_gpio_write(uint8_t pin, uint8_t val);

// デジタル入力 (IN(pin))
int16_t tb_hal_gpio_read(uint8_t pin, uint8_t* out_err);

// アナログADC入力 (ANA(pin))
int16_t tb_hal_adc_read(uint8_t pin);

// PWMパルス出力 (POUT pin, duty[0..4095], freq[Hz])
uint8_t tb_hal_pwm_write(uint8_t pin, uint16_t freq, uint16_t duty);

// シフトレジスタ入出力・パルス幅計測 (SHIFTOUT / SHIFTIN / PULSEIN)
uint8_t tb_hal_shift_out(uint8_t data_pin, uint8_t clk_pin, uint8_t bit_order, uint8_t val);
int16_t tb_hal_shift_in(uint8_t data_pin, uint8_t clk_pin, uint8_t bit_order, uint8_t lgc);
int16_t tb_hal_pulse_in(uint8_t pin, uint8_t mode, uint16_t timeout_ms, uint16_t scale);

// I2Cマスター送受信・バスクロック設定 (I2CW / I2CR / I2CCLK)
int16_t tb_hal_i2c_write(uint8_t i2c_adr, const uint8_t* cptr, uint16_t clen,
                         const uint8_t* ptr, uint16_t len);
int16_t tb_hal_i2c_read(uint8_t i2c_adr, const uint8_t* sdptr, uint16_t sdlen,
                        uint8_t* rdptr, uint16_t rdlen);
void tb_hal_i2c_clock(uint16_t clk_khz);

// 外部シリアル通信制御 (SOPEN / SCLOSE / SWRITE / SREAD / SREADY / SMODE)
void tb_hal_serial_open(uint32_t baud);
void tb_hal_serial_close(void);
void tb_hal_serial_write(uint8_t c);
int16_t tb_hal_serial_read(void);
int16_t tb_hal_serial_available(void);
void tb_hal_serial_mode(uint8_t mode, uint32_t baud);
void tb_hal_serial_allow_ctrl(uint8_t flg);

// ============================================================================
// 6. サウンド出力・RTC (リアルタイムクロック)
// ============================================================================

// 単音再生・停止 (TONE / NOTONE / PLAY)
void tb_hal_tone(uint16_t freq, uint16_t duration_ms, uint8_t vol);
void tb_hal_notone(void);

// RTC現在日時取得・設定 (標準C <time.h> の struct tm 形式で受け渡し)
uint8_t tb_hal_rtc_get(struct tm* out_tm);
uint8_t tb_hal_rtc_set(const struct tm* in_tm);

// ============================================================================
// 7. 不揮発ストレージ (内蔵Flash / 仮想EEPROM / SDファイルシステム)
// ============================================================================

// 内蔵Flashプログラムスロット操作
uint8_t tb_hal_flash_slot_num(void);
uint8_t tb_hal_flash_is_exist(uint8_t slot);
uint8_t* tb_hal_flash_get_addr(uint8_t slot);
uint8_t tb_hal_flash_save(uint8_t slot, uint8_t* src_listbuf);
uint8_t tb_hal_flash_load(uint8_t slot, uint8_t* dst_listbuf);
uint8_t tb_hal_flash_erase(uint8_t slot);
void tb_hal_flash_write_word(uint16_t bank_no, uint16_t offset, uint16_t data);

// 仮想EEPROM操作 (EEPFORMAT / EEPWRITE / EEPREAD)
uint8_t tb_hal_eeprom_format(void);
uint8_t tb_hal_eeprom_write(uint16_t adr, uint16_t data);
uint8_t tb_hal_eeprom_read(uint16_t adr, uint16_t* out_data);

// ファイルシステム (SDカード等) 操作 (戻り値は ErrorInfo、正常時 ERR_OK)
uint8_t tb_hal_sd_is_enabled(void);
uint8_t tb_hal_sd_open_read(char* fname);
uint8_t tb_hal_sd_open_write(char* fname);
void tb_hal_sd_close(void);
int16_t tb_hal_sd_read_line(char* dst_lbuf, size_t max_len);
int16_t tb_hal_sd_read_byte(void);
uint8_t tb_hal_sd_write_byte(uint8_t c);
uint8_t tb_hal_sd_seek(uint32_t pos);
uint8_t tb_hal_sd_save_bin(char* fname, uint8_t* src, uint16_t size);
uint8_t tb_hal_sd_load_bin(char* fname, uint8_t* dst, uint16_t max_size);
int8_t tb_hal_sd_is_text(char* fname, uint8_t* out_err);
uint8_t tb_hal_sd_flist(char* dir, char* wildcard);
uint8_t tb_hal_sd_mkdir(char* fname);
uint8_t tb_hal_sd_rmdir(char* fname);
uint8_t tb_hal_sd_remove(char* fname);
int16_t tb_hal_sd_text_out(char* fname, int16_t start_line, uint8_t* out_err);
uint8_t tb_hal_sd_load_bmp(char* fname, uint8_t* dst, int16_t x, int16_t y,
                           int16_t w, int16_t h, int16_t mode);
uint8_t tb_hal_sd_draw_bmp(char* fname, int16_t x, int16_t y, int16_t bx, int16_t by,
                           int16_t w, int16_t h, int16_t mode, uint8_t has_crop);

#endif  // TB_PLATFORM_H_
