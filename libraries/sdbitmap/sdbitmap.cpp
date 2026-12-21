//
// sdbitmap.cpp
// ビットマップファイル操作クラス
// 2016/06/21 たま吉さん
// 2017/04/30,修正,オーバーフロー対応(unt8_tをuint16_tに変更)
// 2017/06/08,修正,getBitmap()に引数追加、幅指定不具合対応
//

#include "sdbitmap.h"
#define DEBUG_BMPLOAD 0

//
// コンストラクタ
//

sdbitmap::sdbitmap() {
	init();
}

sdbitmap::~sdbitmap() {
	close();
}

//
// 初期化
//
void sdbitmap::init() {
	_filename = NULL;
	_sts = 0;
	_bmpWidth = 0;
	_bmpHeight = 0;
	_bmpImageoffset = 0;
	_rowSize = 0;
	_imgSize = 0;
	_flip = true;
}

//
// ファイル名設定
//
void sdbitmap::setFilename(char* str) {
	_filename = str;	
}

//
// ワードデータ読み込み（EOF検証付き）
//
bool sdbitmap::read16(uint16_t* out) {
  uint8_t buf[2];
  if (!_bmpfile || _bmpfile.read(buf, 2) != 2) return false;
  *out = (uint16_t)((uint16_t)buf[0] | ((uint16_t)buf[1] << 8));
  return true;
}

//
// ロングデータ読み込み（EOF検証付き）
//
bool sdbitmap::read32(uint32_t* out) {
  uint8_t buf[4];
  if (!_bmpfile || _bmpfile.read(buf, 4) != 4) return false;
  *out = (uint32_t)buf[0] |
         ((uint32_t)buf[1] << 8) |
         ((uint32_t)buf[2] << 16) |
         ((uint32_t)buf[3] << 24);
  return true;
}


//
// ビットマップファイルのオープン 
// 引数なし
// 戻り値	0:正常終了
//			1:オープン失敗
//			2:フォーマットエラー
// 
uint8_t	sdbitmap::open() {
  uint32_t tmp_val = 0;
  uint16_t sig = 0, planes = 0, bmpDepth = 0;
  uint32_t rawWidth = 0, rawHeight = 0, comp = 0;
  _flip = true;

  close();
  if (!_filename || _filename[0] == '\0') {
    return 1;
  }

  _bmpfile = SD.open(_filename);
  if (!_bmpfile) {
    return 1; // オープン失敗
  }

  if (!read16(&sig) || sig != 0x4D42U ||
      !read32(&tmp_val) ||
      !read32(&tmp_val) ||
      !read32(&_bmpImageoffset) ||
      !read32(&tmp_val) ||
      !read32(&rawWidth) ||
      !read32(&rawHeight) ||
      !read16(&planes) || planes != 1U ||
      !read16(&bmpDepth) || bmpDepth != 1U ||
      !read32(&comp) || comp != 0UL) {
    close();
    return 2; // フォーマットエラー
  }

  int32_t sw = (int32_t)rawWidth;
  int32_t sh = (int32_t)rawHeight;
  if (sh < 0) {
    if (sh == INT32_MIN) {
      close();
      return 2;
    }
    sh = -sh;
    _flip = false;
  }
  if (sw <= 0 || sw > 4096 || sh <= 0 || sh > 4096) {
    close();
    return 2;
  }

  _bmpWidth  = (int16_t)sw;
  _bmpHeight = (int16_t)sh;
  _rowSize = (uint32_t)((((uint32_t)_bmpWidth + 7UL) >> 3) + 3UL) & ~3UL;
  _imgSize = _rowSize * (uint32_t)_bmpHeight;
  _sts = 1;
  return 0;
}

//
// ファイルのクローズ
//
void sdbitmap::close() {
  if (_bmpfile) {
    _bmpfile.close();
  }
  _sts = 0;
}

//
// 画像幅の取得
//
int16_t sdbitmap::getWidth() {
	return _bmpWidth;
}

//
// 画像高さの取得
//
int16_t sdbitmap::getHeight() {
	return _bmpHeight;
}

// 画像部サイズ(バイト)
uint32_t sdbitmap::getImageSize() {
	return _imgSize;
}

