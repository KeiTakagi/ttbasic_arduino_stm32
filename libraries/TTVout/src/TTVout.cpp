/*
 Copyright (c) 2010 Myles Metzer

 Permission is hereby granted, free of charge, to any person
 obtaining a copy of this software and associated documentation
 files (the "Software"), to deal in the Software without
 restriction, including without limitation the rights to use,
 copy, modify, merge, publish, distribute, sublicense, and/or sell
 copies of the Software, and to permit persons to whom the
 Software is furnished to do so, subject to the following
 conditions:

 The above copyright notice and this permission notice shall be
 included in all copies or substantial portions of the Software.

 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
 OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
 HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
 WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
 OTHER DEALINGS IN THE SOFTWARE.
*/

/* A note about how Color is defined for this version of TVout
 *
 * Where ever choosing a color is mentioned the following are true:
 *   BLACK =0
 *  WHITE =1
 *  INVERT  =2
 *  All others will be ignored.
*/

/*
// Arduino Stm32用 TTVout(TVout互換ライブラリ) v0.1
// 修正日 2017/01/12 by たま吉さん, オリジナルTVout.cppからの一部流用
// 修正日 2017/02/04 SPIのSPI2.dmaSend()を自作関数に置き換え, by たま吉さん
// 修正日 2017/02/27 描画処理にビットバンドを利用するように修正
// 修正日 2017/02/28 draw_circle()のオリジナルの不具合修正
// 修正日 2017/03/03 TNTSC->v2.2対応
// 修正日 2017/03/24 tone()の初期化不具合修正,PWM初期化処理追加
// 修正日 2017/04/13 draw_rect,draw_circleの引数の型の変更,48MHz対応のための修正
// 修正日 2017/04/26 draw_rectのオリジナル版の不具合対応
// 修正日 2017/04/26 print系の座標引数型をuint8_tからuint16_tに変更
// 更新日 2017/04/30 SPI1,SPI2の選択指定を可能に修正
// 更新日 2017/05/10 draw_rectの不具合対応
// 更新日 2017/05/10 toneのクロック48MHz対応
// 更新日 2017/05/10 draw_circleの不具合対応
// 更新日 2017/05/16 toneの停止時、HIGHとなる不具合を対応
// 更新日 2017/06/25, NTSCオブジェクトを動的生成に修正,NTSCの外部メモリ領域指定対応
// 更新日 2017/07/29,shift()のUP処理の不具合（VRAM外への書込み)対応
// 更新日 2017/11/18, hres(),hres()の戻り値をint16_tに変更
// 修正日 2018/08/03 draw_rect,draw_circleの反転塗りつぶし処理の不具合対応

//
//
// ※このプログラムソースの一部は、 Myles Metzers氏作成が作成、Avamanderが修正公開している
//   Arduino用TVoutライブラリを流用しています。
//   ・Avamander修正版(本ライブラリの流用元ライブラリ)
//      公開サイト Avamander/Arduino-tvout https://github.com/Avamander/arduino-tvout/
//   ・TVoutオリジナル版
//      公開サイト arduino-tvout https://code.google.com/archive/p/arduino-tvout/downloads
//      開発ブログ http://vwlowen.co.uk/arduino/tvout/tvout.htm
//
//
//   2.次のAPIを見サポートです。
//       void force_vscale(char sfactor);
//       void force_outstart(uint8_t time);
//       void force_linestart(uint8_t line);
//       void set_vbi_hook(void (*func)());
//       void set_hbi_hook(void (*func)());
//
//   3.TVout用のフォントTVoutfontsは含まれていません
//   https://github.com/Avamander/arduino-tvout/ より入手して利用して下さい  
//
//   4. 2026/10/31 STM32duino公式コア対応
//      ・tone()/noTone()をArduino標準関数に置換
//      ・ビットバンド定数をCMSIS標準(SRAM_BB_BASE/SRAM_BASE)に置換
//
*/

#include <TTVout.h>

const int pwmOutPin = PB9;      // tone用 PWM出力ピン

