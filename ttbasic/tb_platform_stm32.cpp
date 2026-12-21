// ============================================================================
// 豊四季Tiny BASIC ハードウェア抽象化レイヤ (HAL) STM32F103 / STM32duino 実装
// ファイル名: tb_platform_stm32.cpp
//
// 【役割と設計方針】
//   本ファイルは、`tb_platform.h` で規定された標準HALインターフェースの
//   STM32F103 (STM32duino) 向け具体実装です。
//   画面制御 (シリアル / NTSC / OLED / TFT)、GPIO/ADC/PWM、I2C、内蔵Flash/仮想EEPROM、
//   SDカード、日本語SJISフォント (SDSfonts)、内蔵RTC、サウンド出力といった
//   ハードウェアおよび外部ライブラリ依存コードをすべて本ファイルに隔離・集約しています。
//
//   他マイコン (ESP32, RP2040, STM32F4/G4, RISC-V 等) へ移植する際は、
//   `tinybasic.cpp` に手を加えず、本ファイルを参考にターゲット用の `tb_platform_*.cpp`
//   を実装するだけで移植できます。
// ============================================================================

#include <Arduino.h>
#include <stdlib.h>
#include <string.h>

#include "ttconfig.h"
#include "tb_platform.h"
#include "boot_log.h"
#include "ttbasic_types.h"
#include "tscreenBase.h"
#include "tTermscreen.h"
#include "sound.h"
#if USE_SD_CARD == 1
  #include <SDSfonts.h>
  #include "sdfiles.h"
#endif
#include <tFlashMan.h>

// 画面デバイス別ドライバの選択インクルード
#if USE_NTSC == 1
  #include "tTVscreen.h"
#elif USE_TFT == 1
  #include "tTFTScreen.h"
#elif USE_OLED == 1
  #include "tOLEDScreen.h"
#endif

// I2C通信ドライバの選択インクルード (ソフトウェアI2C / ハードウェアI2C)
#if I2C_USE_HWIRE == 0
  #include <SoftWire.h>
  static TwoWire SWire(SCL, SDA, SOFT_STANDARD);
  #define I2C_WIRE SWire
#else
  #include <Wire.h>
  #define I2C_WIRE Wire
#endif

// 内蔵RTCドライバのインクルード
#if USE_INNERRTC == 1
  #include <RTClock.h>
  // ※ sdfiles.cpp から extern RTClock rtc として参照されるため外部リンケージを維持
  RTClock rtc(RTC_CLOCK_SRC);
#endif

// SDカードのチップセレクトピン既定値 (ttconfig.h で未指定時は PA4)
#ifndef SD_CS
  #define SD_CS PA4
#endif

// STM32duino のピンモード値と TinyBasic 標準論理ピンモード値のコンパイル時整合性検証
static_assert((uint8_t)TB_PM_INPUT == (uint8_t)INPUT, "TB_PM_INPUT mismatch");
static_assert((uint8_t)TB_PM_OUTPUT == (uint8_t)OUTPUT, "TB_PM_OUTPUT mismatch");
static_assert((uint8_t)TB_PM_INPUT_PULLUP == (uint8_t)INPUT_PULLUP, "TB_PM_INPUT_PULLUP mismatch");
static_assert((uint8_t)TB_PM_INPUT_PULLDOWN == (uint8_t)INPUT_PULLDOWN, "TB_PM_INPUT_PULLDOWN mismatch");
static_assert((uint8_t)TB_PM_INPUT_ANALOG == (uint8_t)INPUT_ANALOG, "TB_PM_INPUT_ANALOG mismatch");
static_assert((uint8_t)TB_PM_OUTPUT_OD == (uint8_t)OUTPUT_OPEN_DRAIN, "TB_PM_OUTPUT_OD mismatch");

// ============================================================================
// フォント・画面・ストレージ管理オブジェクト
// ============================================================================

// デバイスフォント情報 (tTVscreen.h から extern uint16_t f_width/f_height として参照)
static constexpr const uint8_t* ttbasic_font = DEVICE_FONT;
uint16_t f_width = *(DEVICE_FONT + 0);
uint16_t f_height = *(DEVICE_FONT + 1);

// 漢字フォント描画設定情報
struct KfontInfo {
  uint8_t size;        // フォントドットサイズ (8～24)
  uint8_t xtd;         // 描画拡大倍率 (1～16)
  uint8_t s_w;         // 横文字間ドット数
  uint8_t s_h;         // 縦行間ドット数
  int16_t LimitRright; // 右端折り返しX座標
  int16_t fgcolor;     // 描画前景色
};

[[maybe_unused]] static KfontInfo KInf = {8, 1, 0, 0, 0, 7};

// コンソール・スクリーン状態管理
#define SCSIZE_MODE_SERIAL 0
static uint8_t* workarea = NULL;        // デバイススクリーン用動的確保ワークメモリ
static size_t   workarea_size = 0;      // デバイススクリーン用確保容量 (バイト)
#if USE_NTSC | USE_OLED | USE_TFT
static uint8_t* serial_workarea = NULL; // CONSOLE 1 一時切替用シリアルワークメモリ
static size_t   serial_workarea_size = 0;
#endif

#if USE_SCREEN_MODE == CON_MODE_SERIAL
static uint8_t scmode = 0;        // 0: シリアルコンソール有効
#else
static uint8_t scmode = 1;        // 1: デバイススクリーン有効
#endif

static uint8_t serialMode = DEF_SMODE;   // 0: USB CDC, 1: GPIO UART1
static uint8_t scSizeMode = 1;           // 現在の画面サイズモード
static uint8_t prv_scSizeMode = 1;       // 切替前の画面サイズモード退避用
static uint8_t scrt = 0;                 // 現在の画面回転向き
static uint8_t prv_scrt = 0;             // 切替前の画面回転向き退避用
static uint32_t defbaud = GPIO_S1_BAUD;  // UART1 ボーレート
static uint8_t lfgSerial1Opened = 0;     // SOPEN による Serial1 オープン状態フラグ

static tscreenBase* sc = NULL;           // 現在アクティブなコンソールスクリーンへのポインタ
static tTermscreen sc1;                  // シリアルターミナル用スクリーン実体

#if USE_NTSC == 1
static tTVscreen sc2;
#elif USE_TFT == 1
static tTFTScreen sc2;
#elif USE_OLED == 1
static tOLEDScreen sc2;
#endif

// SDカードファイル管理実体
#if USE_SD_CARD == 1
static sdfiles fs;
#endif

// STM32F103 内蔵フラッシュメモリ・仮想EEPROM管理 (128ページ × 1KB, 4ページ/スロット)
#define TB_FLASH_PAGE_NUM     128
#define TB_FLASH_PAGE_SIZE    1024
#define TB_FLASH_PAGE_PAR_PRG 4
#if USE_TFT == 1
  // TFT ILI9341 版はファーム本体が約111KBのため、128KB機で安全な3スロット (0～2) に自動制限
  #define TB_PLATFORM_FLASH_SAVE_NUM 3
#else
  // シリアル / NTSC / OLED 版は標準6スロット (0～5)
  #define TB_PLATFORM_FLASH_SAVE_NUM TB_FLASH_SAVE_NUM
#endif
static tFlashMan FlashMan(TB_FLASH_PAGE_NUM, TB_FLASH_PAGE_SIZE, TB_PLATFORM_FLASH_SAVE_NUM, TB_FLASH_PAGE_PAR_PRG);

// I2C設定クロック保持 (エラーリカバリ後の再適用用)
static uint32_t g_i2c_clock_hz = 100000UL;

// 軽量Xorshift32疑似乱数状態 (libc rand -> __assert_func -> fprintf/stdio 連鎖リンクを排除)
static uint32_t g_rng_state = 0x12345678UL;

// システム環境設定 (NTSC同期補正・キーボード配列・自動起動番号)
static SystemConfig CONFIG;

// ============================================================================
// STM32F103 GPIOピン機能テーブルと物理ピン番号変換
// ============================================================================

#define FNC_IN_OUT 1  // デジタル入出力対応ビット
#define FNC_PWM    2  // PWM出力対応ビット
#define FNC_ANALOG 4  // アナログ入力(ADC)対応ビット

