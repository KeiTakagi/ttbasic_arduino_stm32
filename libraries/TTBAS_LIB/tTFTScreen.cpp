//
// file: tTFTScreen.cpp
// ILI9341利用ターミナルスクリーン制御クラス
//
// 2017/08/12 修正 SPI2を利用に修正
// 2017/08/25 修正 グラフィック描画対応
// 2017/08/28 スクリーン用メモリに確保済領域指定対応
// 2017/11/05 デバッグ用出力消し忘れミスの対応
// 2018/08/18 修正 init()に横位置補正、縦位置補正引数の追加（抽象クラスとのインタフェース互換のため）
// 2018/08/30 修正 bmpDraw()でモノラルBMP暫定対応
// 2018/08/31 修正 Arduino STM32最新版（mastarブランチ）の場合、Adafruit_ILI9341_STM(修正版)利用に修正
// 2018/08/31 修正 gpeek(),ginp()の実装
// 2018/09/03 修正 WRITE(),drawCus()の高速化（v0.85より2.75倍)
// 2018/09/03 修正 drawFont()の追加、refresh_line()の高速化（V0.85よりスクロール速度10倍),cscroll()のサポート
// 2018/09/14 修正 revt()で色コード0～8が利用できない不具合を対応
// 2026/10/31 修正 STM32duino公式コア対応
//                 USE_TFT==1ガード追加
//

#include "tTFTScreen.h"

#if USE_TFT == 1
#include <string.h>
#include "ps22tty.h"
#include "sdfiles.h"

#define BUFFPIXEL 20
#define SD_BEGIN() SD.begin(F_CPU/4,SD_CS)

#ifndef TFT_CS
#define TFT_CS      PB11
#endif
#ifndef TFT_DC
#define TFT_DC      PB12
#endif
#ifndef TFT_RST
#define TFT_RST     -1
#endif

#define BOT_FIXED_AREA 0 // Number of lines in bottom fixed area (lines counted from bottom of screen)
#define TOP_FIXED_AREA 0 // Number of lines in top fixed area (lines counted from top of screen)
#define ILI9341_VSCRDEF  0x33
#define ILI9341_VSCRSADD 0x37

// カラーコードテーブル(0 ～ 8:シリアルコンソール色互換）
static const uint16_t tbl_color[] =
     { ILI9341_BLACK, ILI9341_RED, ILI9341_GREEN, ILI9341_MAROON, ILI9341_BLUE, ILI9341_MAGENTA, ILI9341_CYAN, ILI9341_WHITE, ILI9341_YELLOW };

tTFTScreen::~tTFTScreen() {
  end();
}

void tTFTScreen::end() {
#if PS2DEV == 1
  endPS2();
#endif
  tscreenBase::end();
  if (this->tft) {
    delete this->tft;
    this->tft = NULL;
  }
  if (this->pSPI) {
    this->pSPI->end();
    delete this->pSPI;
    this->pSPI = NULL;
  }
}

// 初期化
void tTFTScreen::init(const uint8_t* fnt, uint16_t ln, uint8_t kbd_type, uint8_t* extmem, uint8_t vmode, int8_t rt, int8_t Hajst, int8_t Vajst, uint8_t ifmode) {
  (void)Hajst;
  (void)Vajst;
  (void)ifmode;
  this->font = (uint8_t*)fnt; // フォントテーブル
  // 再初期化時のリーク防止
  if (this->tft) {
    delete this->tft;
    this->tft = NULL;
  }
  if (this->pSPI) {
    this->pSPI->end();
    delete this->pSPI;
    this->pSPI = NULL;
  }
#if defined(ARDUINO_ARCH_STM32)
  pSPI = new SPIClass(PB15, PB14, PB13);
#else
  pSPI = new SPIClass(2);
#endif
  this->tft = new Adafruit_ILI9341_STM32(TFT_CS, TFT_DC, TFT_RST, *pSPI); // Use hardware SPI
  this->tft->begin();   // TFT利用開始
  setScreen(vmode, rt); // スクリーンモード,画面回転指定
  // コンソールの初期化
  if (extmem == NULL) {
    tscreenBase::init(this->width, this->height, ln);
  } else {
    tscreenBase::init(this->width, this->height, ln, extmem);
  }

#if PS2DEV == 1
  setupPS2(kbd_type);
#endif
  this->allowCtrl = true;
}