// tone用
short tone_pin = -1;        // pin for outputting sound
short tone_freq = 444;      // tone frequency (0=pause)

// TTVout利用開始
void TTVout::begin(uint8_t mode, uint8_t spino, uint8_t* extram) {
    TNTSC->begin(mode, spino, extram);   // NTSCビデオ出力開始
    init( TNTSC->VRAM(),  // フレームバッファ指定
          TNTSC->width(),   // 画面横サイズ指定
          TNTSC->height()   // 画面縦サイズ指定
    );
    // 注: PB9/TIM4 サウンド出力は sound.cpp が管理するため、ここでは PB9 や ::tone(TIM3) に触れない
}

//
// 初期化
//
void TTVout::init(uint8_t* vram, uint16_t width, uint16_t height) {
  _screen = vram;
  _width  = width;
  _height = height;
  _hres   = _width / 8;
  _vres   = _height;
  _adr = _screen
      ? (volatile uint32_t*)(SRAM_BB_BASE + ((uint32_t)(uintptr_t)_screen - SRAM_BASE) * 32UL)
      : NULL;
}

// フレーム間待ち
void TTVout::delay_frame(uint16_t x) {
  TNTSC->delay_frame(x);
}

// ブランキング期間開始フック設定
void TTVout::setBktmStartHook(void (*func)()) {
  TNTSC->setBktmStartHook(func);
}

// ブランキング期間終了フック設定
void TTVout::setBktmEndHook(void (*func)()) {
  TNTSC->setBktmEndHook(func);
}

// 点を描画する
void TTVout::set_pixel(int16_t x, int16_t y, uint8_t d) {
	if ((x < 0) || (y < 0) || (x >= _width) || (y >= _height))
	  return;
  sp(x,y,d);
}

// 画面クリア
void TTVout::cls() {
  if (_screen) {
    memset(_screen, 0, (size_t)_vres * _hres);
  }
}

// 直線を引く
template <typename T> int _v_sgn(T val) {return (T(0) < val) - (val < T(0));}
#ifndef abs
#define abs(a)  (((a)>0) ? (a) : -(a))
#endif
#define swap(a,b) tmp =a;a=b;b=tmp
void TTVout::draw_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t dt){
   int dx=abs(x1-x0), dy=abs(y1-y0),sx=_v_sgn(x1-x0),sy=_v_sgn(y1-y0);
   int err=dx-dy; 
   if((x0!=x1)||(y0!=y1))set_pixel(x1,y1,dt);
   do{ set_pixel(x0,y0,dt);
       int e2=2*err;
       if (e2 > -dy){err-=dy;x0+=sx;}
       if (e2 <  dx){err+=dx;y0+=sy;}
   }   while ((x0!=x1)||(y0!=y1));
}

// 指定した座標の色の取得
uint8_t TTVout::get_pixel(int16_t x, int16_t y) {
  if (!_screen || x < 0 || y < 0 || x >= (int16_t)_width || y >= (int16_t)_height)
    return 0;
#if BITBAND==1
  return (uint8_t)_adr[(uint32_t)_width * (uint16_t)y + ((uint16_t)x & 0xfff8U) + 7U - ((uint16_t)x & 7U)];
#else
  return (_screen[((uint16_t)x >> 3) + (uint32_t)(uint16_t)y * _hres] & (0x80U >> ((uint16_t)x & 7U))) ? 1 : 0;
#endif
}

// 画面全体の指定した色で塗りつぶす
void TTVout::fill(uint8_t color) {
  if (!_screen) return;
  size_t total = (size_t)_vres * _hres;
  switch(color) {
    case BLACK:
      _cursor_x = 0;
      _cursor_y = 0;
      memset(_screen, 0x00, total);
      break;
    case WHITE:
      _cursor_x = 0;
      _cursor_y = 0;
      memset(_screen, 0xff, total);
      break;
    case INVERT: {
      size_t i = 0;
      if (((uintptr_t)_screen & 3U) == 0U) {
        uint32_t* p32 = reinterpret_cast<uint32_t*>(_screen);
        size_t words = total >> 2;
        for (size_t w = 0; w < words; w++) {
          p32[w] ^= 0xFFFFFFFFUL;
        }
        i = words << 2;
      }
      for (; i < total; i++) {
        _screen[i] = (uint8_t)~_screen[i];
      }
      break;
    }
  }
}

