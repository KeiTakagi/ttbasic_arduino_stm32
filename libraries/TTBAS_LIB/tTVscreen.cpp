//
// file: tTVscreen.cpp
// ターミナルスクリーン制御ライブラリ for Arduino STM32
// V1.0 作成日 2017/03/22 by たま吉さん
// 修正日 2026/10/31, STM32duino公式コア対応
// 修正日 2026/12/19, 全体最適・脆弱性対策・高速化:
//   - USE_NTSC==1 ガード追加、ps22tty.h 統一、未使用外部宣言削除
//   - gscroll/ginp/tv_bitmap/init の境界チェック・(j & ~7U) 修正
//   - refresh_line 空白スキップ高速化、drawCurs 直接ビットバンド XOR 高速化
//

#include "tTVscreen.h"

#if !defined(USE_NTSC) || (USE_NTSC == 1)

#include <string.h>
#include "ps22tty.h"

#define NTSC_VIDEO_SPI 2

// NTSC表示の初期設定
void tTVscreen::tv_init(int16_t ajst, int16_t Hajst, int16_t Vajst, uint8_t* extmem, uint8_t vmode) {
  this->TV.TNTSC->adjust(ajst, Hajst, Vajst);
  this->TV.begin(vmode, NTSC_VIDEO_SPI, extmem); // SPI2を利用

#if NTSC_VIDEO_SPI == 2
  // SPI2 SCK2(PB13ピン)が起動直後にHIGHになっている修正
  pinMode(PB13, INPUT);
#endif
  this->TV.select_font(this->font);             // フォントの設定
  this->g_width  = this->TV.TNTSC->width();     // 横ドット数
  this->g_height = this->TV.TNTSC->height();    // 縦ドット数

  this->c_width  = (f_width > 0)  ? (uint16_t)(this->g_width  / f_width)  : 0;
  this->c_height = (f_height > 0) ? (uint16_t)(this->g_height / f_height) : 0;
  this->vram = this->TV.VRAM();                 // VRAM先頭
  this->b_adr = this->vram
      ? (volatile uint32_t*)(SRAM_BB_BASE + ((uint32_t)(uintptr_t)this->vram - SRAM_BASE) * 32UL)
      : NULL;
}

// カーソル表示（ビットバンド直接XORで高速反転）
uint8_t tTVscreen::drawCurs(uint8_t x, uint8_t y) {
  if (!b_adr) return 0;
  int16_t x0 = (int16_t)(x * f_width);
  int16_t y0 = (int16_t)(y * f_height);
  int16_t x1 = (int16_t)(x0 + f_width);
  int16_t y1 = (int16_t)(y0 + f_height);
  if (x1 > (int16_t)g_width)  x1 = (int16_t)g_width;
  if (y1 > (int16_t)g_height) y1 = (int16_t)g_height;
  for (int16_t i = y0; i < y1; i++) {
    uint32_t row = (uint32_t)g_width * (uint16_t)i;
    for (int16_t j = x0; j < x1; j++) {
      b_adr[row + ((uint16_t)j & ~7U) + 7U - ((uint16_t)j & 7U)] ^= 1U;
    }
  }
  return 0;
}

// ビットマップ表示
void tTVscreen::tv_bitmap(int16_t x, int16_t y, uint8_t* adr, uint16_t index, uint16_t w, uint16_t h, uint16_t n) {
  if (!adr || w == 0 || h == 0 || n == 0) return;
  uint16_t nb = (uint16_t)((w + 7U) >> 3); // 横バイト数
  adr += (uint32_t)nb * h * index;

  if (n == 1 && x >= 0 && y >= 0) {
    this->TV.bitmap((uint16_t)x, (uint16_t)y, adr, 0, w, h);
  } else {
    int16_t yy = y;
    for (uint16_t i = 0; i < h; i++) {
      int16_t xx = x;
      for (uint16_t j = 0; j < nb; j++) {
        uint8_t d = adr[(uint32_t)nb * i + j];
        uint16_t rem = (uint16_t)(w - j * 8U);
        uint8_t b = (rem >= 8U) ? 8U : (uint8_t)rem;
        for (uint8_t k = 0; k < b; k++) {
          this->tv_dot(xx, yy, (int16_t)n, (uint8_t)((d >> (7U - k)) & 1U));
          xx = (int16_t)(xx + n);
        }
      }
      yy = (int16_t)(yy + n);
    }
  }
}