// 依存デバイスの初期化
void tTFTScreen::INIT_DEV() {

}


// スクリーンモード設定
//  引数 
//   mode :スクリーンモード 1 ～ 6
//   rt   :画面回転        0 ～ 3
//
void tTFTScreen::setScreen(uint8_t mode, uint8_t rt) {
  this->tft->setRotation(rt);                      // 画面回転
  this->g_width  = this->tft->width();             // 横ドット数
  this->g_height = this->tft->height();            // 縦ドット数

  this->fontEx = mode;                             // フォント倍率
  this->f_width  = *(font+0)*this->fontEx;         // 横フォントドット数
  this->f_height = *(font+1)*this->fontEx;         // 縦フォントドット数
  this->width  = this->g_width  / this->f_width;   // 横文字数
  this->height = this->g_height / this->f_height;  // 縦文字数
  this->fgcolor = ILI9341_WHITE;                   // 文字色
  this->bgcolor = ILI9341_BLACK;                   // 背景色
  this->tft->setCursor(0, 0);                      // TFTグラフィックカーソル原点
  pos_gx =0;  pos_gy =0;                           // グラフィック座標原点
}

// 文字の表示(※フォント横サイズは8ドットまで対応)    
// 引数
//  cx     : 横座標 0 ～ width-1
//  cy     : 縦座標 0 ～ height-1
//  code   : キャラクターコード
//  fgcolor: 文字色
//  gbcolor: 背景色
// 
//

void tTFTScreen::drawFont(int16_t cx, int16_t cy, uint8_t code, uint16_t _fgcolor, uint16_t _bgcolor) {
  int16_t gx = (int16_t)(cx * f_width);
  int16_t gy = (int16_t)(cy * f_height);
  uint16_t bf_w = *(font + 0);
  uint16_t bf_h = *(font + 1);
  const uint8_t* fadr = font + 3 + (uint16_t)code * 8;
  uint16_t bpos = 0;

  tft->setAddrWindow(gx, gy, gx + f_width - 1, gy + f_height - 1);
  for (uint16_t row = 0; row < bf_h; row++) {
    uint8_t bits = *fadr++;
    for (uint8_t hex = 0; hex < fontEx; hex++) {
      uint8_t mask = 0x80U;
      for (uint16_t col = 0; col < bf_w; col++, mask >>= 1) {
        uint16_t font_color = (bits & mask) ? _fgcolor : _bgcolor;
        for (uint8_t wex = 0; wex < fontEx; wex++) {
          buf[bpos++] = font_color;
          if (bpos == TFTBUFSIZE) {
            tft->pushColors(buf, TFTBUFSIZE, 0);
            bpos = 0;
          }
        }
      }
    }
  }
  if (bpos) {
    tft->pushColors(buf, bpos, 0);
  }
}

// 行のリフレッシュ表示（境界チェック＆fontEx倍率時の行バッファ再利用高速化）
void tTFTScreen::refresh_line(uint16_t l) {
  if (!screen || !font || l >= height) return;
  uint16_t bf_w = *(font + 0);
  uint16_t bf_h = *(font + 1);
  uint16_t line_px = (uint16_t)(f_width * width);
  if (line_px == 0 || line_px > TFTBUFSIZE) return;

  tft->setAddrWindow(0, (int16_t)(f_height * l), (int16_t)(line_px - 1), (int16_t)(f_height * l + f_height - 1));
  for (uint16_t row = 0; row < bf_h; row++) {
    uint16_t bpos = 0;
    for (uint16_t col = 0; col < width; col++) {
      uint8_t c = VPEEK(col, l);
      uint8_t bits = *(font + 3 + (uint16_t)c * 8 + row);
      uint8_t mask = 0x80U;
      for (uint16_t px = 0; px < bf_w; px++, mask >>= 1) {
        uint16_t font_color = (bits & mask) ? fgcolor : bgcolor;
        for (uint8_t wex = 0; wex < fontEx; wex++) {
          buf[bpos++] = font_color;
        }
      }
    }
    // 同じ展開済みラインを fontEx 回再利用送信（CPU展開コスト 1/fontEx）
    for (uint8_t hex = 0; hex < fontEx; hex++) {
      tft->pushColors(buf, line_px, 0);
    }
  }
}