//
// ビットマップデータの取得
// 引数
//  bmp : データ格納アドレス
//  mode: 0:通常 1:反転
// 戻り値
//  0:     正常終了
//  0以外  異常終了
//
uint8_t sdbitmap::getBitmap(uint8_t*bmp, uint8_t mode) {
  return getBitmap(bmp, 0,0,0, 0, _bmpWidth, _bmpHeight, mode);
}


static void setVdata(uint8_t* ptr, uint8_t data, uint16_t x, uint16_t y, uint8_t len, uint16_t w) {
  if (!ptr || len == 0 || w == 0 || x >= w) return;
  if (len > 8U) len = 8U;
  if (x + len > w) len = (uint8_t)(w - x);
  ptr += (uint32_t)w * (y >> 3) + x;
  uint8_t bit = (uint8_t)(1U << (y & 7U));
  uint8_t nbit = (uint8_t)~bit;

  for (uint8_t i = 0; i < len; i++) {
    if (data & (uint8_t)(0x80U >> i))
      ptr[i] |= bit;
    else
      ptr[i] &= nbit;
  }
}

uint8_t sdbitmap::getBitmap(uint8_t*bmp, uint16_t x0, uint16_t y0, 
                            uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t mode, uint16_t offset, uint8_t vmode) {
  if (!bmp || !_bmpfile || _bmpWidth <= 0 || _bmpHeight <= 0 || w == 0 || h == 0) {
    return 1;
  }
  if (x >= (uint16_t)_bmpWidth || y >= (uint16_t)_bmpHeight) {
    return 1;
  }

  uint16_t max_w = (uint16_t)((uint16_t)_bmpWidth - x);
  uint16_t max_h = (uint16_t)((uint16_t)_bmpHeight - y);
  if (w > max_w) w = max_w;
  if (h > max_h) h = max_h;

  uint16_t bx = (uint16_t)(x >> 3);
  uint16_t bw = (uint16_t)((w + 7U) >> 3);
  uint8_t bit_w = (uint8_t)(w & 7U);

  if ((uint32_t)bx + bw > _rowSize) {
    return 1;
  }
  if (vmode == 0 && offset != 0 && offset < bw) {
    return 1;
  }

  uint32_t ptr = 0;
  uint8_t lineBuf[64];

  for (uint16_t row = y; row < (uint16_t)(y + h); row++) {
    uint32_t pos = _flip
        ? (_bmpImageoffset + (uint32_t)(_bmpHeight - 1 - row) * _rowSize + bx)
        : (_bmpImageoffset + (uint32_t)row * _rowSize + bx);

    if (_bmpfile.position() != pos) {
      if (!_bmpfile.seek(pos)) return 1;
    }

    if (vmode == 0) {
      // 通常形式: 1行分をチャンク一括読み込みして高速化
      uint16_t rem = bw;
      while (rem > 0) {
        uint16_t chunk = (rem > sizeof(lineBuf)) ? (uint16_t)sizeof(lineBuf) : rem;
        int got = _bmpfile.read(lineBuf, chunk);
        if (got != (int)chunk) return 1;
        if (mode) {
          for (uint16_t i = 0; i < chunk; i++) bmp[ptr++] = (uint8_t)~lineBuf[i];
        } else {
          memcpy(&bmp[ptr], lineBuf, chunk);
          ptr += chunk;
        }
        rem = (uint16_t)(rem - chunk);
      }
      if (bit_w && ptr > 0) {
        bmp[ptr - 1] &= (uint8_t)(0xffU << (8U - bit_w));
      }
      if (offset) ptr += (uint32_t)(offset - bw);
    } else {
      // モノクログラフィック液晶形式
      uint16_t col = 0;
      uint16_t rem = bw;
      while (rem > 0) {
        uint16_t chunk = (rem > sizeof(lineBuf)) ? (uint16_t)sizeof(lineBuf) : rem;
        int got = _bmpfile.read(lineBuf, chunk);
        if (got != (int)chunk) return 1;
        for (uint16_t i = 0; i < chunk; i++, col++) {
          uint8_t v = mode ? (uint8_t)~lineBuf[i] : lineBuf[i];
          uint8_t drawLen = (bit_w && (col + 1U == bw)) ? bit_w : 8U;
          setVdata(bmp, v, (uint16_t)(x0 + col * 8U), (uint16_t)(y0 + (row - y)), drawLen, offset);
        }
        rem = (uint16_t)(rem - chunk);
      }
    }
  }
  return 0;
}
  