// 使用デバイスと競合しない利用可能ピンの機能マスクテーブル (論理ピン 0:PA0 ～ 34:PC15)
#if USE_TFT == 1 || (USE_OLED == 1 && OLED_IFMODE == 1)
static const uint8_t pinFunc[TB_MAX_PIN_NO + 1] = {
    5, 5, 5, 5, 5, 5, 7, 7, 3, 3,  // PA0..PA9
    3, 0, 0, 1, 1, 1, 7, 7, 1, 1,  // PA10..PB3
    0, 0, 0, 0, 1, 0, 1, 0, 0, 0,  // PB4..PB13
    0, 0, 1, 0, 0,                 // PB14..PC15
};
#elif USE_NTSC == 1
static const uint8_t pinFunc[TB_MAX_PIN_NO + 1] = {
    5, 0, 5, 5, 5, 5, 7, 7, 3, 3,  // PA0..PA9
    3, 0, 0, 1, 1, 1, 7, 7, 1, 1,  // PA10..PB3
    0, 0, 0, 0, 1, 0, 1, 1, 1, 1,  // PB4..PB13
    1, 0, 1, 0, 0,                 // PB14..PC15
};
#else
static const uint8_t pinFunc[TB_MAX_PIN_NO + 1] = {
    5, 5, 5, 5, 5, 5, 7, 7, 3, 3,  // PA0..PA9
    3, 0, 0, 1, 1, 1, 7, 7, 1, 1,  // PA10..PB3
    1, 1, 0, 0, 1, 1, 1, 1, 1, 1,  // PB4..PB13
    1, 1, 1, 0, 0,                 // PB14..PC15
};
#endif

// 指定論理ピンが要求機能 (FNC_IN_OUT / FNC_PWM / FNC_ANALOG) をサポートするか判定
// 使用中の周辺機器ピン（サウンドPB9・キーボード(Chatpad PA2/PA3 または PS/2 PB4/PB5)・SDカードSPI1 PA4..PA7）を動的保護
static inline uint8_t isUseablePin(uint8_t pinno, uint8_t fnc) {
  if (pinno > TB_MAX_PIN_NO) return 0;
  // PB9 (論理ピン25): サウンドPWM (TIM4_CH4) 占有
  if (pinno == 25) return 0;
#if (USE_NTSC == 1 || USE_OLED == 1 || USE_TFT == 1)
  #if !defined(KEYBOARD_DEVICE) || (KEYBOARD_DEVICE == 1)
  // PA2 (2), PA3 (3): XboxChatpad (Serial2) 占有
  if (pinno == 2 || pinno == 3) return 0;
  #elif (KEYBOARD_DEVICE == 0)
  // PB4 (20), PB5 (21): PS/2キーボード (CLK/DATA) 占有
  if (pinno == 20 || pinno == 21) return 0;
  #endif
#endif
#if USE_SD_CARD == 1
  // PA4..PA7 (4..7): SDカード (SPI1) 占有
  if (pinno >= 4 && pinno <= 7) return 0;
#endif
  return (uint8_t)(pinFunc[pinno] & fnc);
}

// TinyBasic論理ピン番号 (0..34: PA0..PC15) を STM32duino の物理ピン定数へ変換
static inline uint8_t toPhysicalPin(uint8_t pinno) {
#if defined(ARDUINO_ARCH_STM32)
  static const uint8_t pin_map[TB_MAX_PIN_NO + 1] = {
      PA0, PA1, PA2, PA3, PA4, PA5, PA6, PA7, PA8, PA9, PA10, PA11, PA12, PA13, PA14, PA15,
      PB0, PB1, PB2, PB3, PB4, PB5, PB6, PB7, PB8, PB9, PB10, PB11, PB12, PB13, PB14, PB15,
      PC13, PC14, PC15
  };
  if (pinno < sizeof(pin_map)) {
    return pin_map[pinno];
  }
#endif
  return pinno;
}

// ============================================================================
// 1. システム初期化・時間計測・乱数・メモリ診断
// ============================================================================

void tb_hal_init(void) {
  BOOT_STAGE(5, "tb_hal_init() start");

  // JTAGピンを無効化しSWDのみ有効化 (PB4ピンをPS/2キーボード入力等として解放)
#if defined(ARDUINO_ARCH_STM32) && defined(__HAL_AFIO_REMAP_SWJ_NOJTAG)
  __HAL_RCC_AFIO_CLK_ENABLE();
  __HAL_AFIO_REMAP_SWJ_NOJTAG();
#endif
#if defined(PB4)
  pinMode(PB4, INPUT);
#endif
  BOOT_STAGE(6, "AFIO remap & PB4 done");

  // BOOT1ジャンパピンによる起動時シリアル強制モード判定 (オプション)
#if FLG_CHK_BOOT1 == 1
  if (digitalRead(PB2)) {
    scmode = 0;
    if (digitalRead(PA14)) {
      serialMode = 1;
    }
  }
#endif

  // 内蔵Flashの実搭載容量(64KB/128KB等)を同期し、システム環境設定(CONFIG)をロード
  BOOT_STAGE(7, "FlashMan.loadConfig() start");
  FlashMan.syncHardwareLimits();
  FlashMan.loadConfig(CONFIG);
  BOOT_LOG_VAL("CONFIG.STARTPRG", CONFIG.STARTPRG);

  // 画面表示・編集用ワークメモリの動的確保 (デバイス別に必要最小サイズのみ確保してSRAM節約)
  // NTSC モード1(224x216)は GVRAM(6048B) + テキストVRAM(999B) = 7047B を要するため十分量を確保
  BOOT_STAGE(8, "malloc(workarea) start");
#if USE_NTSC == 1
  size_t req_work = 7168;
  workarea = (uint8_t*)malloc(req_work);
  if (!workarea) {
    req_work = 3600;
    workarea = (uint8_t*)malloc(req_work);
  }
#elif USE_OLED == 1
  // OLED 128x64 は最大 21x8=168B (回転時 10x16=160B) のみ必要。CONSOLE 1 切替時は別途確保。
  size_t req_work = 256;
  workarea = (uint8_t*)malloc(req_work);
#elif USE_TFT == 1
  // TFT 320x240 6x8フォントは 53x30=1590B。CONSOLE 1 切替時は別途確保。
  size_t req_work = 1664;
  workarea = (uint8_t*)malloc(req_work);
#else
  size_t req_work = 2048;
  workarea = (uint8_t*)malloc(req_work);
#endif
  workarea_size = workarea ? req_work : 0;
  BOOT_LOG_HEX("workarea ptr", (uint32_t)(uintptr_t)workarea);
  BOOT_LOG_VAL("workarea size", (int32_t)workarea_size);
  BOOT_LOG_FREE_RAM();

  // コンソール・スクリーンデバイスの初期化
  BOOT_STAGE(9, "screen init start");
#if !(USE_NTSC | USE_OLED | USE_TFT)
  sc = &sc1;
  uint16_t init_w = TERM_W, init_h = TERM_H;
  if ((size_t)init_w * init_h > workarea_size) {
    init_w = 40;
    init_h = (workarea_size >= 40U) ? (uint16_t)(workarea_size / 40U) : 1;
  }
  sc1.init(init_w, init_h, SIZE_LINE, workarea);
#else
  sc = &sc2;
  scSizeMode = DEV_SCMODE;
  #if USE_NTSC == 1
  // 確保容量がモード1 (7047B) に満たない場合は自動的にモード2 (3505B) / 3 へ安全フォールバック
  if (scSizeMode == 1 && workarea_size < 7047U) scSizeMode = 2;
  if (scSizeMode == 2 && workarea_size < 3505U) scSizeMode = 3;
  #endif
  scrt = DEV_RTMODE;
  ((tGraphicScreen*)sc)->init(ttbasic_font, SIZE_LINE, CONFIG.KEYBOARD, workarea,
                              scSizeMode, DEV_RTMODE, CONFIG.NTSC_HPOS, CONFIG.NTSC_VPOS, DEV_IFMODE);
  KInf.LimitRright = (scmode || USE_TFT || USE_OLED) ? sc2.getGWidth() : 0;
#endif

  BOOT_STAGE(10, "Serial_mode & console switch");
  sc->Serial_mode(serialMode, defbaud);
  prv_scSizeMode = scSizeMode;
  prv_scrt = scrt;

#if USE_NTSC | USE_OLED | USE_TFT
  // 起動時設定がシリアルコンソール優先の場合はシリアル側へ切替
  if (scmode == 0) {
    tb_hal_console(CON_MODE_SERIAL);
  }
#endif

  // サウンド用タイマーPWMの初期化
  BOOT_STAGE(11, "dev_toneInit() start");
  dev_toneInit();

  // SDカードおよび漢字フォント管理の初期化
  BOOT_STAGE(12, "SD / I2C init start");
#if USE_SD_CARD == 1
  fs.init();
  SDSfonts.init(SD_CS);
#endif

  // I2Cバスの開始 (I2C接続OLED使用時はOLED初期化内で開始済みのためスキップ)
#if !(USE_OLED == 1 && DEV_IFMODE == 0)
  I2C_WIRE.begin();
#endif
  BOOT_LOG("tb_hal_init() completed");
}