// グラフィックスクロール (境界クランプ・アンダーフロー/右端超過防止)
void tTVscreen::gscroll(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t mode) {
  uint8_t* gram = this->getGRAM();
  if (!gram || w <= 0 || h <= 0 || mode > 3) return;
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x >= (int16_t)g_width || y >= (int16_t)g_height) return;
  if (x + w > (int16_t)g_width)  w = (int16_t)(g_width - x);
  if (y + h > (int16_t)g_height) h = (int16_t)(g_height - y);
  if (w <= 0 || h <= 0) return;

  uint16_t bl = (uint16_t)(this->g_width >> 3);  // 横バイト数
  uint16_t xl = (uint16_t)(x >> 3);              // 横開始バイト位置
  uint16_t xr = (uint16_t)((x + w + 7) >> 3);    // 横終了バイト位置(排他)
  if (xr > bl) xr = bl;
  if (xl >= xr) return;
  uint16_t sl = (uint16_t)(xr - xl);             // 横スクロールバイト数

  uint8_t* bmp = gram + (size_t)bl * (uint16_t)y;
  uint32_t addr;
  uint8_t prv_bit, d;

  switch (mode) {
    case 0: // 上
      addr = xl;
      for (int16_t i = 0; i < h - 1; i++) {
        memmove(&bmp[addr], &bmp[addr + bl], sl);
        addr += bl;
      }
      memset(&bmp[addr], 0, sl);
      break;

    case 1: // 下
      addr = (uint32_t)bl * (uint16_t)(h - 1) + xl;
      for (int16_t i = 0; i < h - 1; i++) {
        memmove(&bmp[addr], &bmp[addr - bl], sl);
        addr -= bl;
      }
      memset(&bmp[addr], 0, sl);
      break;

    case 2: // 右
      addr = xl;
      for (int16_t i = 0; i < h; i++) {
        prv_bit = 0;
        for (uint16_t j = 0; j < sl; j++) {
          d = bmp[addr + j];
          bmp[addr + j] = (uint8_t)((d >> 1) | prv_bit);
          prv_bit = (uint8_t)(d << 7);
        }
        addr += bl;
      }
      break;

    case 3: // 左
      addr = xl;
      for (int16_t i = 0; i < h; i++) {
        prv_bit = 0;
        for (uint16_t j = 0; j < sl; j++) {
          uint32_t idx = addr + (uint32_t)(sl - 1U - j);
          d = bmp[idx];
          bmp[idx] = (uint8_t)((d << 1) | prv_bit);
          prv_bit = (uint8_t)(d >> 7);
        }
        addr += bl;
      }
      break;
  }
}

// 指定領域のピクセル有無チェック (境界クランプ＋(j & ~7U) 修正)
int16_t tTVscreen::ginp(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) {
  if (!b_adr || w <= 0 || h <= 0) return 0;
  int16_t x0 = (x < 0) ? 0 : x;
  int16_t y0 = (y < 0) ? 0 : y;
  int16_t x1 = (int16_t)(x + w);
  int16_t y1 = (int16_t)(y + h);
  if (x1 > (int16_t)g_width)  x1 = (int16_t)g_width;
  if (y1 > (int16_t)g_height) y1 = (int16_t)g_height;
  for (int16_t i = y0; i < y1; i++) {
    uint32_t row = (uint32_t)g_width * (uint16_t)i;
    for (int16_t j = x0; j < x1; j++) {
      if (this->b_adr[row + ((uint16_t)j & ~7U) + 7U - ((uint16_t)j & 7U)] == c) {
        return 1;
      }
    }
  }
  return 0;
}

// スクロールアップ
void tTVscreen::SCROLL_UP() {
  if (!font || c_height == 0) return;
  this->TV.shift(*(font + 1), UP);
  this->clerLine((uint16_t)(this->c_height - 1U));
}

// スクロールダウン
void tTVscreen::SCROLL_DOWN() {
  if (!font) return;
  uint8_t h = *(font + 1);
  if (h == 0) return;
  this->TV.shift(h, DOWN);
  uint16_t rem = (uint16_t)(this->g_height % h);
  if (rem) {
    this->TV.draw_rect(0, (int16_t)(this->g_height - rem), (int16_t)this->g_width, (int16_t)rem, 0, 0);
  }
  this->clerLine(0);
}

// 指定行に1行挿入(下スクロール)
void tTVscreen::INSLINE(uint8_t l) {
  if (!vram || c_height == 0 || l >= c_height) {
    return;
  } else if (l == (uint8_t)(this->c_height - 1U)) {
    this->clerLine(l);
  } else {
    size_t row_bytes = (size_t)f_height * (this->g_width >> 3);
    uint8_t* src = this->vram + row_bytes * l;
    uint8_t* dst = this->vram + row_bytes * (l + 1U);
    size_t sz    = row_bytes * (this->c_height - 1U - l);
    memmove(dst, src, sz);
    this->clerLine(l);
  }
}

// スクリーンの初期設定
void tTVscreen::init(const uint8_t* fnt, uint16_t ln, uint8_t kbd_type, uint8_t* extmem,
                     uint8_t vmode, int8_t NTSCajst, int8_t Hajst, int8_t Vajst, uint8_t ifmode) {
  (void)ifmode;
#if (defined(F_CPU) && (F_CPU == 48000000L || F_CPU == 48000000UL))
  static const uint8_t tvmode[] = { SC_256x216, SC_256x108, SC_128x108 };
#else
  static const uint8_t tvmode[] = { SC_224x216, SC_224x108, SC_112x108 };
#endif
  if (vmode < 1 || vmode > 3) vmode = 1;
  this->font = (uint8_t*)fnt;

  // ビデオ出力設定
  this->serialMode = 0;
  this->tv_init(NTSCajst, Hajst, Vajst, extmem, tvmode[vmode - 1]);
  if (extmem == NULL) {
    tscreenBase::init(this->c_width, this->c_height, ln);
  } else {
    tscreenBase::init(this->c_width, this->c_height, ln, extmem + this->getGRAMsize());
  }

#if PS2DEV == 1
  setupPS2(kbd_type);
#endif

  this->allowCtrl = true;
}

// スクリーンの利用の終了
void tTVscreen::end() {
#if PS2DEV == 1
  endPS2();
#endif
  this->TV.end();
  tscreenBase::end();
}

// 行のリフレッシュ表示（空白セルのフォント展開をスキップして高速化）
void tTVscreen::refresh_line(uint16_t l) {
  if (!screen || l >= height) return;
  CLEAR_LINE((uint8_t)l);
  for (uint16_t j = 0; j < width; j++) {
    uint8_t ch = VPEEK(j, l);
    if (ch != 0 && ch != ' ') {
      WRITE((uint8_t)j, (uint8_t)l, ch);
    }
  }
}

#endif // !defined(USE_NTSC) || (USE_NTSC == 1)
