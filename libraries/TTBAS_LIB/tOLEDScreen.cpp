//
// file: tOLEDScreen.cpp
// SH1106/SSD1306/SSD1309利用ターミナルスクリーン制御クラス
// 2017/09/14 作成
// 修正日 2026/12/19, 全体最適・脆弱性対策・高速化:
//   - ページ単位ダーティ管理＆バッチ更新で refresh/scroll/PSET を大幅に高速化
//   - rotation==0 && fontEx==1 時の直接VRAMフォント描画高速パスを追加
//   - ginp(j,i) タイポ修正、gscroll 1ページ内マスク/ビット漏れ/w==0 修正
//   - 縦回転 SCROLL_UP/SCROLL_DOWN の倍率二重適用修正、end() リソース解放追加
//

#include "tOLEDScreen.h"

#if !defined(USE_OLED) || (USE_OLED == 1)

#include <string.h>
#include "boot_log.h"
#include "ps22tty.h"

#ifndef OLED_CS
#define OLED_CS      PB11
#endif
#ifndef OLED_RST
#define OLED_RST     -1
#endif
#ifndef OLED_DC
#define OLED_DC      PB12
#endif

#define OLED_BLACK   0
#define OLED_WHITE   1

#define OLED_WIDTH   128
#define OLED_HEIGHT  64

#ifndef swap
#define swap(a, b) do { int16_t t = (a); (a) = (b); (b) = t; } while(0)
#endif

// 論理矩形領域から影響を受ける物理ページマスク (bit 0..7) を算出
uint8_t tOLEDScreen::rectToPageMask(int16_t x, int16_t y, int16_t w, int16_t h) const {
  if (!oled || w <= 0 || h <= 0) return 0;
  int16_t py0, py1;
  switch (oled->getRotation()) {
    case 0:
      py0 = y;
      py1 = (int16_t)(y + h - 1);
      break;
    case 1:
      py0 = x;
      py1 = (int16_t)(x + w - 1);
      break;
    case 2:
      py0 = (int16_t)(OLED_HEIGHT - (y + h));
      py1 = (int16_t)(OLED_HEIGHT - 1 - y);
      break;
    case 3:
      py0 = (int16_t)(OLED_HEIGHT - (x + w));
      py1 = (int16_t)(OLED_HEIGHT - 1 - x);
      break;
    default:
      return 0xFFU;
  }
  if (py1 < 0 || py0 >= OLED_HEIGHT) return 0;
  if (py0 < 0) py0 = 0;
  if (py1 >= OLED_HEIGHT) py1 = OLED_HEIGHT - 1;
  uint8_t p0 = (uint8_t)(py0 >> 3);
  uint8_t p1 = (uint8_t)(py1 >> 3);
  uint8_t mask = 0;
  for (uint8_t p = p0; p <= p1; p++) {
    mask |= (uint8_t)(1U << p);
  }
  return mask;
}

void tOLEDScreen::flushIfNeeded(uint8_t pageMask) {
  dirtyMask |= pageMask;
  if (!batchMode && oled && dirtyMask) {
    oled->displayPages(dirtyMask);
    dirtyMask = 0;
  }
}

// GVRAMサイズ取得
uint16_t tOLEDScreen::getGRAMsize() {
  return (uint16_t)(OLED_WIDTH * (OLED_HEIGHT >> 3));
}

// グラフィック表示用メモリアドレス参照
uint8_t* tOLEDScreen::getGRAM() {
  return oled ? oled->VRAM() : NULL;
}

void tOLEDScreen::update(bool forceAll) {
  if (!oled) return;
  if (forceAll) {
    oled->displayPages(0xFFU);
    dirtyMask = 0;
  } else if (dirtyMask) {
    oled->displayPages(dirtyMask);
    dirtyMask = 0;
  }
}

// バッチ描画モード切替 (false解除時に変更済みページを1回の転送でまとめて出力)
void tOLEDScreen::setBatch(bool enable) {
  batchMode = enable;
  if (!batchMode && oled && dirtyMask) {
    oled->displayPages(dirtyMask);
    dirtyMask = 0;
  }
}