int16_t tb_hal_get_autorun_prog(void) {
  return CONFIG.STARTPRG;
}

uint32_t tb_hal_millis(void) {
  return millis();
}

void tb_hal_delay_ms(uint32_t ms) {
  delay(ms);
}

void tb_hal_random_seed(uint32_t seed) {
  g_rng_state = (seed != 0UL) ? seed : 0x6D2B79F5UL;
}

int16_t tb_hal_random(int16_t max_val) {
  if (max_val <= 1) return 0;
  uint32_t x = g_rng_state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng_state = x;
  // Lemireの高速レンジ縮小 (除算命令なし・偏り極小)
  return (int16_t)(((uint32_t)(x & 0xFFFFUL) * (uint32_t)(uint16_t)max_val) >> 16);
}

// スタック先頭とヒープ末尾の差分から未使用SRAM容量を計測して出力
static void putHex16(uint16_t v) {
  char buf[5];
  for (uint8_t i = 0; i < 4; i++) {
    uint8_t h = (v >> (12 - i * 4)) & 0x0F;
    buf[i] = (char)(h <= 9 ? (h + '0') : (h + 'A' - 10));
  }
  buf[4] = '\0';
  tb_hal_puts(buf, CDEV_SCREEN);
}

static void putDec16(int16_t v) {
  char buf[8];
  uint8_t idx = 7;
  buf[idx] = '\0';
  uint16_t uv = (v < 0) ? (uint16_t)(-v) : (uint16_t)v;
  do {
    buf[--idx] = (char)((uv % 10) + '0');
    uv /= 10;
  } while (uv > 0);
  if (v < 0) buf[--idx] = '-';
  tb_hal_puts(&buf[idx], CDEV_SCREEN);
}

extern "C" char* sbrk(int incr);

void tb_hal_sysinfo(void) {
  volatile char top = 't';
  uintptr_t adr = (uintptr_t)&top;
  uintptr_t hadr = (uintptr_t)sbrk(0);
  int32_t free_ram = (adr >= hadr) ? (int32_t)(adr - hadr) : 0;

  tb_hal_puts("Stack Top:", CDEV_SCREEN);
  putHex16((uint16_t)(adr >> 16));
  putHex16((uint16_t)(adr & 0xFFFF));
  tb_hal_newline(CDEV_SCREEN);

  tb_hal_puts("Heap Top :", CDEV_SCREEN);
  putHex16((uint16_t)(hadr >> 16));
  putHex16((uint16_t)(hadr & 0xFFFF));
  tb_hal_newline(CDEV_SCREEN);

  tb_hal_puts("SRAM Free:", CDEV_SCREEN);
  putDec16((free_ram > 32767) ? 32767 : (int16_t)free_ram);
  tb_hal_newline(CDEV_SCREEN);
}

// ============================================================================
// 2. コンソール・行エディタ・テキスト画面制御
// ============================================================================

void tb_hal_putch(uint8_t c, uint8_t devno) {
  if (TB_LIKELY(devno == CDEV_SCREEN)) {
    sc->putch(c);
  } else if (devno == CDEV_SERIAL) {
    sc->Serial_write(c);
  }
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  else if (devno == CDEV_GSCREEN) {
    sc2.gputch(c);
  }
#endif
#if USE_SD_CARD == 1
  else if (devno == CDEV_SDFILES) {
    fs.putch(c);
  }
#endif
}

void tb_hal_puts(const char* s, uint8_t devno) {
  if (!s) return;
  if (TB_LIKELY(devno == CDEV_SCREEN)) {
    uint8_t prev_curs = sc->IsCurs();
    if (prev_curs) sc->show_curs(0);
    while (*s) sc->putch((uint8_t)*s++);
    if (prev_curs) sc->show_curs(1);
  } else {
    while (*s) tb_hal_putch((uint8_t)*s++, devno);
  }
}

void tb_hal_newline(uint8_t devno) {
  if (TB_LIKELY(devno == CDEV_SCREEN)) {
    sc->newLine();
  } else if (devno == CDEV_SERIAL) {
    sc->Serial_newLine();
  }
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  else if (devno == CDEV_GSCREEN) {
    sc2.gputch('\n');
  }
#endif
#if USE_SD_CARD == 1
  else if (devno == CDEV_SDFILES) {
    fs.putch('\x0d');
    fs.putch('\x0a');
  }
#endif
}

void tb_hal_flush(uint8_t devno) {
#if USE_OLED == 1
  if (devno == CDEV_SCREEN && scSizeMode != SCSIZE_MODE_SERIAL) {
    sc2.update();
  } else if (devno == CDEV_GSCREEN) {
    sc2.setBatch(false);
  }
#else
  (void)devno;
#endif
}

uint8_t tb_hal_getch(void) {
  return sc->get_ch();
}

uint8_t tb_hal_kbhit(void) {
  return sc->isKeyIn();
}

void tb_hal_show_curs(uint8_t visible) {
  sc->show_curs(visible);
}

void tb_hal_beep(void) {
  sc->beep();
}

void tb_hal_bs_char(void) {
  sc->movePosPrevChar();
  sc->delete_char();
}

uint8_t tb_hal_edit_screen(char** out_text) {
  uint8_t rc = sc->edit();
  if (rc && out_text) {
    *out_text = (char*)sc->getText();
  }
  return rc;
}

uint8_t tb_hal_edit_line(char** out_text) {
  uint8_t rc = sc->editLine();
  if (rc && out_text) {
    *out_text = (char*)sc->getText();
  }
  return rc;
}

uint8_t tb_hal_cls(int16_t mode, uint8_t has_mode) {
#if !(USE_OLED || USE_TFT || USE_NTSC)
  (void)mode;
  if (has_mode) return ERR_SYNTAX;
  sc->cls();
  sc->locate(0, 0);
  return ERR_OK;
#else
  (void)has_mode;
  if (mode < 0 || mode > 1) return ERR_VALUE;
  if (mode == 0) {
    sc->cls();
    sc->locate(0, 0);
  } else {
    sc2.gcls();
  }
  return ERR_OK;
#endif
}

void tb_hal_locate(int16_t x, int16_t y) {
  int16_t w = (int16_t)sc->getWidth();
  int16_t h = (int16_t)sc->getHeight();
  if (x >= w) x = w - 1;
  else if (x < 0) x = 0;
  if (y >= h) y = h - 1;
  else if (y < 0) y = 0;
  sc->locate((uint16_t)x, (uint16_t)y);
}

uint8_t tb_hal_color(int16_t fc, int16_t bc) {
#if USE_TFT != 1
  if (fc < 0 || fc > 8 || bc < 0 || bc > 8) return ERR_VALUE;
#endif
  sc->setColor((uint16_t)fc, (uint16_t)bc);
  return ERR_OK;
}

void tb_hal_attr(int16_t attr) {
  sc->setAttr((uint16_t)attr);
}

void tb_hal_redraw(void) {
  sc->refresh();
}

uint8_t tb_hal_cscroll(int16_t x1, int16_t y1, int16_t x2, int16_t y2, int16_t dir) {
#if USE_NTSC == 1 || USE_OLED == 1 || USE_TFT == 1
  if (!scmode) return ERR_NOT_SUPPORTED;
  if (x1 < 0 || y1 < 0 || x2 < x1 || y2 < y1 ||
      x2 >= (int16_t)sc->getWidth() || y2 >= (int16_t)sc->getHeight()) {
    return ERR_VALUE;
  }
  if (dir < 0 || dir > 3) dir = 0;
  sc2.cscroll(x1, y1, x2 - x1 + 1, y2 - y1 + 1, dir);
  return ERR_OK;
#else
  (void)x1; (void)y1; (void)x2; (void)y2; (void)dir;
  return ERR_NOT_SUPPORTED;
#endif
}

int16_t tb_hal_get_cwidth(void) {
  return (int16_t)sc->getWidth();
}

int16_t tb_hal_get_cheight(void) {
  return (int16_t)sc->getHeight();
}

int16_t tb_hal_vpeek(int16_t x, int16_t y) {
  if (x < 0 || y < 0 || x >= (int16_t)sc->getWidth() || y >= (int16_t)sc->getHeight()) {
    return 0;
  }
  return (int16_t)sc->vpeek((uint16_t)x, (uint16_t)y);
}