// 指定した色で横線を描画
void TTVout::draw_row(int16_t line, int16_t x0, int16_t x1, uint8_t c) {
  if (!_screen || line < 0 || line >= (int16_t)_height) return;
  if (x0 > x1) {
    int16_t tmp = x0;
    x0 = x1;
    x1 = tmp;
  }
  if (x1 < 0 || x0 >= (int16_t)_width) return;
  if (x0 < 0) x0 = 0;
  if (x1 >= (int16_t)_width) x1 = (int16_t)_width - 1;

  if (x0 == x1) {
    sp((uint16_t)x0, (uint16_t)line, c);
    return;
  }

  uint8_t lbit = (uint8_t)(0xffU >> (x0 & 7));
  uint8_t rbit = (uint8_t)~(0x7fU >> (x1 & 7));
  uint32_t b0 = (uint32_t)(x0 >> 3) + (uint32_t)_hres * (uint32_t)line;
  uint32_t b1 = (uint32_t)(x1 >> 3) + (uint32_t)_hres * (uint32_t)line;

  if (b0 == b1) {
    uint8_t mask = (uint8_t)(lbit & rbit);
    if (c == WHITE)       _screen[b0] |= mask;
    else if (c == BLACK)  _screen[b0] &= (uint8_t)~mask;
    else if (c == INVERT) _screen[b0] ^= mask;
    return;
  }

  if (c == WHITE) {
    _screen[b0++] |= lbit;
    if (b1 > b0) memset(&_screen[b0], 0xff, b1 - b0);
    _screen[b1] |= rbit;
  } else if (c == BLACK) {
    _screen[b0++] &= (uint8_t)~lbit;
    if (b1 > b0) memset(&_screen[b0], 0x00, b1 - b0);
    _screen[b1] &= (uint8_t)~rbit;
  } else if (c == INVERT) {
    _screen[b0++] ^= lbit;
    while (b0 < b1) _screen[b0++] ^= 0xffU;
    _screen[b1] ^= rbit;
  }
}

// 指定した色で縦線を描画
void TTVout::draw_column(int16_t row, int16_t y0, int16_t y1, uint8_t c) {
  if (!_screen || row < 0 || row >= (int16_t)_width) return;
  if (y1 < y0) {
    int16_t tmp = y0;
    y0 = y1;
    y1 = tmp;
  }
  if (y1 < 0 || y0 >= (int16_t)_height) return;
  if (y0 < 0) y0 = 0;
  if (y1 >= (int16_t)_height) y1 = (int16_t)_height - 1;

  if (y0 == y1) {
    sp((uint16_t)row, (uint16_t)y0, c);
    return;
  }

  uint8_t bit = (uint8_t)(0x80U >> (row & 7));
  uint32_t byte = (uint32_t)(row >> 3) + (uint32_t)y0 * _hres;
  if (c == WHITE) {
    while (y0 <= y1) {
      _screen[byte] |= bit;
      byte += _hres;
      y0++;
    }
  } else if (c == BLACK) {
    uint8_t nbit = (uint8_t)~bit;
    while (y0 <= y1) {
      _screen[byte] &= nbit;
      byte += _hres;
      y0++;
    }
  } else if (c == INVERT) {
    while (y0 <= y1) {
      _screen[byte] ^= bit;
      byte += _hres;
      y0++;
    }
  }
}