// キャラクタ画面スクロール
// x: スクロール開始位置 x
// y: スクロール開始位置 y
// w: スクロール幅
// h: スクロール高さ
// d:方向

void tTFTScreen::cscroll(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t d) {
  tGraphicScreen::cscroll(x, y, w,h,d);
  //refresh();
}

  
// カーソル表示
// 引数
//  x : 横座標 0 ～ width-1
//  y : 縦座標 0 ～ height-1
//
uint8_t tTFTScreen::drawCurs(uint8_t x, uint8_t y) {
  uint8_t c= VPEEK(x, y);                                        // カーソル位置のキャラクターコード取得
  drawFont(x, y, c, bgcolor, fgcolor);
  return 0;
}

// 文字の表示
// 引数
//  x : 横座標 0 ～ width-1
//  y : 縦座標 0 ～ height-1
//  c : キャラクターコード
//
void tTFTScreen::WRITE(uint8_t x, uint8_t y, uint8_t c) {
  drawFont(x, y, c, fgcolor, bgcolor);
}

// グラフィックカーソル設定
void tTFTScreen::set_gcursor(uint16_t x, uint16_t y) {
  this->pos_gx = x;
  this->pos_gy = y;
}

// グラフィック文字表示
void  tTFTScreen::gputch(uint8_t c) {
  if (c == '\r') {
    this->pos_gx = 0;
    return;
  }
  if (c == '\n') {
    this->pos_gx = 0;
    this->pos_gy += this->f_height;
    if (this->pos_gy >= this->g_height) this->pos_gy = 0;
    return;
  }
  drawBitmap_x2( this->pos_gx, this->pos_gy, this->font+3+((uint16_t)c)*8,
    	           this->f_width/ this->fontEx,  this->f_height/this->fontEx,  this->fgcolor, this->fontEx);

  this->pos_gx += this->f_width;
  if (this->pos_gx + this->f_width > this->g_width) {
     this->pos_gx = 0;
     this->pos_gy += this->f_height;
     if (this->pos_gy >= this->g_height) this->pos_gy = 0;
  }
};


// 画面全消去
void tTFTScreen::CLEAR() {
  tft->fillScreen( bgcolor);
  pos_gx =0;  pos_gy =0;
}

// 行の消去
void tTFTScreen::CLEAR_LINE(uint8_t l) {
  tft->fillRect(0,l*f_height,g_width,f_height,bgcolor);
}

void tTFTScreen::scrollFrame(uint16_t vsp) {
  tft->writecommand(ILI9341_VSCRSADD);
  tft->writedata(vsp >> 8);
  tft->writedata(vsp);
}

// スクロールアップ
void tTFTScreen::SCROLL_UP() {
 refresh();
}

// スクロールダウン
void tTFTScreen::SCROLL_DOWN() {
  INSLINE(0);
}

// 指定行に1行挿入(下スクロール)
void tTFTScreen::INSLINE(uint8_t l) {
  (void)l;
  refresh();
}

// 文字色指定
void tTFTScreen::setColor(uint16_t fc, uint16_t bc) {
  fgcolor = (fc > 8) ? fc : tbl_color[fc];
  bgcolor = (bc > 8) ? bc : tbl_color[bc];
}

// 文字属性
void tTFTScreen::setAttr(uint16_t attr) {
  (void)attr;
}