//
// 指定位置から8ビット(1バイト)取り出し
//
uint8_t sdbitmap::getByte(uint16_t x, uint16_t y) {
  if (!_bmpfile || _bmpWidth <= 0 || _bmpHeight <= 0) return 0;
  uint16_t bx = (uint16_t)(x >> 3);
  uint8_t bit_x = (uint8_t)(x & 7U);

  if (bx >= _rowSize || y >= (uint16_t)_bmpHeight)
    return 0;

  uint32_t pos = _flip
      ? (_bmpImageoffset + (uint32_t)(_bmpHeight - 1 - y) * _rowSize + bx)
      : (_bmpImageoffset + (uint32_t)y * _rowSize + bx);

  if (_bmpfile.position() != pos) {
    if (!_bmpfile.seek(pos)) return 0;
  }

  int r1 = _bmpfile.read();
  if (r1 < 0) return 0;
  uint8_t d1 = (uint8_t)r1;
  uint8_t d2 = 0;
  if (bit_x) {
    d1 = (uint8_t)(d1 << bit_x);
    if (bx + 1U < _rowSize) {
      int r2 = _bmpfile.read();
      if (r2 >= 0) d2 = (uint8_t)((uint8_t)r2 >> (8U - bit_x));
    }
  }
  return (uint8_t)(d1 | d2);
}

uint8_t sdbitmap::getBitmapEx(uint8_t*bmp, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t mode) {
  if (!bmp || !_bmpfile || _bmpWidth <= 0 || _bmpHeight <= 0 || w == 0 || h == 0) {
    return 1;
  }
  if (x >= (uint16_t)_bmpWidth || y >= (uint16_t)_bmpHeight) {
    return 1;
  }
  if (w > (uint16_t)_bmpWidth - x) w = (uint16_t)((uint16_t)_bmpWidth - x);
  if (h > (uint16_t)_bmpHeight - y) h = (uint16_t)((uint16_t)_bmpHeight - y);

  uint16_t bx = (uint16_t)(x >> 3);
  uint8_t bit_x = (uint8_t)(x & 7U);
  uint16_t bw = (uint16_t)((w + 7U) >> 3);
  uint8_t bit_w = (uint8_t)(w & 7U);
  uint32_t ptr = 0;
  uint8_t lineBuf[65];

  for (uint16_t row = y; row < (uint16_t)(y + h); row++) {
    uint32_t pos = _flip
        ? (_bmpImageoffset + (uint32_t)(_bmpHeight - 1 - row) * _rowSize + bx)
        : (_bmpImageoffset + (uint32_t)row * _rowSize + bx);
    if (_bmpfile.position() != pos) {
      if (!_bmpfile.seek(pos)) return 1;
    }

    uint16_t need = (uint16_t)(bw + ((bit_x && (bx + bw < _rowSize)) ? 1U : 0U));
    if (need <= sizeof(lineBuf)) {
      // 1行一括読込高速パス
      int got = _bmpfile.read(lineBuf, need);
      if (got < (int)bw) return 1;
      for (uint16_t c = 0; c < bw; c++) {
        uint8_t v = lineBuf[c];
        if (bit_x) {
          uint8_t next = (c + 1U < (uint16_t)got) ? lineBuf[c + 1U] : 0U;
          v = (uint8_t)((v << bit_x) | (next >> (8U - bit_x)));
        }
        bmp[ptr++] = mode ? (uint8_t)~v : v;
      }
    } else {
      for (uint16_t col = x; col < (uint16_t)(x + w); col += 8U) {
        uint8_t v = getByte(col, row);
        bmp[ptr++] = mode ? (uint8_t)~v : v;
      }
    }
    if (bit_w && ptr > 0) {
      bmp[ptr - 1] &= (uint8_t)(0xffU << (8U - bit_w));
    }
  }
  return 0;
}