// 矩形描画
void TTVout::draw_rect(int16_t x0, int16_t y0, int16_t w, int16_t h, uint8_t c, int8_t fc) {
  if (w <= 0 || h <= 0) return;
  w--;
  h--;
  if (w == 0 && h == 0) {
    set_pixel(x0, y0, c);
  } else if (w == 0) {
    draw_column(x0, y0, y0 + h, c);
  } else if (h == 0) {
    draw_row(y0, x0, x0 + w, c);
  } else {
    if (fc != -1) {
      for (int16_t i = y0 + 1; i < y0 + h; i++) {
        draw_row(i, x0 + 1, x0 + w - 1, (uint8_t)fc);
      }
    }
    // 水平線・垂直線は高速な専用描画関数を使用
    draw_row(y0, x0, x0 + w, c);
    draw_row(y0 + h, x0, x0 + w, c);
    if (h > 1) {
      draw_column(x0, y0 + 1, y0 + h - 1, c);
      draw_column(x0 + w, y0 + 1, y0 + h - 1, c);
    }
  }
}

// 円の描画
void TTVout::draw_circle(int16_t x0, int16_t y0, int16_t radius, uint8_t c, int8_t fc) {

  int16_t f = 1 - radius;
  int16_t ddF_x = 1;
  int16_t ddF_y = -2 * radius;
  int16_t x = 0;
  int16_t y = radius;
  int16_t pyy = y,pyx = x;
  
  //there is a fill color

  if (fc != -1) 
    draw_row(y0,x0-radius,x0+radius,fc);
  
  set_pixel(x0, y0 + radius,c);
  set_pixel(x0, y0 - radius,c);
  set_pixel(x0 + radius, y0,c);
  set_pixel(x0 - radius, y0,c);
  
//  while(x < y) { 
  while(x+1 < y) {  // 2017/02/28 オリジナルの不具合修正
    if(f >= 0) {
      y--;
      ddF_y += 2;
      f += ddF_y;
    }
    x++;
    ddF_x += 2;
    f += ddF_x;
    
    //there is a fill color
    if (fc != -1) {
      //prevent double draws on the same rows
      if (pyy != y) {
        draw_row(y0+y,x0-x,x0+x,fc);
        draw_row(y0-y,x0-x,x0+x,fc);
      }
    	
      if (pyx != x && x != y) {
        draw_row(y0+x,x0-y,x0+y,fc);
        draw_row(y0-x,x0-y,x0+y,fc);
      }

      pyy = y;
      pyx = x;
    }
    set_pixel(x0 + x, y0 + y,c);
    set_pixel(x0 - x, y0 + y,c);
    set_pixel(x0 + x, y0 - y,c);
    set_pixel(x0 - x, y0 - y,c);
    set_pixel(x0 + y, y0 + x,c);
    set_pixel(x0 - y, y0 + x,c);
    set_pixel(x0 + y, y0 - x,c);
    set_pixel(x0 - y, y0 - x,c);
  }
}

// ビットマップ描画
void TTVout::bitmap(uint16_t x, uint16_t y, const unsigned char * bmp,
           uint16_t i, uint16_t width, uint16_t lines) {
  if (!_screen || !bmp || x >= _width || y >= _height) return;

  uint8_t rshift = (uint8_t)(x & 7U);
  uint8_t lshift = (uint8_t)(8U - rshift);
  if (width == 0) {
    width = *(bmp + i);
    i++;
  }
  if (lines == 0) {
    lines = *(bmp + i);
    i++;
  }
  if (width == 0 || lines == 0) return;

  uint8_t xtra = (width & 7U) ? (uint8_t)(width & 7U) : 8U;
  uint16_t wbytes = (uint16_t)((width + 7U) >> 3);
  uint16_t start_col = (uint16_t)(x >> 3);

  uint16_t max_lines = (uint16_t)(_height - y);
  if (lines > max_lines) lines = max_lines;

  for (uint16_t l = 0; l < lines; l++) {
    uint32_t row_base = (uint32_t)(y + l) * _hres;
    uint16_t col = start_col;
    uint8_t last_mask = (uint8_t)(0xffU << (8U - xtra));

    for (uint16_t b = 0; b < wbytes; b++) {
      uint8_t src = *(bmp + i + b);
      uint8_t valid_bits = (b + 1U == wbytes) ? last_mask : 0xffU;
      src &= valid_bits;

      uint8_t hi_mask = (uint8_t)(valid_bits >> rshift);
      if (col < _hres) {
        _screen[row_base + col] = (uint8_t)((_screen[row_base + col] & (uint8_t)~hi_mask) | (src >> rshift));
      }
      if (rshift != 0U && (col + 1U) < _hres) {
        uint8_t lo_mask = (uint8_t)(valid_bits << lshift);
        _screen[row_base + col + 1U] = (uint8_t)((_screen[row_base + col + 1U] & (uint8_t)~lo_mask) | (src << lshift));
      }
      col++;
    }
    i = (uint16_t)(i + wbytes);
  }
} // end of bitmap