// 初期化
void tOLEDScreen::init(const uint8_t* fnt, uint16_t ln, uint8_t kbd_type, uint8_t* extmem,
                       uint8_t vmode, int8_t rt, int8_t Hajst, int8_t Vajst, uint8_t ifmode) {
  (void)Hajst;
  (void)Vajst;
  BOOT_LOG("OLED: init enter");
  this->font = (uint8_t*)fnt;

  // 再初期化時のメモリリーク防止
  if (this->oled) {
    delete this->oled;
    this->oled = NULL;
  }

  if (ifmode == 0) {
#if OLED_DEV == 0
    BOOT_LOG("OLED: SH1106 I2C");
    this->oled = new Adafruit_SH1106(OLED_RST);
    if (this->oled) this->oled->begin(SH1106_SWITCHCAPVCC, SH1106_I2C_ADDRESS);
#else
    BOOT_LOG("OLED: SSD1306 I2C");
    this->oled = new Adafruit_SSD1306(OLED_RST);
    BOOT_LOG_HEX("OLED: addr", SSD1306_I2C_ADDRESS);
    if (this->oled) this->oled->begin(SSD1306_SWITCHCAPVCC, SSD1306_I2C_ADDRESS);
#endif
  } else {
#if OLED_DEV == 0
    BOOT_LOG("OLED: SH1106 SPI");
    this->oled = new Adafruit_SH1106(OLED_DC, OLED_RST, OLED_CS, 2);
    if (this->oled) this->oled->begin();
#else
    BOOT_LOG("OLED: SSD1306 SPI");
    this->oled = new Adafruit_SSD1306(OLED_DC, OLED_RST, OLED_CS, 2);
    if (this->oled) this->oled->begin();
#endif
  }
  if (!this->oled) return;

  dirtyMask = 0;
  batchMode = false;

  BOOT_LOG("OLED: setScreen");
  setScreen(vmode, (uint8_t)rt);
  BOOT_LOG("OLED: base.init");
  if (extmem == NULL) {
    tscreenBase::init(this->width, this->height, ln);
  } else {
    tscreenBase::init(this->width, this->height, ln, extmem);
  }

#if PS2DEV == 1
  BOOT_LOG_VAL("OLED: PS2", kbd_type);
  setupPS2(kbd_type);
#endif

  this->allowCtrl = true;
  BOOT_LOG("OLED: init done");
}

void tOLEDScreen::end() {
#if PS2DEV == 1
  endPS2();
#endif
  tscreenBase::end();
  if (this->oled) {
    delete this->oled;
    this->oled = NULL;
  }
}

void tOLEDScreen::INIT_DEV() {
}

// スクリーンモード設定
void tOLEDScreen::setScreen(uint8_t mode, uint8_t rt) {
  if (!oled || !font) return;
  if (mode < 1) mode = 1;
  if (mode > 3) mode = 3;
  this->oled->setRotation(rt & 3U);
  this->g_width  = (uint16_t)this->oled->width();
  this->g_height = (uint16_t)this->oled->height();

  this->fontEx = mode;
  this->f_width  = (uint16_t)(*(font + 0) * this->fontEx);
  this->f_height = (uint16_t)(*(font + 1) * this->fontEx);
  this->width    = (f_width > 0)  ? (uint16_t)(this->g_width  / this->f_width)  : 1;
  this->height   = (f_height > 0) ? (uint16_t)(this->g_height / this->f_height) : 1;
  this->fgcolor  = OLED_WHITE;
  this->bgcolor  = OLED_BLACK;
  this->oled->setCursor(0, 0);
  pos_gx = 0;
  pos_gy = 0;
}

// 8xN フォントの縦1列バイトを抽出する軽量共通ヘルパー (Flashサイズ圧縮)
static uint8_t extractFontCol(const uint8_t* glyph, uint8_t cx) {
  uint8_t bit = (uint8_t)(0x80U >> cx);
  uint8_t col_byte = 0U;
  for (uint8_t r = 0; r < 8U; r++) {
    if (glyph[r] & bit) col_byte |= (uint8_t)(1U << r);
  }
  return col_byte;
}

// 8xN フォントを rotation==0 && fontEx==1 の OLED VRAM ページへ直接書き込む高速ヘルパー
static void writeFontDirectPage(uint8_t* vram, uint8_t col_x, uint8_t page_y,
                                const uint8_t* glyph, uint8_t fw, uint16_t fg, uint16_t bg) {
  uint8_t* dst = vram + (uint16_t)page_y * OLED_WIDTH + col_x;
  uint8_t inv = (fg == 0 && bg != 0) ? 0xFFU : 0x00U;
  uint8_t same_fill = fg ? 0xFFU : 0x00U;

  for (uint8_t cx = 0; cx < fw; cx++) {
    if (col_x + cx >= OLED_WIDTH) break;
    dst[cx] = (fg == bg) ? same_fill : (uint8_t)(extractFontCol(glyph, cx) ^ inv);
  }
}