// ビットマップの拡大描画
// 引数
//  x       : 横描画位置 
//  y       : 縦描画位置
//  bitmap  : モノラルビットマップ画像格納アドレス
//  w       : モノラルビットマップ画像の幅
//  h       : モノラルビットマップ画像の高さ 
//  color   : 描画色
//  ex      : 倍率
//  f       : 背景色描画フラグ 0: 描画しない(デフォルト) 1:描画する
//
void tTFTScreen::drawBitmap_x2(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h,uint16_t color, uint16_t ex, uint8_t f) {
  if (!tft || !bitmap || w <= 0 || h <= 0 || ex == 0) return;
  int16_t b = (w + 7) >> 3; // 横バイト数
  // 背景あり・等倍・画面内収容時は setAddrWindow + pushColors でバッチ高速転送
  if (f && ex == 1 && x >= 0 && y >= 0 &&
      (int32_t)x + w <= (int32_t)this->tft->width() &&
      (int32_t)y + h <= (int32_t)this->tft->height()) {
    this->tft->setAddrWindow(x, y, (int16_t)(x + w - 1), (int16_t)(y + h - 1));
    uint16_t cnt = 0;
    for (int16_t row = 0; row < h; row++) {
      const uint8_t* rptr = bitmap + row * b;
      for (int16_t col = 0; col < w; col++) {
        this->buf[cnt++] = (rptr[col >> 3] & (0x80U >> (col & 7))) ? color : bgcolor;
        if (cnt >= TFTBUFSIZE) {
          this->tft->pushColors(this->buf, cnt);
          cnt = 0;
        }
      }
    }
    if (cnt > 0) {
      this->tft->pushColors(this->buf, cnt);
    }
    return;
  }
  for (int16_t row = 0; row < h; row++) { // 縦ドット数分ループ
    for (int16_t col = 0; col < w; col++ ) { // 横ドット数分ループ
      if (*(bitmap + row*b + (col>>3)) & (0x80 >> (col & 7))) {
        if (ex == 1) {  // ドットあり
           this->tft->drawPixel(x+col, y+row, color);  //1倍
        } else {
           tft->fillRect(x + col * ex, y + row * ex, ex, ex, color); // ex倍
        }
      } else {
        // ドットなし
        if (f) {
          // 黒を透明扱いしない
          if (ex == 1) {
            this->tft->drawPixel(x+col, y+row, bgcolor);
          } else {
            tft->fillRect(x + col * ex, y + row * ex, ex, ex, bgcolor);
          }
       }
     }
   }
 }
}

// カラービットマップの拡大描画
// 8ビット色: RRRGGGBB 
void tTFTScreen::colorDrawBitmap(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h, uint16_t ex, uint8_t f) {
  int16_t i, j;
  uint16_t color8,color16,r,g,b;
  for( j = 0; j < h; j++) {
    for(i = 0; i < w; i++ ) { 
      color8   = *(bitmap+w*j+i);
      r =  color8 >>5;
      g = (color8>>2)&7;
      b =  color8 & 3;
      color16 = this->tft->color565(r<<5,g<<5,b<<6); // RRRRRGGGGGGBBBBB
      if ( color16 || (!color16 && f) ) {
        // ドットあり
        if (ex == 1) {
          // 1倍
           this->tft->drawPixel(x+i, y+j, color16);
        } else {
            this->tft->fillRect(x + i * ex, y + j * ex, ex, ex, color16);
        }
     }
   }
 }
}


// ドット描画
void tTFTScreen::pset(int16_t x, int16_t y, uint16_t c) {
  if (c<=8)
    c = tbl_color[c];
    
  this->tft->drawPixel(x, y, c);
}

// 線の描画
void tTFTScreen::line(int16_t x1, int16_t y1, int16_t x2, int16_t y2, uint16_t c){
  if (c<=8)
    c = tbl_color[c];
  this->tft->drawLine(x1, y1, x2, y2, c);
}