// 画面のスクロール
void TTVout::shift(uint8_t distance, uint8_t direction) {
  if (!_screen || distance == 0 || _hres == 0 || _vres == 0) return;
  size_t total = (size_t)_vres * _hres;

  switch(direction) {
    case UP: {
      if (distance >= _vres) {
        memset(_screen, 0, total);
      } else {
        size_t move_bytes = (size_t)(_vres - distance) * _hres;
        memmove(_screen, _screen + (size_t)distance * _hres, move_bytes);
        memset(_screen + move_bytes, 0, total - move_bytes);
      }
      break;
    }
    case DOWN: {
      if (distance >= _vres) {
        memset(_screen, 0, total);
      } else {
        size_t shift_bytes = (size_t)distance * _hres;
        size_t move_bytes = total - shift_bytes;
        memmove(_screen + shift_bytes, _screen, move_bytes);
        memset(_screen, 0, shift_bytes);
      }
      break;
    }
    case LEFT: {
      if (distance >= _width) {
        memset(_screen, 0, total);
        break;
      }
      uint8_t byte_shift = (uint8_t)(distance >> 3);
      uint8_t bit_shift  = (uint8_t)(distance & 7U);
      for (uint16_t line = 0; line < _vres; line++) {
        uint8_t* row = _screen + (size_t)line * _hres;
        uint16_t copy_bytes = (uint16_t)(_hres - byte_shift);
        if (bit_shift == 0U) {
          memmove(row, row + byte_shift, copy_bytes);
        } else {
          for (uint16_t j = 0; j + 1U < copy_bytes; j++) {
            row[j] = (uint8_t)((row[j + byte_shift] << bit_shift) |
                               (row[j + byte_shift + 1U] >> (8U - bit_shift)));
          }
          row[copy_bytes - 1U] = (uint8_t)(row[_hres - 1U] << bit_shift);
        }
        if (byte_shift > 0U) {
          memset(row + copy_bytes, 0, byte_shift);
        }
      }
      break;
    }
    case RIGHT: {
      if (distance >= _width) {
        memset(_screen, 0, total);
        break;
      }
      uint8_t byte_shift = (uint8_t)(distance >> 3);
      uint8_t bit_shift  = (uint8_t)(distance & 7U);
      for (uint16_t line = 0; line < _vres; line++) {
        uint8_t* row = _screen + (size_t)line * _hres;
        uint16_t copy_bytes = (uint16_t)(_hres - byte_shift);
        if (bit_shift == 0U) {
          memmove(row + byte_shift, row, copy_bytes);
        } else {
          for (uint16_t j = copy_bytes; j > 1U; j--) {
            uint16_t dst_idx = (uint16_t)(j - 1U + byte_shift);
            uint16_t src_idx = (uint16_t)(j - 1U);
            row[dst_idx] = (uint8_t)((row[src_idx] >> bit_shift) |
                                     (row[src_idx - 1U] << (8U - bit_shift)));
          }
          row[byte_shift] = (uint8_t)(row[0] >> bit_shift);
        }
        if (byte_shift > 0U) {
          memset(row, 0, byte_shift);
        }
      }
      break;
    }
  }
} // end of shift


// フォントの選択
void TTVout::select_font(const unsigned char * f) {
  _font = f;
}