uint8_t tb_hal_width(int16_t w, int16_t h) {
  if (scmode != 0) return ERR_OK;
  if (w <= 0 || h <= 0) return ERR_VALUE;
  size_t need = (size_t)w * (size_t)h;
  if (need > workarea_size) {
    // ヒープ破壊防止: 必要容量が既存ワークバッファを超える場合は安全に再確保を試みる
    if (need > 3072U) return ERR_RANGE;
    uint8_t* grown = (uint8_t*)realloc(workarea, need);
    if (!grown) return ERR_RANGE;
    workarea = grown;
    workarea_size = need;
  }
  sc->cls();
  sc->locate(0, 0);
  sc->end();
  sc->init((uint16_t)w, (uint16_t)h, SIZE_LINE, workarea);
  sc->Serial_mode(serialMode, defbaud);
  return ERR_OK;
}

uint8_t tb_hal_screen(int16_t mode, int16_t rt) {
#if USE_NTSC | USE_OLED | USE_TFT
  if (mode < 1 || mode > MAX_SCMODE) return ERR_VALUE;
#if USE_NTSC == 1
  static const uint16_t kNtscNeed[3] = { 7047, 3505, 1944 };
  if (kNtscNeed[mode - 1] > workarea_size) return ERR_SYS;
  if (rt != -1) return ERR_SYNTAX;
  int16_t target_rt = DEV_RTMODE;
#else
  int16_t target_rt = (rt == -1) ? DEV_RTMODE : rt;
  if (target_rt < 0 || target_rt > 3) return ERR_VALUE;
#endif

  if (scSizeMode == mode && scrt == target_rt) {
    return ERR_OK;
  }

  if (scSizeMode == SCSIZE_MODE_SERIAL) {
    sc->cls();
    sc->show_curs(true);
    sc->locate(0, 0);
    sc->end();
    sc = &sc2;
  }
#if USE_NTSC == 1
  else {
    sc->end();
  }
#endif

  scrt = (uint8_t)target_rt;
  scSizeMode = (uint8_t)mode;
  scmode = 1;
#if USE_NTSC == 1
  ((tGraphicScreen*)sc)->init(ttbasic_font, SIZE_LINE, CONFIG.KEYBOARD, workarea,
                              scSizeMode, CONFIG.NTSC, CONFIG.NTSC_HPOS, CONFIG.NTSC_VPOS, 0);
#elif USE_TFT == 1 || USE_OLED == 1
  ((tGraphicScreen*)sc)->setScreen(scSizeMode, scrt);
#endif
  ((tGraphicScreen*)sc)->cls();
  ((tGraphicScreen*)sc)->show_curs(false);
  ((tGraphicScreen*)sc)->draw_cls_curs();
  ((tGraphicScreen*)sc)->locate(0, 0);
  ((tGraphicScreen*)sc)->refresh();
  KInf.LimitRright = sc2.getGWidth();
  sc->Serial_mode(serialMode, defbaud);
  return ERR_OK;
#else
  (void)mode; (void)rt;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_console(int16_t mode) {
#if USE_NTSC | USE_OLED | USE_TFT
  if (mode < CON_MODE_DEVICE || mode > CON_MODE_SERIAL) return ERR_VALUE;
  if ((mode == CON_MODE_DEVICE && scSizeMode != SCSIZE_MODE_SERIAL) ||
      (mode == CON_MODE_SERIAL && scSizeMode == SCSIZE_MODE_SERIAL)) {
    return ERR_OK;
  }

  if (mode == CON_MODE_SERIAL) {
    prv_scrt = scrt;
    prv_scSizeMode = scSizeMode;
    scSizeMode = SCSIZE_MODE_SERIAL;
    scmode = 0;
    sc->cls();
#if USE_NTSC == 1
    sc->end();
#endif
    sc = &sc1;
    // シリアルコンソール用に必要サイズのバッファを確保 (workarea不足時のオーバーラン防止)
    size_t req_sw = (size_t)TERM_W * (size_t)TERM_H;
    uint8_t* sw_buf = workarea;
    size_t sw_cap = workarea_size;
    if (sw_cap < req_sw) {
      if (!serial_workarea) {
        serial_workarea = (uint8_t*)malloc(req_sw);
        serial_workarea_size = serial_workarea ? req_sw : 0;
      }
      if (serial_workarea) {
        sw_buf = serial_workarea;
        sw_cap = serial_workarea_size;
      }
    }
    uint16_t init_w = TERM_W, init_h = TERM_H;
    if ((size_t)init_w * init_h > sw_cap) {
      init_w = (sw_cap >= 40U) ? 40 : (sw_cap > 0U ? (uint16_t)sw_cap : 1);
      init_h = (sw_cap >= (size_t)init_w && init_w > 0U) ? (uint16_t)(sw_cap / init_w) : 1;
    }
    sc1.init(init_w, init_h, SIZE_LINE, sw_buf);
    sc->Serial_mode(serialMode, defbaud);
    sc->cls();
  } else {
    sc->cls();
    sc->show_curs(true);
    sc->locate(0, 0);
    sc->end();
    if (serial_workarea) {
      free(serial_workarea);
      serial_workarea = NULL;
      serial_workarea_size = 0;
    }
    sc = &sc2;
    scrt = prv_scrt;
    scSizeMode = prv_scSizeMode;
    scmode = 1;
    if (!scSizeMode) scSizeMode = DEV_SCMODE;
    prv_scSizeMode = SCSIZE_MODE_SERIAL;
#if USE_NTSC == 1
    ((tGraphicScreen*)sc)->init(ttbasic_font, SIZE_LINE, CONFIG.KEYBOARD, workarea,
                                scSizeMode, CONFIG.NTSC, CONFIG.NTSC_HPOS, CONFIG.NTSC_VPOS, 0);
#elif USE_TFT == 1 || USE_OLED == 1
    ((tGraphicScreen*)sc)->setScreen(scSizeMode, scrt);
#endif
    ((tGraphicScreen*)sc)->cls();
    ((tGraphicScreen*)sc)->show_curs(false);
    ((tGraphicScreen*)sc)->draw_cls_curs();
    ((tGraphicScreen*)sc)->locate(0, 0);
    ((tGraphicScreen*)sc)->refresh();
    KInf.LimitRright = sc2.getGWidth();
    sc->Serial_mode(serialMode, defbaud);
  }
  return ERR_OK;
#else
  (void)mode;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_config(int16_t item, int16_t val, int16_t val2, int16_t val3, uint8_t has_ext) {
  switch (item) {
#if USE_NTSC == 1
    case 0:
      if (val < -3 || val > 3) return ERR_VALUE;
      sc2.adjustNTSC((int8_t)val, (int8_t)val2, (int8_t)val3);
      CONFIG.NTSC = val;
      CONFIG.NTSC_HPOS = val2;
      CONFIG.NTSC_VPOS = val3;
      if (scSizeMode != SCSIZE_MODE_SERIAL) {
        sc2.end();
        sc2.init(ttbasic_font, SIZE_LINE, CONFIG.KEYBOARD, workarea,
                 scSizeMode, CONFIG.NTSC, CONFIG.NTSC_HPOS, CONFIG.NTSC_VPOS, 0);
        sc2.locate(0, 0);
      }
      return ERR_OK;
#endif
#if USE_NTSC == 1 || USE_OLED == 1 || USE_TFT == 1
    case 1:
      if (has_ext) return ERR_SYNTAX;
      if (val < 0 || val > 1) return ERR_VALUE;
      sc2.reset_kbd((uint8_t)val);
      CONFIG.KEYBOARD = val;
      return ERR_OK;
#endif
    case 2:
      if (has_ext) return ERR_SYNTAX;
      if (val < -1 || val > TB_PLATFORM_FLASH_SAVE_NUM - 1) return ERR_VALUE;
      CONFIG.STARTPRG = val;
      return ERR_OK;
    default:
      (void)val2; (void)val3; (void)has_ext;
      return ERR_VALUE;
  }
}

uint8_t tb_hal_saveconfig(void) {
  return FlashMan.saveConfig(CONFIG);
}

// ============================================================================
// 3. 仮想メモリ空間マッピング用ハードウェアバッファ参照
// ============================================================================

uint8_t* tb_hal_get_vram(uint16_t offset) {
  if (!sc) return NULL;
  uint8_t* scr = sc->getScreen();
  return (scr && offset < sc->getScreenByteSize()) ? (scr + offset) : NULL;
}

uint16_t tb_hal_get_vram_size(void) {
  return sc ? sc->getScreenByteSize() : 0;
}

uint8_t* tb_hal_get_font_rom(uint16_t offset) {
  if (offset >= 2048U) return NULL;
  return (uint8_t*)DEVICE_FONT + 3 + offset;
}

uint8_t* tb_hal_get_gram(uint16_t offset) {
#if USE_NTSC == 1 || USE_OLED == 1
  if (scmode || USE_OLED) {
    uint16_t sz = sc2.getGRAMsize();
    uint8_t* gram = sc2.getGRAM();
    return (gram && offset < sz) ? (gram + offset) : NULL;
  }
#else
  (void)offset;
#endif
  return NULL;
}

uint16_t tb_hal_get_gram_size(void) {
#if USE_NTSC == 1 || USE_OLED == 1
  return (scmode || USE_OLED) ? sc2.getGRAMsize() : 0;
#else
  return 0;
#endif
}

uint8_t* tb_hal_get_prg2(uint16_t bank_no, uint16_t offset) {
  if (offset >= V_PRG2_SIZE) return NULL;
  uint8_t* prg = FlashMan.getPrgAddress(bank_no);
  return prg ? (prg + offset) : NULL;
}

// ============================================================================
// 4. 2Dグラフィック描画・日本語漢字フォント制御
// ============================================================================

int16_t tb_hal_get_gwidth(void) {
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  return (scmode || USE_TFT || USE_OLED) ? (int16_t)sc2.getGWidth() : 0;
#else
  return 0;
#endif
}

int16_t tb_hal_get_gheight(void) {
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  return (scmode || USE_TFT || USE_OLED) ? (int16_t)sc2.getGHeight() : 0;
#else
  return 0;
#endif
}

uint8_t tb_hal_is_gfx_active(void) {
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  return (scmode || USE_TFT || USE_OLED) ? 1 : 0;
#else
  return 0;
#endif
}

void tb_hal_gcls(void) {
#if USE_OLED || USE_TFT || USE_NTSC
  if (scmode) {
    sc->cls();
    sc->locate(0, 0);
  } else {
    sc2.gcls();
  }
#endif
}

uint8_t tb_hal_gcolor(int16_t fc, int16_t bc) {
#if USE_TFT != 1
  if (fc < 0 || fc > 8 || bc < 0 || bc > 8) return ERR_VALUE;
#endif
#if USE_TFT | USE_OLED | USE_NTSC
  sc2.setColor((uint16_t)fc, (uint16_t)bc);
  KInf.fgcolor = fc;
#else
  sc->setColor((uint16_t)fc, (uint16_t)bc);
#endif
  return ERR_OK;
}

uint8_t tb_hal_pset(int16_t x, int16_t y, int16_t c) {
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  if (!(scmode || USE_TFT || USE_OLED)) return ERR_NOT_SUPPORTED;
  if (x < 0 || y < 0 || x >= (int16_t)sc2.getGWidth() || y >= (int16_t)sc2.getGHeight()) {
    return ERR_OK;  // 描画範囲外は無視 (既存仕様維持)
  }
#if USE_NTSC == 1 || USE_OLED == 1
  if (c < 0 || c > 2) c = 1;
#endif
  sc2.pset(x, y, c);
  return ERR_OK;
#else
  (void)x; (void)y; (void)c;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_line(int16_t x1, int16_t y1, int16_t x2, int16_t y2, int16_t c) {
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  if (!(scmode || USE_TFT || USE_OLED)) return ERR_NOT_SUPPORTED;
  int16_t gw = (int16_t)sc2.getGWidth();
  int16_t gh = (int16_t)sc2.getGHeight();
  if (x1 < 0) x1 = 0;
  if (y1 < 0) y1 = 0;
  if (x2 < 0) x2 = 0;
  if (y2 < 0) y2 = 0;
  if (x1 >= gw) x1 = gw - 1;
  if (y1 >= gh) y1 = gh - 1;
  if (x2 >= gw) x2 = gw - 1;
  if (y2 >= gh) y2 = gh - 1;
#if USE_NTSC == 1 || USE_OLED == 1
  if (c < 0 || c > 2) c = 1;
#endif
  sc2.line(x1, y1, x2, y2, c);
  return ERR_OK;
#else
  (void)x1; (void)y1; (void)x2; (void)y2; (void)c;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_circle(int16_t x, int16_t y, int16_t r, int16_t c, int16_t fill) {
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  if (!(scmode || USE_TFT || USE_OLED)) return ERR_NOT_SUPPORTED;
  int16_t gw = (int16_t)sc2.getGWidth();
  int16_t gh = (int16_t)sc2.getGHeight();
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x >= gw) x = gw - 1;
  if (y >= gh) y = gh - 1;
#if USE_NTSC == 1 || USE_OLED == 1
  if (c < 0 || c > 2) c = 1;
#endif
  if (r < 0) r = 1;
  sc2.circle(x, y, r, c, fill);
  return ERR_OK;
#else
  (void)x; (void)y; (void)r; (void)c; (void)fill;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_rect(int16_t x1, int16_t y1, int16_t x2, int16_t y2, int16_t c, int16_t fill) {
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  if (!(scmode || USE_TFT || USE_OLED)) return ERR_NOT_SUPPORTED;
  if (x1 < 0 || y1 < 0 || x2 < x1 || y2 < y1 ||
      x2 >= (int16_t)sc2.getGWidth() || y2 >= (int16_t)sc2.getGHeight()) {
    return ERR_VALUE;
  }
#if USE_NTSC == 1 || USE_OLED == 1
  if (c < 0 || c > 2) c = 1;
#endif
  sc2.rect(x1, y1, x2 - x1 + 1, y2 - y1 + 1, c, fill);
  return ERR_OK;
#else
  (void)x1; (void)y1; (void)x2; (void)y2; (void)c; (void)fill;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_bitmap(int16_t x, int16_t y, uint8_t* adr, int16_t index,
                      int16_t w, int16_t h, int16_t scale, int16_t color, int16_t mode) {
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  if (!(scmode || USE_TFT || USE_OLED)) return ERR_NOT_SUPPORTED;
  if (!adr) return ERR_BAD_ADDRESS;
  int16_t gw = (int16_t)sc2.getGWidth();
  int16_t gh = (int16_t)sc2.getGHeight();
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x >= gw) x = gw - 1;
  if (y >= gh) y = gh - 1;
  if (index < 0) index = 0;
  if (w <= 0) w = 1;
  if (h <= 0) h = 1;
  if (scale <= 0) scale = 1;
  sc2.bitmap(x, y, adr, (uint16_t)index, (uint16_t)w, (uint16_t)h, (uint16_t)scale, (uint16_t)color, (uint8_t)mode);
  return ERR_OK;
#else
  (void)x; (void)y; (void)adr; (void)index; (void)w; (void)h; (void)scale; (void)color; (void)mode;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_gscroll(int16_t x1, int16_t y1, int16_t x2, int16_t y2, int16_t dir) {
#if USE_NTSC == 1 || USE_OLED == 1
  if (!(scmode || USE_OLED)) return ERR_NOT_SUPPORTED;
  if (x1 < 0 || y1 < 0 || x2 < x1 || y2 < y1 ||
      x2 >= (int16_t)sc2.getGWidth() || y2 >= (int16_t)sc2.getGHeight()) {
    return ERR_VALUE;
  }
  if (dir < 0 || dir > 3) dir = 0;
  sc2.gscroll(x1, y1, x2 - x1 + 1, y2 - y1 + 1, dir);
  return ERR_OK;
#else
  (void)x1; (void)y1; (void)x2; (void)y2; (void)dir;
  return ERR_NOT_SUPPORTED;
#endif
}

int16_t tb_hal_gpeek(int16_t x, int16_t y, uint8_t* out_err) {
#if USE_NTSC == 1 || USE_OLED == 1 || USE_TFT == 1
  if (!(scmode || USE_OLED || USE_TFT)) {
    if (out_err) *out_err = ERR_NOT_SUPPORTED;
    return 0;
  }
  if (x < 0 || y < 0 || x >= (int16_t)sc2.getGWidth() || y >= (int16_t)sc2.getGHeight()) {
    return 0;
  }
  return (int16_t)sc2.gpeek(x, y);
#else
  (void)x; (void)y;
  if (out_err) *out_err = ERR_NOT_SUPPORTED;
  return 0;
#endif
}

int16_t tb_hal_ginp(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c, uint8_t* out_err) {
#if USE_NTSC == 1 || USE_OLED == 1 || USE_TFT == 1
  if (!(scmode || USE_OLED || USE_TFT)) {
    if (out_err) *out_err = ERR_NOT_SUPPORTED;
    return 0;
  }
  int16_t gw = (int16_t)sc2.getGWidth();
  int16_t gh = (int16_t)sc2.getGHeight();
  if (x < 0 || y < 0 || x >= gw || y >= gh || h <= 0 || w <= 0) return 0;
  if (w > gw - x || h > gh - y) return 0;
  return sc2.ginp(x, y, w, h, c);
#else
  (void)x; (void)y; (void)w; (void)h; (void)c;
  if (out_err) *out_err = ERR_NOT_SUPPORTED;
  return 0;
#endif
}

uint8_t tb_hal_gprint_begin(int16_t x, int16_t y) {
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  if (!(scmode || USE_TFT || USE_OLED)) return ERR_NOT_SUPPORTED;
  if (x < 0 || x >= (int16_t)sc2.getGWidth() || y < 0 || y >= (int16_t)sc2.getGHeight()) {
    return ERR_VALUE;
  }
  sc2.set_gcursor((uint16_t)x, (uint16_t)y);
#if USE_OLED == 1
  // GPRINT/KANJI 1文分の描画をバッチ化し、完了時の tb_hal_flush(CDEV_GSCREEN) で1回転送
  sc2.setBatch(true);
#endif
  return ERR_OK;
#else
  (void)x; (void)y;
  return ERR_NOT_SUPPORTED;
#endif
}

int16_t tb_hal_kfont(uint8_t* dst, uint16_t dst_size, uint16_t sjis, int16_t fsize, uint8_t* out_err) {
#if USE_SD_CARD == 1
  if (!dst) {
    if (out_err) *out_err = ERR_BAD_ADDRESS;
    return 0;
  }
  if (!fs.ensureMounted() || SDSfonts.open() == false) {
    fs.forceUnmount();
    if (!fs.ensureMounted() || SDSfonts.open() == false) {
      if (out_err) *out_err = ERR_SD_NOT_READY;
      return 0;
    }
  }
  int16_t rc = 0;
  SDSfonts.setFontSize((uint8_t)fsize);
  uint8_t buf[MAXFONTLEN];
  if (SDSfonts.getFontData(buf, sjis)) {
    uint8_t need = SDSfonts.getLength();
    if (need > dst_size) {
      if (out_err) *out_err = ERR_BAD_ADDRESS;
    } else {
      memcpy(dst, buf, need);
      rc = (SDSfonts.getWidth() == SDSfonts.getFontSize()) ? 1 : 2;
    }
  }
  SDSfonts.close();
  return rc;
#else
  (void)dst; (void)dst_size; (void)sjis; (void)fsize;
  if (out_err) *out_err = ERR_NOT_SUPPORTED;
  return 0;
#endif
}

// SDカード無効時にも SD/SDSfonts をリンクせずに ZEN() を使える軽量テーブル
#if USE_SD_CARD != 1
static const uint16_t kHanToZenTable[] = {
  0x8140,0x8149,0x8168,0x8194,0x8190,0x8193,0x8195,0x8166,
  0x8169,0x816A,0x8196,0x817B,0x8143,0x817C,0x8144,0x815E,
  0x824F,0x8250,0x8251,0x8252,0x8253,0x8254,0x8255,0x8256,
  0x8257,0x8258,0x8146,0x8147,0x8183,0x8181,0x8184,0x8148,
  0x8197,0x8260,0x8261,0x8262,0x8263,0x8264,0x8265,0x8266,
  0x8267,0x8268,0x8269,0x826A,0x826B,0x826C,0x826D,0x826E,
  0x826F,0x8270,0x8271,0x8272,0x8273,0x8274,0x8275,0x8276,
  0x8277,0x8278,0x8279,0x816D,0x818F,0x816E,0x814F,0x8151,
  0x8165,0x8281,0x8282,0x8283,0x8284,0x8285,0x8286,0x8287,
  0x8288,0x8289,0x828A,0x828B,0x828C,0x828D,0x828E,0x828F,
  0x8290,0x8291,0x8292,0x8293,0x8294,0x8295,0x8296,0x8297,
  0x8298,0x8299,0x829A,0x816F,0x8162,0x8170,0x8160,0x8142,
  0x8175,0x8176,0x8141,0x8145,0x8392,0x8340,0x8342,0x8344,
  0x8346,0x8348,0x8383,0x8385,0x8387,0x8362,0x815B,0x8341,
  0x8343,0x8345,0x8347,0x8349,0x834A,0x834C,0x834E,0x8350,
  0x8352,0x8354,0x8356,0x8358,0x835A,0x835C,0x835E,0x8360,
  0x8363,0x8365,0x8367,0x8369,0x836A,0x836B,0x836C,0x836D,
  0x836E,0x8371,0x8374,0x8377,0x837A,0x837D,0x837E,0x8380,
  0x8381,0x8382,0x8384,0x8386,0x8388,0x8389,0x838A,0x838B,
  0x838C,0x838D,0x838F,0x8393,0x814A,0x814B
};
#endif

uint16_t tb_hal_hantozen(uint16_t sjis) {
#if USE_SD_CARD == 1
  return SDSfonts.HantoZen(sjis);
#else
  if (sjis < 0x20U || (sjis > 0x7EU && sjis < 0xA1U) || sjis > 0xDFU)
    return sjis;
  if (sjis <= 0x7EU)
    return kHanToZenTable[sjis - 0x20U];
  return kHanToZenTable[sjis + 95U - 0xA1U];
#endif
}

uint8_t tb_hal_setkanji(int16_t fsize, int16_t xtd, int16_t dw, int16_t dh, int16_t limit_x) {
#if USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1
  if (limit_x != -1 && (limit_x < 0 || limit_x >= (int16_t)sc2.getGWidth())) {
    return ERR_VALUE;
  }
  KInf.size = (uint8_t)fsize;
  if (xtd != -1) KInf.xtd = (uint8_t)xtd;
  if (dw != -1) KInf.s_w = (uint8_t)dw;
  if (dh != -1) KInf.s_h = (uint8_t)dh;
  if (limit_x != -1) KInf.LimitRright = limit_x;
  return ERR_OK;
#else
  (void)fsize; (void)xtd; (void)dw; (void)dh; (void)limit_x;
  return ERR_OK;
#endif
}

uint8_t tb_hal_draw_kanji(int16_t x, int16_t y, char* pSJIS) {
#if (USE_SD_CARD == 1) && (USE_NTSC == 1 || USE_TFT == 1 || USE_OLED == 1)
  if (!(scmode || USE_TFT || USE_OLED)) return ERR_NOT_SUPPORTED;
  if (!pSJIS) return ERR_VALUE;
  int16_t base_x = x;
  uint8_t buf[MAXFONTLEN];

  if (!fs.ensureMounted() || SDSfonts.open() == false) {
    fs.forceUnmount();
    if (!fs.ensureMounted() || SDSfonts.open() == false) {
      return ERR_SD_NOT_READY;
    }
  }

  SDSfonts.setFontSize(KInf.size);
  while ((pSJIS = SDSfonts.getFontData(buf, pSJIS)) != NULL) {
    if (x + SDSfonts.getWidth() * KInf.xtd > KInf.LimitRright) {
      x = base_x;
      y = (int16_t)(y + SDSfonts.getHeight() * KInf.xtd + KInf.s_h);
      if (y + SDSfonts.getHeight() * KInf.xtd >= (int16_t)sc2.getGHeight()) {
        break;
      }
    }
    sc2.bitmap(x, y, buf, 0, SDSfonts.getWidth(), SDSfonts.getHeight(),
               KInf.xtd, (uint16_t)KInf.fgcolor, 0);
    x = (int16_t)(x + SDSfonts.getWidth() * KInf.xtd + KInf.s_w);
  }
  SDSfonts.close();
  return ERR_OK;
#else
  (void)x; (void)y; (void)pSJIS;
  return ERR_NOT_SUPPORTED;
#endif
}

// ============================================================================
// 5. GPIO・ADC・PWM・シリアル・I2C ペリフェラル制御
// ============================================================================

uint8_t tb_hal_gpio_mode(uint8_t pin, uint8_t mode) {
  uint8_t real_pin = toPhysicalPin(pin);
  if (mode == TB_PM_PWM) {
    if (!isUseablePin(pin, FNC_PWM)) return ERR_GPIO;
    pinMode(real_pin, OUTPUT);
    analogWrite(real_pin, 0);
  } else if (mode == TB_PM_INPUT_ANALOG) {
    if (!isUseablePin(pin, FNC_ANALOG)) return ERR_GPIO;
    pinMode(real_pin, INPUT_ANALOG);
  } else if (mode <= TB_PM_OUTPUT_OD) {
    if (!isUseablePin(pin, FNC_IN_OUT)) return ERR_GPIO;
    pinMode(real_pin, mode);
  } else {
    return ERR_GPIO;
  }
  return ERR_OK;
}

uint8_t tb_hal_gpio_write(uint8_t pin, uint8_t val) {
  if (!isUseablePin(pin, FNC_IN_OUT)) return ERR_GPIO;
  digitalWrite(toPhysicalPin(pin), val ? HIGH : LOW);
  return ERR_OK;
}

int16_t tb_hal_gpio_read(uint8_t pin, uint8_t* out_err) {
  if (!isUseablePin(pin, FNC_IN_OUT)) {
    if (out_err) *out_err = ERR_GPIO;
    return 0;
  }
  return (int16_t)digitalRead(toPhysicalPin(pin));
}

int16_t tb_hal_adc_read(uint8_t pin) {
  if (!isUseablePin(pin, FNC_ANALOG)) return 0;
  return (int16_t)analogRead(toPhysicalPin(pin));
}

uint8_t tb_hal_pwm_write(uint8_t pin, uint16_t freq, uint16_t duty) {
  if (!isUseablePin(pin, FNC_PWM)) return ERR_GPIO;
  if (freq == 0) return ERR_VALUE;
  if (duty > 4095U) duty = 4095U;
  uint8_t real_pin = toPhysicalPin(pin);
  analogWriteResolution(12);
  analogWriteFrequency(freq);
  analogWrite(real_pin, duty);
  return ERR_OK;
}

uint8_t tb_hal_shift_out(uint8_t data_pin, uint8_t clk_pin, uint8_t bit_order, uint8_t val) {
  if (!isUseablePin(data_pin, FNC_IN_OUT) || !isUseablePin(clk_pin, FNC_IN_OUT)) {
    return ERR_GPIO;
  }
  shiftOut(toPhysicalPin(data_pin), toPhysicalPin(clk_pin),
           bit_order == TB_CONST_LSB ? LSBFIRST : MSBFIRST, val);
  return ERR_OK;
}

int16_t tb_hal_shift_in(uint8_t data_pin, uint8_t clk_pin, uint8_t bit_order, uint8_t lgc) {
  if (!isUseablePin(data_pin, FNC_IN_OUT) || !isUseablePin(clk_pin, FNC_IN_OUT)) {
    return 0;
  }
  uint8_t r_data = toPhysicalPin(data_pin);
  uint8_t r_clk = toPhysicalPin(clk_pin);
  uint8_t act = lgc ? HIGH : LOW;
  uint8_t inact = lgc ? LOW : HIGH;
  uint8_t value = 0;

  for (uint8_t i = 0; i < 8; ++i) {
    digitalWrite(r_clk, act);
    uint8_t bit = (uint8_t)digitalRead(r_data);
    value |= (uint8_t)(bit << ((bit_order == TB_CONST_LSB) ? i : (7 - i)));
    digitalWrite(r_clk, inact);
  }
  return (int16_t)value;
}

int16_t tb_hal_pulse_in(uint8_t pin, uint8_t mode, uint16_t timeout_ms, uint16_t scale) {
  if (!isUseablePin(pin, FNC_IN_OUT) || scale == 0) return -1;
  uint32_t rc = pulseIn(toPhysicalPin(pin), mode ? HIGH : LOW, ((uint32_t)timeout_ms) * 1000UL) / scale;
  return (rc > 32767UL) ? -1 : (int16_t)rc;
}

int16_t tb_hal_i2c_write(uint8_t i2c_adr, const uint8_t* cptr, uint16_t clen,
                         const uint8_t* ptr, uint16_t len) {
  if ((clen && !cptr) || (len && !ptr)) return 4;
  I2C_WIRE.beginTransmission(i2c_adr);
  if (clen) I2C_WIRE.write(cptr, clen);
  if (len) I2C_WIRE.write(ptr, len);
  int16_t rc = (int16_t)I2C_WIRE.endTransmission();
#if I2C_USE_HWIRE != 0
  if (rc != 0) {
    I2C_WIRE.end();
    I2C_WIRE.begin();
    I2C_WIRE.setClock(g_i2c_clock_hz);
  }
#endif
  return rc;
}

int16_t tb_hal_i2c_read(uint8_t i2c_adr, const uint8_t* sdptr, uint16_t sdlen,
                        uint8_t* rdptr, uint16_t rdlen) {
  if ((sdlen && !sdptr) || (rdlen && !rdptr)) return 4;
  int16_t rc = 0;
  if (sdlen) {
    I2C_WIRE.beginTransmission(i2c_adr);
    I2C_WIRE.write(sdptr, sdlen);
    rc = (int16_t)I2C_WIRE.endTransmission();
    if (rc != 0) {
      delay(10);  // AM2320等のセンサ応答失敗時のバスロック回避ウェイト
#if I2C_USE_HWIRE != 0
      I2C_WIRE.end();
      I2C_WIRE.begin();
      I2C_WIRE.setClock(g_i2c_clock_hz);
#endif
      return rc;
    }
  }
  if (rdlen) {
    size_t got = I2C_WIRE.requestFrom(i2c_adr, (size_t)rdlen);
    uint16_t cnt = 0;
    while (I2C_WIRE.available() && cnt < rdlen) {
      rdptr[cnt++] = (uint8_t)I2C_WIRE.read();
    }
    if (got < rdlen || cnt < rdlen) {
      rc = 4; // 受信不足エラー
    }
  }
  return rc;
}

void tb_hal_i2c_clock(uint16_t clk_khz) {
  if (clk_khz == 0) return;
  g_i2c_clock_hz = (uint32_t)clk_khz * 1000UL;
  I2C_WIRE.setClock(g_i2c_clock_hz);
}

void tb_hal_serial_close(void) {
  if (lfgSerial1Opened) {
    delay(100);
    sc->Serial_close();
    lfgSerial1Opened = 0;
  }
}

void tb_hal_serial_open(uint32_t baud) {
  if (lfgSerial1Opened) {
    tb_hal_serial_close();
  }
  sc->Serial_open(baud);
  lfgSerial1Opened = 1;
}

void tb_hal_serial_write(uint8_t c) {
  sc->Serial_write(c);
}

int16_t tb_hal_serial_read(void) {
  return (int16_t)sc->Serial_read();
}

int16_t tb_hal_serial_available(void) {
  return (int16_t)sc->Serial_available();
}

void tb_hal_serial_mode(uint8_t mode, uint32_t baud) {
  sc->Serial_mode(mode, baud);
  serialMode = mode;
  defbaud = baud;
}

void tb_hal_serial_allow_ctrl(uint8_t flg) {
  sc->set_allowCtrl(flg);
}

// ============================================================================
// 6. サウンド出力・RTC (リアルタイムクロック)
// ============================================================================

void tb_hal_tone(uint16_t freq, uint16_t duration_ms, uint8_t vol) {
  dev_tone(freq, duration_ms, vol);
}

void tb_hal_notone(void) {
  dev_notone();
}

uint8_t tb_hal_rtc_get(struct tm* out_tm) {
#if USE_INNERRTC == 1
  if (!out_tm) return ERR_SYS;
  rtc.getTime(*out_tm);
  return ERR_OK;
#else
  (void)out_tm;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_rtc_set(const struct tm* in_tm) {
#if USE_INNERRTC == 1
  if (!in_tm) return ERR_SYS;
  rtc.setTime(*in_tm);
  return ERR_OK;
#else
  (void)in_tm;
  return ERR_NOT_SUPPORTED;
#endif
}

// ============================================================================
// 7. 不揮発ストレージ (内蔵Flash / 仮想EEPROM / SDファイルシステム)
// ============================================================================

uint8_t tb_hal_flash_slot_num(void) {
  return (uint8_t)TB_PLATFORM_FLASH_SAVE_NUM;
}

uint8_t tb_hal_flash_is_exist(uint8_t slot) {
  return FlashMan.isExistPrg(slot) ? 1 : 0;
}

uint8_t* tb_hal_flash_get_addr(uint8_t slot) {
  return FlashMan.getPrgAddress(slot);
}

uint8_t tb_hal_flash_save(uint8_t slot, uint8_t* src_listbuf) {
  if (!src_listbuf) return ERR_EEPROM_BAD_FLASH;
  // P-CODE終端(0x00)までの実使用バイト数のみ算出して保存 (高速化＆Flash寿命延長)
  size_t used = 0;
  while (used < (size_t)(SIZE_LIST - 1)) {
    uint8_t recLen = src_listbuf[used];
    if (recLen == 0U || recLen < 4U || ((size_t)(SIZE_LIST - 1) - used) < recLen) {
      break;
    }
    used += recLen;
  }
  uint16_t saveLen = (uint16_t)(used + 1U); // 終端 0x00 の1バイトを含む
  return FlashMan.saveProgram(slot, src_listbuf, saveLen) ? ERR_EEPROM_BAD_FLASH : ERR_OK;
}

uint8_t tb_hal_flash_load(uint8_t slot, uint8_t* dst_listbuf) {
  return FlashMan.loadProgram(slot, dst_listbuf);
}

uint8_t tb_hal_flash_erase(uint8_t slot) {
  return FlashMan.eraseProgram(slot) ? ERR_EEPROM_BAD_FLASH : ERR_OK;
}

void tb_hal_flash_write_word(uint16_t bank_no, uint16_t offset, uint16_t data) {
  if (offset > V_PRG2_SIZE - 2U || (offset & 1U) != 0U) return;
  uint8_t* radr = FlashMan.getPrgAddress((uint8_t)bank_no);
  if (radr) {
    FlashMan.write((uint32_t)(uintptr_t)(radr + offset), data);
  }
}

uint8_t tb_hal_eeprom_format(void) {
  return FlashMan.EEPFormat();
}

uint8_t tb_hal_eeprom_write(uint16_t adr, uint16_t data) {
  return FlashMan.EEPWrite(adr, data);
}

uint8_t tb_hal_eeprom_read(uint16_t adr, uint16_t* out_data) {
  return FlashMan.EEPRead(adr, out_data);
}

// --- SDカードファイルシステム操作 ---

#if USE_SD_CARD == 1
// sdfiles エラーコードを TinyBasic 標準 ErrorInfo へ変換するヘルパー
static uint8_t mapSdErr(int16_t rc, uint8_t open_err = ERR_FILE_OPEN) {
  if (rc == 0) return ERR_OK;
  if (rc == SD_ERR_INIT) return ERR_SD_NOT_READY;
  if (rc == SD_ERR_OPEN_FILE) return open_err;
  if (rc == SD_ERR_READ_FILE) return ERR_FILE_READ;
  if (rc == SD_ERR_NOT_FILE) return ERR_BAD_FNAME;
  return ERR_FILE_WRITE;
}
#endif

uint8_t tb_hal_sd_is_enabled(void) {
#if USE_SD_CARD == 1
  return 1;
#else
  return 0;
#endif
}

uint8_t tb_hal_sd_open_read(char* fname) {
#if USE_SD_CARD == 1
  return mapSdErr(fs.tmpOpen(fname, 0), ERR_FILE_OPEN);
#else
  (void)fname;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_sd_open_write(char* fname) {
#if USE_SD_CARD == 1
  return mapSdErr(fs.tmpOpen(fname, 1), ERR_FILE_WRITE);
#else
  (void)fname;
  return ERR_NOT_SUPPORTED;
#endif
}

void tb_hal_sd_close(void) {
#if USE_SD_CARD == 1
  fs.tmpClose();
#endif
}

int16_t tb_hal_sd_read_line(char* dst_lbuf, size_t max_len) {
#if USE_SD_CARD == 1
  return fs.readLine(dst_lbuf, max_len);
#else
  (void)dst_lbuf; (void)max_len;
  return -1;
#endif
}

int16_t tb_hal_sd_read_byte(void) {
#if USE_SD_CARD == 1
  return fs.read();
#else
  return -1;
#endif
}

uint8_t tb_hal_sd_write_byte(uint8_t c) {
#if USE_SD_CARD == 1
  return fs.putch(c) ? ERR_FILE_WRITE : ERR_OK;
#else
  (void)c;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_sd_seek(uint32_t pos) {
#if USE_SD_CARD == 1
  return fs.seek(pos) ? 1 : 0;
#else
  (void)pos;
  return 0;
#endif
}

uint8_t tb_hal_sd_save_bin(char* fname, uint8_t* src, uint16_t size) {
#if USE_SD_CARD == 1
  return fs.save(fname, src, size) ? ERR_FILE_WRITE : ERR_OK;
#else
  (void)fname; (void)src; (void)size;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_sd_load_bin(char* fname, uint8_t* dst, uint16_t max_size) {
#if USE_SD_CARD == 1
  return mapSdErr(fs.load(fname, dst, max_size), ERR_FILE_OPEN);
#else
  (void)fname; (void)dst; (void)max_size;
  return ERR_NOT_SUPPORTED;
#endif
}

int8_t tb_hal_sd_is_text(char* fname, uint8_t* out_err) {
#if USE_SD_CARD == 1
  int8_t fg = fs.IsText(fname);
  if (fg < 0) {
    *out_err = mapSdErr(-fg, ERR_FILE_OPEN);
    return -1;
  }
  return fg;
#else
  (void)fname;
  *out_err = ERR_NOT_SUPPORTED;
  return -1;
#endif
}

uint8_t tb_hal_sd_flist(char* dir, char* wildcard) {
#if USE_SD_CARD == 1
  int16_t cols = (int16_t)(sc->getWidth() / 14);
  if (cols < 1) cols = 1;
  int16_t rc = fs.flist(dir, wildcard, (uint8_t)cols);
  return mapSdErr(rc, ERR_FILE_OPEN);
#else
  (void)dir; (void)wildcard;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_sd_mkdir(char* fname) {
#if USE_SD_CARD == 1
  return mapSdErr(fs.mkdir(fname), ERR_BAD_FNAME);
#else
  (void)fname;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_sd_rmdir(char* fname) {
#if USE_SD_CARD == 1
  return mapSdErr(fs.rmdir(fname), ERR_BAD_FNAME);
#else
  (void)fname;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_sd_remove(char* fname) {
#if USE_SD_CARD == 1
  return fs.remove(fname) ? ERR_FILE_WRITE : ERR_OK;
#else
  (void)fname;
  return ERR_NOT_SUPPORTED;
#endif
}

int16_t tb_hal_sd_text_out(char* fname, int16_t start_line, uint8_t* out_err) {
#if USE_SD_CARD == 1
  int16_t rc = fs.textOut(fname, start_line, (int16_t)sc->getHeight());
  if (rc < 0) {
    if (out_err) *out_err = mapSdErr(-rc, ERR_FILE_OPEN);
    return -1;
  }
  return rc;
#else
  (void)fname; (void)start_line;
  if (out_err) *out_err = ERR_NOT_SUPPORTED;
  return -1;
#endif
}

uint8_t tb_hal_sd_load_bmp(char* fname, uint8_t* dst, int16_t x, int16_t y,
                           int16_t w, int16_t h, int16_t mode) {
#if USE_SD_CARD == 1
  uint8_t rc = fs.loadBitmap(fname, dst, x, y, w, h, mode);
  return mapSdErr(rc, ERR_FILE_OPEN);
#else
  (void)fname; (void)dst; (void)x; (void)y; (void)w; (void)h; (void)mode;
  return ERR_NOT_SUPPORTED;
#endif
}

uint8_t tb_hal_sd_draw_bmp(char* fname, int16_t x, int16_t y, int16_t bx, int16_t by,
                           int16_t w, int16_t h, int16_t mode, uint8_t has_crop) {
#if (USE_SD_CARD == 1) && (USE_NTSC == 1 || USE_OLED == 1 || USE_TFT == 1)
  if (!(scmode || USE_OLED || USE_TFT)) return ERR_NOT_SUPPORTED;
  int16_t gw = (int16_t)sc2.getGWidth();
  int16_t gh = (int16_t)sc2.getGHeight();

  if (x < 0 || x >= gw || y < 0 || y >= gh) return ERR_VALUE;
  if (!has_crop) {
    bx = 0;
    by = 0;
    w = gw - x;
    h = gh - y;
  } else {
    if (w < 0 || w > gw || h < 0 || h > gh) return ERR_VALUE;
  }
  if (x + w > gw || y + h > gh) return ERR_RANGE;

  uint8_t rc = 0;
#if USE_NTSC == 1
  int16_t bw = gw / 8;
  uint8_t* ptr = sc2.getGRAM() + bw * y + x / 8;
  rc = fs.loadBitmapToGVRAM(fname, ptr, x, y, bw, bx, by, w, h, mode);
#elif USE_OLED == 1
  rc = fs.loadBitmapToGVRAM(fname, sc2.getGRAM(), x, y, gw, bx, by, w, h, mode, 1);
  sc2.update();
#elif USE_TFT == 1
  rc = sc2.bmpDraw(fname, x, y, bx, by, w, h, mode);
#endif
  if (rc == SD_ERR_INIT) return ERR_SD_NOT_READY;
  if (rc == SD_ERR_OPEN_FILE) return ERR_FILE_OPEN;
  if (rc == SD_ERR_READ_FILE) return ERR_FILE_READ;
  return rc ? ERR_BAD_FNAME : ERR_OK;
#else
  (void)fname; (void)x; (void)y; (void)bx; (void)by; (void)w; (void)h; (void)mode; (void)has_crop;
  return ERR_NOT_SUPPORTED;
#endif
}