// 円の描画
void tTFTScreen::circle(int16_t x, int16_t y, int16_t r, uint16_t c, int8_t f) {
 if (c<=8)
    c = tbl_color[c];
 if(f)
   this->tft->fillCircle(x, y, r, c);
 else
   this->tft->drawCircle(x, y, r, c);
}

// 四角の描画
void tTFTScreen::rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c, int8_t f) {
  if (c<=8)
    c = tbl_color[c];
 if(f)
   this->tft->fillRect(x, y, w, h, c);
 else
   this->tft->drawRect(x, y, w, h, c);
}

// ビットマップの描画
void  tTFTScreen::bitmap(int16_t x, int16_t y, uint8_t* adr, uint16_t index, uint16_t w, uint16_t h, uint16_t d, uint16_t rgb,uint8_t mode) {
  uint8_t*bmp;
  if (mode == 0) {
    // モノラルビットマップ画像の描画
    if (rgb <= 8)
      rgb = tbl_color[rgb];
    bmp = adr + ((w + 7) / 8) * h * index;
    this->drawBitmap_x2(x, y, (const uint8_t*)bmp, w, h, rgb, d, 1);
  } else {
    // 16ビット色ビットマップ画像の描画
    bmp = adr + w * h * index;
    this->colorDrawBitmap(x, y, (const uint8_t*)bmp, w, h, d, 1);
  }  
}


// These read 16- and 32-bit types from the SD card file.
// BMP data is stored little-endian, Arduino is little-endian too.
// May need to reverse subscript order if porting elsewhere.
// 本関数はAdafruit_ILI9341_STMライブラリのサンプルspitftbitmapを利用しています
//
static uint16_t read16(File &f) {
  uint16_t result;
  ((uint8_t *)&result)[0] = f.read(); // LSB
  ((uint8_t *)&result)[1] = f.read(); // MSB
  return result;
}

static uint32_t read32(File &f) {
  uint32_t result;
  ((uint8_t *)&result)[0] = f.read(); // LSB
  ((uint8_t *)&result)[1] = f.read();
  ((uint8_t *)&result)[2] = f.read();
  ((uint8_t *)&result)[3] = f.read(); // MSB
  return result;
}

//
// ビットマックロード
// 本関数はAdafruit_ILI9341_STMライブラリのサンプルspitftbitmapを利用しています
//