// 文字の表示
void TTVout::print_char(uint16_t x, uint16_t y, uint8_t c) {
  if (!_font) return;
  uint8_t first = *(_font + 2);
  if (c < first) return;
  c = (uint8_t)(c - first);
  bitmap(x, y, _font, (uint16_t)c * *(_font + 1) + 3U, *_font, *(_font + 1));
}

void TTVout::inc_txtline() {
  if (_cursor_y >= (_vres - *(_font+1)))
    shift(*(_font+1),UP);
  else
    _cursor_y += *(_font+1);
}

void TTVout::write(const char *str) {
  while (*str)
    write(*str++);
}

void TTVout::write(const uint8_t *buffer, uint8_t size) {
  while (size--)
    write(*buffer++);
}

void TTVout::write(uint8_t c) {
  switch(c) {
    case '\0':      //null
      break;
    case '\n':      //line feed
      _cursor_x = 0;
      inc_txtline();
      break;
    case 8:       //backspace
      _cursor_x -= *_font;
      print_char(_cursor_x,_cursor_y,' ');
      break;
    case 13:      //carriage return
      _cursor_x = 0;
      break;
    case 14:      //form feed new page(clear screen)
      break;
    default:
      if (_cursor_x >= (_hres*8 - *_font)) {
        _cursor_x = 0;
        inc_txtline();
        print_char(_cursor_x,_cursor_y,c);
      }
      else
        print_char(_cursor_x,_cursor_y,c);
      _cursor_x += *_font;
  }
}

void TTVout::print(const char str[]){
  write(str);
}

void TTVout::print(char c, int base){
  print((long) c, base);
}

void TTVout::print(unsigned char b, int base){
  print((unsigned long) b, base);
}

void TTVout::print(int n, int base){
  print((long) n, base);
}

void TTVout::print(unsigned int n, int base){
  print((unsigned long) n, base);
}

void TTVout::print(long n, int base){
  if (base == 0) {
    write(n);
  } else if (base == 10) {
    if (n < 0) {
      print('-');
      n = -n;
    }
    printNumber(n, 10);
  } else {
    printNumber(n, base);
  }
}

void TTVout::print(unsigned long n, int base) {
  if (base == 0) write(n);
  else printNumber(n, base);
}

void TTVout::print(double n, int digits) {
  printFloat(n, digits);
}

void TTVout::println(void) {
  print('\r');  print('\n');  
}

void TTVout::println(const char c[]) {
  print(c);  println();
}

void TTVout::println(char c, int base) {
  print(c, base);  println();
}

void TTVout::println(unsigned char b, int base) {
  print(b, base);  println();
}

void TTVout::println(int n, int base) {
  print(n, base);  println();
}

void TTVout::println(unsigned int n, int base) {
  print(n, base);  println();
}

void TTVout::println(long n, int base) {
  print(n, base);  println();
}

void TTVout::println(unsigned long n, int base) {
  print(n, base);  println();
}

void TTVout::println(double n, int digits) {
  print(n, digits);  println();
}

void TTVout::printPGM(const char str[]) {
  if (!str) return;
  char c;
  while ((c = *str) != '\0') {
    str++;
    write(c);
  }
}

void TTVout::printPGM(uint16_t x, uint16_t y, const char str[]) {
  if (!str) return;
  char c;
  _cursor_x = x; _cursor_y = y;
  while ((c = *str) != '\0') {
    str++;
    write(c);
  }
}

void TTVout::set_cursor(uint16_t x, uint16_t y) {
  _cursor_x = x; _cursor_y = y;
}

void TTVout::print(uint16_t x, uint16_t y, const char str[]) {
  _cursor_x = x;  _cursor_y = y;
  write(str);
}

void TTVout::print(uint16_t x, uint16_t y, char c, int base) {
  _cursor_x = x;  _cursor_y = y;
  print((long) c, base);
}

void TTVout::print(uint16_t x, uint16_t y, unsigned char b, int base) {
  _cursor_x = x;  _cursor_y = y;
  print((unsigned long) b, base);
}