// カーソル表示
uint8_t tOLEDScreen::drawCurs(uint8_t x, uint8_t y) {
  if (!oled || !font || !screen || x >= width || y >= height) return 0;
  uint8_t c = VPEEK(x, y);
  int16_t px = (int16_t)(x * f_width);
  int16_t py = (int16_t)(y * f_height);

  if (oled->getRotation() == 0 && fontEx == 1 && f_height == 8 && f_width <= 8 && y < 8) {
    writeFontDirectPage(oled->VRAM(), (uint8_t)px, y, font + 3 + (uint16_t)c * 8, (uint8_t)f_width, bgcolor, fgcolor);
  } else {
    this->oled->fillRect(px, py, (int16_t)f_width, (int16_t)f_height, fgcolor);
    if (fontEx == 1)
      this->oled->drawBitmap(px, py, font + 3 + (uint16_t)c * 8, (int16_t)f_width, (int16_t)f_height, bgcolor);
    else
      drawBitmap_x2(px, py, font + 3 + (uint16_t)c * 8, (int16_t)(f_width / fontEx), (int16_t)(f_height / fontEx), bgcolor, fontEx);
  }
  flushIfNeeded(rectToPageMask(px, py, (int16_t)f_width, (int16_t)f_height));
  return 0;
}

// 文字の表示
void tOLEDScreen::WRITE(uint8_t x, uint8_t y, uint8_t c) {
  if (!oled || !font) return;
  int16_t px = (int16_t)(x * f_width);
  int16_t py = (int16_t)(y * f_height);

  if (oled->getRotation() == 0 && fontEx == 1 && f_height == 8 && f_width <= 8 && y < 8) {
    writeFontDirectPage(oled->VRAM(), (uint8_t)px, y, font + 3 + (uint16_t)c * 8, (uint8_t)f_width, fgcolor, bgcolor);
  } else {
    this->oled->fillRect(px, py, (int16_t)f_width, (int16_t)f_height, bgcolor);
    if (fontEx == 1)
      this->oled->drawBitmap(px, py, font + 3 + (uint16_t)c * 8, (int16_t)f_width, (int16_t)f_height, fgcolor);
    else
      drawBitmap_x2(px, py, font + 3 + (uint16_t)c * 8, (int16_t)(f_width / fontEx), (int16_t)(f_height / fontEx), fgcolor, fontEx);
  }
  dirtyMask |= rectToPageMask(px, py, (int16_t)f_width, (int16_t)f_height);
}

// グラフィックカーソル設定
void tOLEDScreen::set_gcursor(uint16_t x, uint16_t y) {
  this->pos_gx = x;
  this->pos_gy = y;
}

// グラフィック文字表示
void tOLEDScreen::gputch(uint8_t c) {
  if (!oled || !font) return;
  if (c == '\r') {
    pos_gx = 0;
    return;
  }
  if (c == '\n') {
    pos_gx = 0;
    pos_gy = (uint16_t)(pos_gy + f_height);
    if (pos_gy >= g_height) pos_gy = 0;
    return;
  }
  int16_t px = (int16_t)pos_gx;
  int16_t py = (int16_t)pos_gy;
  const uint8_t* glyph = this->font + 3 + (uint16_t)c * 8;
  if (oled->getRotation() == 0 && fontEx == 1 && f_height == 8 && f_width <= 8 &&
      px >= 0 && px < OLED_WIDTH && py >= 0 && py < OLED_HEIGHT) {
    // 1ドットごとの drawPixel() を廃し、VRAM 1〜2ページへ列単位で直接ビット合成
    uint8_t* vram = oled->VRAM();
    uint8_t page = (uint8_t)(py >> 3);
    uint8_t shift = (uint8_t)(py & 7U);
    uint8_t* dst0 = vram + (uint16_t)page * OLED_WIDTH + px;
    uint8_t* dst1 = (shift && page < 7U) ? (dst0 + OLED_WIDTH) : NULL;
    for (uint8_t cx = 0; cx < (uint8_t)f_width; cx++) {
      if (px + cx >= OLED_WIDTH) break;
      uint8_t col_byte = extractFontCol(glyph, cx);
      if (col_byte == 0U) continue;
      uint8_t m0 = (uint8_t)(col_byte << shift);
      if (fgcolor) dst0[cx] |= m0;
      else         dst0[cx] &= (uint8_t)~m0;
      if (dst1) {
        uint8_t m1 = (uint8_t)(col_byte >> (8U - shift));
        if (fgcolor) dst1[cx] |= m1;
        else         dst1[cx] &= (uint8_t)~m1;
      }
    }
  } else {
    drawBitmap_x2(px, py, glyph,
                  (int16_t)(this->f_width / this->fontEx), (int16_t)(this->f_height / this->fontEx),
                  this->fgcolor, this->fontEx);
  }

  this->pos_gx = (uint16_t)(this->pos_gx + this->f_width);
  if (this->pos_gx + this->f_width > this->g_width) {
    this->pos_gx = 0;
    this->pos_gy = (uint16_t)(this->pos_gy + this->f_height);
    if (this->pos_gy >= this->g_height) {
      this->pos_gy = 0;
    }
  }
  flushIfNeeded(rectToPageMask(px, py, (int16_t)f_width, (int16_t)f_height));
}