uint8_t tTFTScreen::bmpDraw(char *filename, int16_t x, uint16_t y, uint16_t bx, uint16_t by, uint16_t bw, uint16_t bh, uint8_t mode) {
  if (!filename || x < 0 || x >= this->tft->width() || (int)y >= this->tft->height())
    return 10;

  File     bmpFile;
  int      bmpWidth, bmpHeight;
  uint8_t  bmpDepth;
  uint32_t bmpImageoffset;
  uint32_t rowSize;
  uint8_t  sdbuffer[3 * BUFFPIXEL];
  uint8_t  buffidx = sizeof(sdbuffer);
  bool     goodBmp = false;
  bool     flip    = true;
  uint8_t  rc = 0;
  uint16_t bc = mode ? fgcolor : bgcolor;
  uint16_t fc = mode ? bgcolor : fgcolor;

  if (SD_BEGIN() == false)
    return SD_ERR_INIT;
  bmpFile = SD.open(filename);
  if (!bmpFile) {
    rc = SD_ERR_OPEN_FILE;
    goto ERROR;
  }

  if (read16(bmpFile) == 0x4D42) {
    (void)read32(bmpFile);
    (void)read32(bmpFile);
    bmpImageoffset = read32(bmpFile);
    (void)read32(bmpFile);
    bmpWidth  = (int)read32(bmpFile);
    bmpHeight = (int)read32(bmpFile);
    if (bmpWidth > 0 && bmpHeight != 0 && read16(bmpFile) == 1) {
      bmpDepth = (uint8_t)read16(bmpFile);
      if ((bmpDepth == 24 || bmpDepth == 1) && (read32(bmpFile) == 0)) {
        if (bmpHeight < 0) {
          bmpHeight = -bmpHeight;
          flip = false;
        }
        rowSize = (bmpDepth == 24)
            ? (uint32_t)((bmpWidth * 3 + 3) & ~3)
            : (uint32_t)((((bmpWidth + 7) >> 3) + 3) & ~3);

        if ((int)bx < bmpWidth && (int)by < bmpHeight) {
          if (bw == 0 || (int)bx + (int)bw > bmpWidth)  bw = (uint16_t)(bmpWidth - (int)bx);
          if (bh == 0 || (int)by + (int)bh > bmpHeight) bh = (uint16_t)(bmpHeight - (int)by);
          if (x + (int)bw > this->tft->width())  bw = (uint16_t)(this->tft->width() - x);
          if ((int)y + (int)bh > this->tft->height()) bh = (uint16_t)(this->tft->height() - (int)y);

          if (bw > 0 && bh > 0) {
            goodBmp = true;
            this->tft->setAddrWindow(x, (int16_t)y, (int16_t)(x + bw - 1), (int16_t)(y + bh - 1));
            for (int row = (int)by; row < (int)by + (int)bh; row++) {
              uint32_t pos = bmpImageoffset +
                  (uint32_t)(flip ? (bmpHeight - 1 - row) : row) * rowSize +
                  ((bmpDepth == 24) ? ((uint32_t)bx * 3U) : ((uint32_t)bx >> 3));
              if (bmpFile.position() != pos) {
                bmpFile.seek(pos);
                buffidx = sizeof(sdbuffer);
              }
              int end_col = (int)bx + (int)bw;
              int buf_avail = 0;
              uint16_t line_cnt = 0;
              for (int col = (int)bx; col < end_col; ) {
                if (buffidx >= buf_avail) {
                  int got = bmpFile.read(sdbuffer, sizeof(sdbuffer));
                  if (got <= 0) break;
                  buffidx = 0;
                  buf_avail = got;
                }
                if (bmpDepth == 24) {
                  // 3バイト揃わない短小破損データでの残存バッファ読取を防止
                  if (buf_avail - buffidx < 3) break;
                  uint8_t b = sdbuffer[buffidx++];
                  uint8_t g = sdbuffer[buffidx++];
                  uint8_t r = sdbuffer[buffidx++];
                  this->buf[line_cnt++] = this->tft->color565(r, g, b);
                  col++;
                } else {
                  uint8_t px = sdbuffer[buffidx++];
                  int rem = end_col - col;
                  int bits = (rem < 8) ? rem : 8;
                  if (line_cnt + (uint16_t)bits > TFTBUFSIZE) {
                    this->tft->pushColors(this->buf, line_cnt);
                    line_cnt = 0;
                  }
                  for (int i = 0; i < bits; i++) {
                    this->buf[line_cnt++] = (px & (0x80U >> i)) ? fc : bc;
                  }
                  col += bits;
                }
                if (line_cnt >= TFTBUFSIZE) {
                  this->tft->pushColors(this->buf, line_cnt);
                  line_cnt = 0;
                }
              }
              if (line_cnt > 0) {
                this->tft->pushColors(this->buf, line_cnt);
              }
            }
          }
        }
      }
    }
  }

  bmpFile.close();
ERROR:
  SD.end();
  if (!goodBmp && rc == 0) {
    rc = 10;
  }
  return rc;
}

// 指定座標の色コード取得
uint16_t tTFTScreen::gpeek(int16_t x, int16_t y) {
  return this->tft->readPixel(x, y);
}

// 指定範囲の指定色コード有無のチェック（ループ変数(j,i)＆カラーコード変換修正）
int16_t tTFTScreen::ginp(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) {
  if (w <= 0 || h <= 0) return 0;
  if (c <= 8) c = tbl_color[c];
  for (int16_t i = y; i < y + h; i++) {
    for (int16_t j = x; j < x + w; j++) {
      if (this->gpeek(j, i) == c) {
        return 1;
      }
    }
  }
  return 0;
}  
#endif // USE_TFT  