void TTVout::print(uint16_t x, uint16_t y, int n, int base) {
  _cursor_x = x;  _cursor_y = y;
  print((long) n, base);
}

void TTVout::print(uint16_t x, uint16_t y, unsigned int n, int base) {
  _cursor_x = x;  _cursor_y = y;
  print((unsigned long) n, base);
}

void TTVout::print(uint16_t x, uint16_t y, long n, int base) {
  _cursor_x = x;  _cursor_y = y;
  print(n,base);
}

void TTVout::print(uint16_t x, uint16_t y, unsigned long n, int base) {
  _cursor_x = x;  _cursor_y = y;
  print(n,base);
}

void TTVout::print(uint16_t x, uint16_t y, double n, int digits) {
  _cursor_x = x;  _cursor_y = y;
  print(n,digits);
}

void TTVout::println(uint16_t x, uint16_t y, const char c[]){
  _cursor_x = x;  _cursor_y = y;
  print(c);  println();
}

void TTVout::println(uint16_t x, uint16_t y, char c, int base){
  _cursor_x = x;  _cursor_y = y;
  print(c, base);  println();
}

void TTVout::println(uint16_t x, uint16_t y, unsigned char b, int base){
  _cursor_x = x;  _cursor_y = y;
  print(b, base);  println();
}

void TTVout::println(uint16_t x, uint16_t y, int n, int base){
  _cursor_x = x;  _cursor_y = y;
  print(n, base);  println();
}

void TTVout::println(uint16_t x, uint16_t y, unsigned int n, int base){
  _cursor_x = x;  _cursor_y = y;
  print(n, base);  println();
}

void TTVout::println(uint16_t x, uint16_t y, long n, int base){
  _cursor_x = x;  _cursor_y = y;
  print(n, base);  println();
}

void TTVout::println(uint16_t x, uint16_t y, unsigned long n, int base){
  _cursor_x = x; _cursor_y = y;
  print(n, base); println();
}

void TTVout::println(uint16_t x, uint16_t y, double n, int digits){
  _cursor_x = x;  _cursor_y = y;
  print(n, digits);  println();
}

void TTVout::printNumber(unsigned long n, uint8_t base){
  unsigned char buf[8 * sizeof(long)]; // Assumes 8-bit chars. 
  unsigned long i = 0;

  if (n == 0) {
    print('0');
    return;
  } 

  while (n > 0) {
    buf[i++] = n % base;
    n /= base;
  }

  for (; i > 0; i--)
    print((char) (buf[i - 1] < 10 ?
      '0' + buf[i - 1] :
      'A' + buf[i - 1] - 10));
}

void TTVout::printFloat(double number, uint8_t digits) { 
  // Handle negative numbers
  if (number < 0.0)
  {
     print('-');
     number = -number;
  }

  // Round correctly so that print(1.999, 2) prints as "2.00"
  double rounding = 0.5;
  for (uint8_t i=0; i<digits; ++i)
    rounding /= 10.0;
  
  number += rounding;

  // Extract the integer part of the number and print it
  unsigned long int_part = (unsigned long)number;
  double remainder = number - (double)int_part;
  print(int_part);

  // Print the decimal point, but only if there are digits beyond
  if (digits > 0)
    print("."); 

  // Extract digits from the remainder one at a time
  while (digits-- > 0)
  {
    remainder *= 10.0;
    int toPrint = int(remainder);
    print(toPrint);
    remainder -= toPrint; 
  } 
}

// 音出し (TTBASICでは sound.cpp が TIM4/PB9 を専用管理するため ::tone/TIM3 競合を回避)
void TTVout::tone(uint16_t freq, uint16_t duration) {
#ifdef TTVOUT_USE_BUILTIN_TONE
  if (freq < 15 || freq > 50000) {
    noTone();
  } else {
    ::tone(pwmOutPin, freq, duration);
  }
#else
  (void)freq;
  (void)duration;
#endif
}

// 音の停止
void TTVout::noTone() {
#ifdef TTVOUT_USE_BUILTIN_TONE
  ::noTone(pwmOutPin);
#endif
}