// 画面全消去
void tOLEDScreen::CLEAR() {
  if (!oled) return;
  memset(oled->VRAM(), bgcolor ? 0xFF : 0x00, getGRAMsize());
  pos_gx = 0;
  pos_gy = 0;
  flushIfNeeded(0xFFU);
}

void tOLEDScreen::cls() {
  bool prev = batchMode;
  batchMode = true;
  tscreenBase::cls();
  batchMode = prev;
  flushIfNeeded(0xFFU);
}

void tOLEDScreen::refresh() {
  bool prev = batchMode;
  batchMode = true;
  tscreenBase::refresh();
  batchMode = prev;
  flushIfNeeded(0xFFU);
}

void tOLEDScreen::scroll_up() {
  bool prev = batchMode;
  batchMode = true;
  tscreenBase::scroll_up();
  batchMode = prev;
  flushIfNeeded(0xFFU);
}

void tOLEDScreen::scroll_down() {
  bool prev = batchMode;
  batchMode = true;
  tscreenBase::scroll_down();
  batchMode = prev;
  flushIfNeeded(0xFFU);
}

// 行の消去
void tOLEDScreen::CLEAR_LINE(uint8_t l) {
  if (!oled) return;
  int16_t py = (int16_t)(l * f_height);
  this->oled->fillRect(0, py, (int16_t)g_width, (int16_t)f_height, bgcolor);
  flushIfNeeded(rectToPageMask(0, py, (int16_t)g_width, (int16_t)f_height));
}

// スクロールアップ（縦回転時の倍率二重移動バグ修正＆背景色反映）
void tOLEDScreen::SCROLL_UP() {
  if (!oled) return;
  uint8_t* vram = oled->VRAM();
  uint8_t fill = bgcolor ? 0xFFU : 0x00U;
  uint8_t rot = oled->getRotation();

  if (rot == 0) {
    uint16_t shift_pages = (fontEx < 8) ? fontEx : 8;
    if (shift_pages >= 8) {
      memset(vram, fill, OLED_WIDTH * 8);
    } else {
      memmove(vram, vram + OLED_WIDTH * shift_pages, OLED_WIDTH * (8 - shift_pages));
      memset(vram + OLED_WIDTH * (8 - shift_pages), fill, OLED_WIDTH * shift_pages);
    }
  } else if (rot == 2) {
    uint16_t shift_pages = (fontEx < 8) ? fontEx : 8;
    if (shift_pages >= 8) {
      memset(vram, fill, OLED_WIDTH * 8);
    } else {
      memmove(vram + OLED_WIDTH * shift_pages, vram, OLED_WIDTH * (8 - shift_pages));
      memset(vram, fill, OLED_WIDTH * shift_pages);
    }
  } else if (rot == 1) {
    uint16_t fh = (f_height < OLED_WIDTH) ? f_height : OLED_WIDTH;
    for (uint16_t i = 0; i < 8; i++) {
      if (fh < OLED_WIDTH) {
        memmove(vram + OLED_WIDTH * i + fh, vram + OLED_WIDTH * i, OLED_WIDTH - fh);
      }
      memset(vram + OLED_WIDTH * i, fill, fh);
    }
  } else { // rot == 3
    uint16_t fh = (f_height < OLED_WIDTH) ? f_height : OLED_WIDTH;
    for (uint16_t i = 0; i < 8; i++) {
      if (fh < OLED_WIDTH) {
        memmove(vram + OLED_WIDTH * i, vram + OLED_WIDTH * i + fh, OLED_WIDTH - fh);
      }
      memset(vram + OLED_WIDTH * i + (OLED_WIDTH - fh), fill, fh);
    }
  }
  flushIfNeeded(0xFFU);
}

// スクロールダウン（縦回転時の倍率二重移動バグ修正＆背景色反映）
void tOLEDScreen::SCROLL_DOWN() {
  if (!oled) return;
  uint8_t* vram = oled->VRAM();
  uint8_t fill = bgcolor ? 0xFFU : 0x00U;
  uint8_t rot = oled->getRotation();

  if (rot == 2) {
    uint16_t shift_pages = (fontEx < 8) ? fontEx : 8;
    if (shift_pages >= 8) {
      memset(vram, fill, OLED_WIDTH * 8);
    } else {
      memmove(vram, vram + OLED_WIDTH * shift_pages, OLED_WIDTH * (8 - shift_pages));
      memset(vram + OLED_WIDTH * (8 - shift_pages), fill, OLED_WIDTH * shift_pages);
    }
  } else if (rot == 0) {
    uint16_t shift_pages = (fontEx < 8) ? fontEx : 8;
    if (shift_pages >= 8) {
      memset(vram, fill, OLED_WIDTH * 8);
    } else {
      memmove(vram + OLED_WIDTH * shift_pages, vram, OLED_WIDTH * (8 - shift_pages));
      memset(vram, fill, OLED_WIDTH * shift_pages);
    }
  } else if (rot == 3) {
    uint16_t fh = (f_height < OLED_WIDTH) ? f_height : OLED_WIDTH;
    for (uint16_t i = 0; i < 8; i++) {
      if (fh < OLED_WIDTH) {
        memmove(vram + OLED_WIDTH * i + fh, vram + OLED_WIDTH * i, OLED_WIDTH - fh);
      }
      memset(vram + OLED_WIDTH * i, fill, fh);
    }
  } else { // rot == 1
    uint16_t fh = (f_height < OLED_WIDTH) ? f_height : OLED_WIDTH;
    for (uint16_t i = 0; i < 8; i++) {
      if (fh < OLED_WIDTH) {
        memmove(vram + OLED_WIDTH * i, vram + OLED_WIDTH * i + fh, OLED_WIDTH - fh);
      }
      memset(vram + OLED_WIDTH * i + (OLED_WIDTH - fh), fill, fh);
    }
  }
  flushIfNeeded(0xFFU);
}

// 指定行に1行挿入(下スクロール)
void tOLEDScreen::INSLINE(uint8_t l) {
  (void)l;
  refresh();
}

// 文字色指定
void tOLEDScreen::setColor(uint16_t fc, uint16_t bc) {
  fgcolor = (fc != 0) ? 1 : 0;
  bgcolor = (bc != 0) ? 1 : 0;
}

// 文字属性
void tOLEDScreen::setAttr(uint16_t attr) {
  (void)attr;
}

// ビットマップの拡大描画
void tOLEDScreen::drawBitmap_x2(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h,
                                uint16_t color, uint16_t ex, uint8_t f) {
  if (!oled || !bitmap || w <= 0 || h <= 0 || ex == 0) return;
  int16_t b = (int16_t)((w + 7) >> 3);
  for (int16_t j = 0; j < h; j++) {
    const uint8_t* rowPtr = bitmap + j * b;
    for (int16_t i = 0; i < w; i++) {
      bool on = (rowPtr[i >> 3] & (0x80U >> (i & 7))) != 0;
      if (on) {
        if (ex == 1)
          this->oled->drawPixel((int16_t)(x + i), (int16_t)(y + j), color);
        else
          this->oled->fillRect((int16_t)(x + i * ex), (int16_t)(y + j * ex), (int16_t)ex, (int16_t)ex, color);
      } else if (f) {
        if (ex == 1)
          this->oled->drawPixel((int16_t)(x + i), (int16_t)(y + j), bgcolor);
        else
          this->oled->fillRect((int16_t)(x + i * ex), (int16_t)(y + j * ex), (int16_t)ex, (int16_t)ex, bgcolor);
      }
    }
  }
}

// ドット描画（変更ページのみ高速転送）
void tOLEDScreen::pset(int16_t x, int16_t y, uint16_t c) {
  if (!oled) return;
  this->oled->drawPixel(x, y, c);
  flushIfNeeded(rectToPageMask(x, y, 1, 1));
}

// 線の描画（外接矩形ページのみ高速転送）
void tOLEDScreen::line(int16_t x1, int16_t y1, int16_t x2, int16_t y2, uint16_t c) {
  if (!oled) return;
  this->oled->drawLine(x1, y1, x2, y2, c);
  int16_t rx = (x1 < x2) ? x1 : x2;
  int16_t ry = (y1 < y2) ? y1 : y2;
  int16_t rw = (int16_t)(((x1 < x2) ? (x2 - x1) : (x1 - x2)) + 1);
  int16_t rh = (int16_t)(((y1 < y2) ? (y2 - y1) : (y1 - y2)) + 1);
  flushIfNeeded(rectToPageMask(rx, ry, rw, rh));
}

// 円の描画（外接矩形ページのみ高速転送）
void tOLEDScreen::circle(int16_t x, int16_t y, int16_t r, uint16_t c, int8_t f) {
  if (!oled || r < 0) return;
  if (f)
    this->oled->fillCircle(x, y, r, c);
  else
    this->oled->drawCircle(x, y, r, c);
  flushIfNeeded(rectToPageMask((int16_t)(x - r), (int16_t)(y - r), (int16_t)(r * 2 + 1), (int16_t)(r * 2 + 1)));
}

// 四角の描画（対象ページのみ高速転送）
void tOLEDScreen::rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c, int8_t f) {
  if (!oled || w <= 0 || h <= 0) return;
  if (f)
    this->oled->fillRect(x, y, w, h, c);
  else
    this->oled->drawRect(x, y, w, h, c);
  flushIfNeeded(rectToPageMask(x, y, w, h));
}

// ビットマップの描画
void tOLEDScreen::bitmap(int16_t x, int16_t y, uint8_t* adr, uint16_t index, uint16_t w, uint16_t h,
                         uint16_t d, uint16_t rgb, uint8_t mode) {
  (void)mode;
  if (!oled || !adr || w == 0 || h == 0 || d == 0) return;
  uint8_t* bmp = adr + ((uint32_t)((w + 7U) >> 3) * h * index);
  uint16_t drawColor = (rgb != 0) ? 1 : fgcolor;
  this->drawBitmap_x2(x, y, (const uint8_t*)bmp, (int16_t)w, (int16_t)h, drawColor, d, 1);
  flushIfNeeded(rectToPageMask(x, y, (int16_t)(w * d), (int16_t)(h * d)));
}

// 指定座標のドットの取得
uint16_t tOLEDScreen::gpeek(int16_t x, int16_t y) {
  if (!oled) return 0;
  return this->oled->getPixel(x, y);
}

// 指定領域のピクセル有無チェック（ループ変数 (j, i) 参照バグ修正）
int16_t tOLEDScreen::ginp(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) {
  if (!oled || w <= 0 || h <= 0) return 0;
  for (int16_t i = y; i < y + h; i++) {
    for (int16_t j = x; j < x + w; j++) {
      if (this->gpeek(j, i) == c) {
        return 1;
      }
    }
  }
  return 0;
}

// キャラクタ画面スクロール（バッチ更新で一括転送）
void tOLEDScreen::cscroll(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t d) {
  bool prev = batchMode;
  batchMode = true;
  tGraphicScreen::cscroll(x, y, w, h, d);
  batchMode = prev;
  flushIfNeeded(rectToPageMask((int16_t)(x * f_width), (int16_t)(y * f_height),
                               (int16_t)(w * f_width), (int16_t)(h * f_height)));
}

// グラフィックスクロール（1ページ内マスク合成・ビット漏れ防止・範囲クランプ完備）
static const uint8_t remap[4][4] = { {0, 1, 2, 3}, {2, 3, 1, 0}, {1, 0, 3, 2}, {3, 2, 0, 1} };

void tOLEDScreen::gscroll(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t mode) {
  if (!oled || w <= 0 || h <= 0 || mode >= 4) return;
  uint8_t rot = this->oled->getRotation() & 3U;
  mode = remap[rot][mode];

  switch (rot) {
    case 1:
      swap(x, y);
      swap(w, h);
      x = (int16_t)(OLED_WIDTH - x - w);
      break;
    case 2:
      x = (int16_t)(OLED_WIDTH - x - w);
      y = (int16_t)(OLED_HEIGHT - y - h);
      break;
    case 3:
      swap(x, y);
      swap(w, h);
      y = (int16_t)(OLED_HEIGHT - y - h);
      break;
    default:
      break;
  }

  // 物理座標範囲への安全クランプ
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x >= OLED_WIDTH || y >= OLED_HEIGHT) return;
  if (x + w > OLED_WIDTH)  w = (int16_t)(OLED_WIDTH - x);
  if (y + h > OLED_HEIGHT) h = (int16_t)(OLED_HEIGHT - y);
  if (w <= 0 || h <= 0) return;

  uint8_t* bmp = this->getGRAM();
  if (!bmp) return;

  int16_t top_by = (int16_t)(y >> 3);
  int16_t end_by = (int16_t)((y + h - 1) >> 3);
  uint8_t top_rem = (uint8_t)(y & 7);
  uint8_t end_rem = (uint8_t)((y + h) & 7);

  auto pageAreaMask = [&](int16_t page) -> uint8_t {
    uint8_t m = 0xFFU;
    if (page == top_by && top_rem != 0) m &= (uint8_t)(0xFFU << top_rem);
    if (page == end_by && end_rem != 0) m &= (uint8_t)((1U << end_rem) - 1U);
    return m;
  };

  switch (mode) {
    case 0: // 上 (LSB方向へ1bitシフト)
      for (int16_t i = x; i < x + w; i++) {
        uint8_t carry = 0;
        for (int16_t j = end_by; j >= top_by; j--) {
          uint16_t addr = (uint16_t)(j * OLED_WIDTH + i);
          uint8_t area = pageAreaMask(j);
          uint8_t d = bmp[addr];
          uint8_t next_carry = (uint8_t)((d & 0x01U) << 7);
          uint8_t shifted = (uint8_t)(((d & area) >> 1) | carry) & area;
          bmp[addr] = (uint8_t)((d & (uint8_t)~area) | shifted);
          carry = next_carry;
        }
      }
      break;

    case 1: // 下 (MSB方向へ1bitシフト)
      for (int16_t i = x; i < x + w; i++) {
        uint8_t carry = 0;
        for (int16_t j = top_by; j <= end_by; j++) {
          uint16_t addr = (uint16_t)(j * OLED_WIDTH + i);
          uint8_t area = pageAreaMask(j);
          uint8_t d = bmp[addr];
          uint8_t next_carry = (uint8_t)((d & 0x80U) >> 7);
          uint8_t shifted = (uint8_t)(((d & area) << 1) | carry) & area;
          bmp[addr] = (uint8_t)((d & (uint8_t)~area) | shifted);
          carry = next_carry;
        }
      }
      break;

    case 2: // 右
      for (int16_t j = top_by; j <= end_by; j++) {
        uint8_t* row = bmp + j * OLED_WIDTH + x;
        uint8_t area = pageAreaMask(j);
        if (area == 0xFFU) {
          if (w > 1) memmove(row + 1, row, (size_t)(w - 1));
          row[0] = 0;
        } else {
          uint8_t keep = (uint8_t)~area;
          for (int16_t i = w - 1; i >= 1; i--) {
            row[i] = (uint8_t)((row[i] & keep) | (row[i - 1] & area));
          }
          row[0] &= keep;
        }
      }
      break;

    case 3: // 左
      for (int16_t j = top_by; j <= end_by; j++) {
        uint8_t* row = bmp + j * OLED_WIDTH + x;
        uint8_t area = pageAreaMask(j);
        if (area == 0xFFU) {
          if (w > 1) memmove(row, row + 1, (size_t)(w - 1));
          row[w - 1] = 0;
        } else {
          uint8_t keep = (uint8_t)~area;
          for (int16_t i = 0; i < w - 1; i++) {
            row[i] = (uint8_t)((row[i] & keep) | (row[i + 1] & area));
          }
          row[w - 1] &= keep;
        }
      }
      break;
  }

  uint8_t pageMask = 0;
  for (int16_t j = top_by; j <= end_by; j++) {
    pageMask |= (uint8_t)(1U << j);
  }
  flushIfNeeded(pageMask);
}

#endif // !defined(USE_OLED) || (USE_OLED == 1)
