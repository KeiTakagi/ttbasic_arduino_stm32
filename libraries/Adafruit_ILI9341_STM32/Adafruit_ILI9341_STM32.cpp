//
// file: Adafruit_ILI9341_STM32.cpp
// STM32duino 公式コア対応 軽量 ILI9341 SPI TFT ドライバ実装
//

#include "Adafruit_ILI9341_STM32.h"

#define MADCTL_MY  0x80
#define MADCTL_MX  0x40
#define MADCTL_MV  0x20
#define MADCTL_BGR 0x08

// ILI9341 標準初期化コマンドテーブル (コマンド, 引数数+遅延フラグ, 引数...)
static const uint8_t PROGMEM initcmd[] = {
  0xEF, 3, 0x03, 0x80, 0x02,
  0xCF, 3, 0x00, 0xC1, 0x30,
  0xED, 4, 0x64, 0x03, 0x12, 0x81,
  0xE8, 3, 0x85, 0x00, 0x78,
  0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,
  0xF7, 1, 0x20,
  0xEA, 2, 0x00, 0x00,
  ILI9341_PWCTR1, 1, 0x23,
  ILI9341_PWCTR2, 1, 0x10,
  ILI9341_VMCTR1, 2, 0x3E, 0x28,
  ILI9341_VMCTR2, 1, 0x86,
  ILI9341_MADCTL, 1, 0x48,
  ILI9341_PIXFMT, 1, 0x55,
  ILI9341_FRMCTR1, 2, 0x00, 0x18,
  ILI9341_DFUNCTR, 3, 0x08, 0x82, 0x27,
  0xF2, 1, 0x00,
  ILI9341_GAMMASET, 1, 0x01,
  ILI9341_GMCTRP1, 15, 0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08,
                       0x4E, 0xF1, 0x37, 0x07, 0x10, 0x03,
                       0x0E, 0x09, 0x00,
  ILI9341_GMCTRN1, 15, 0x00, 0x0E, 0x14, 0x03, 0x11, 0x07,
                       0x31, 0xC1, 0x48, 0x08, 0x0F, 0x0C,
                       0x31, 0x36, 0x0F,
  ILI9341_SLPOUT, 0x80,
  ILI9341_DISPON, 0x80,
  0x00
};

Adafruit_ILI9341_STM32::Adafruit_ILI9341_STM32(int8_t cs, int8_t dc, int8_t rst, SPIClass& spi)
    : Adafruit_GFX(ILI9341_TFTWIDTH, ILI9341_TFTHEIGHT),
      _spi(&spi),
      _spiSettings(24000000, MSBFIRST, SPI_MODE0),
      _cs(cs),
      _dc(dc),
      _rst(rst),
      _rotation(0),
      _windowFirstWrite(false) {
}

void Adafruit_ILI9341_STM32::begin(uint32_t freq) {
  _spiSettings = SPISettings(freq, MSBFIRST, SPI_MODE0);

  pinMode(_dc, OUTPUT);
  digitalWrite(_dc, HIGH);
  pinMode(_cs, OUTPUT);
  digitalWrite(_cs, HIGH);

  _spi->begin();

  if (_rst >= 0) {
    pinMode(_rst, OUTPUT);
    digitalWrite(_rst, HIGH);
    delay(5);
    digitalWrite(_rst, LOW);
    delay(20);
    digitalWrite(_rst, HIGH);
    delay(150);
  } else {
    writecommand(ILI9341_SWRESET);
    delay(150);
  }

  const uint8_t* addr = initcmd;
  uint8_t cmd;
  startWrite();
  while ((cmd = pgm_read_byte(addr++)) > 0) {
    uint8_t numArgs = pgm_read_byte(addr++);
    uint8_t x = numArgs & 0x7F;
    writeCmdNoCS(cmd);
    if (x > 0) {
      digitalWrite(_dc, HIGH);
      while (x--) {
        _spi->transfer(pgm_read_byte(addr++));
      }
    }
    if (numArgs & 0x80) {
      endWrite();
      delay(150);
      startWrite();
    }
  }
  endWrite();

  _width = ILI9341_TFTWIDTH;
  _height = ILI9341_TFTHEIGHT;
}

void Adafruit_ILI9341_STM32::writecommand(uint8_t c) {
  startWrite();
  writeCmdNoCS(c);
  endWrite();
}

void Adafruit_ILI9341_STM32::writedata(uint8_t d) {
  startWrite();
  writeDataNoCS(d);
  endWrite();
}

void Adafruit_ILI9341_STM32::setRotation(uint8_t m) {
  _rotation = m & 3;
  uint8_t madctl;
  switch (_rotation) {
    case 0:
      madctl = MADCTL_MX | MADCTL_BGR;
      _width = ILI9341_TFTWIDTH;
      _height = ILI9341_TFTHEIGHT;
      break;
    case 1:
      madctl = MADCTL_MV | MADCTL_BGR;
      _width = ILI9341_TFTHEIGHT;
      _height = ILI9341_TFTWIDTH;
      break;
    case 2:
      madctl = MADCTL_MY | MADCTL_BGR;
      _width = ILI9341_TFTWIDTH;
      _height = ILI9341_TFTHEIGHT;
      break;
    case 3:
    default:
      madctl = MADCTL_MX | MADCTL_MY | MADCTL_MV | MADCTL_BGR;
      _width = ILI9341_TFTHEIGHT;
      _height = ILI9341_TFTWIDTH;
      break;
  }
  rotation = _rotation;
  startWrite();
  writeCmdNoCS(ILI9341_MADCTL);
  writeDataNoCS(madctl);
  endWrite();
}

void Adafruit_ILI9341_STM32::invertDisplay(bool i) {
  writecommand(i ? ILI9341_INVON : ILI9341_INVOFF);
}

void Adafruit_ILI9341_STM32::setAddrWindowNoCS(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
  writeCmdNoCS(ILI9341_CASET);
  digitalWrite(_dc, HIGH);
  _spi->transfer16(x0);
  _spi->transfer16(x1);

  writeCmdNoCS(ILI9341_PASET);
  digitalWrite(_dc, HIGH);
  _spi->transfer16(y0);
  _spi->transfer16(y1);

  writeCmdNoCS(ILI9341_RAMWR);
  digitalWrite(_dc, HIGH);
}

void Adafruit_ILI9341_STM32::setAddrWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
  startWrite();
  setAddrWindowNoCS(x0, y0, x1, y1);
  endWrite();
  _windowFirstWrite = true;
}

void Adafruit_ILI9341_STM32::writeColorRunNoCS(uint16_t color, uint32_t count) {
  while (count--) {
    _spi->transfer16(color);
  }
}

void Adafruit_ILI9341_STM32::pushColor(uint16_t color) {
  startWrite();
  writeCmdNoCS(_windowFirstWrite ? ILI9341_RAMWR : ILI9341_RAMWRC);
  digitalWrite(_dc, HIGH);
  _spi->transfer16(color);
  endWrite();
  _windowFirstWrite = false;
}

void Adafruit_ILI9341_STM32::pushColors(uint16_t* data, uint16_t len, uint8_t first) {
  if (!data || len == 0) return;
  bool useStart = (first != 0) || _windowFirstWrite;
  startWrite();
  // CS切替やSDアクセスを跨いでも安全に継続書込みできるよう RAMWR / RAMWRC を明示発行
  writeCmdNoCS(useStart ? ILI9341_RAMWR : ILI9341_RAMWRC);
  digitalWrite(_dc, HIGH);
  uint8_t chunk[64];
  uint16_t idx = 0;
  while (idx < len) {
    uint16_t n = len - idx;
    if (n > 32) n = 32;
    for (uint16_t i = 0; i < n; i++) {
      uint16_t c = data[idx + i];
      chunk[i * 2] = (uint8_t)(c >> 8);
      chunk[i * 2 + 1] = (uint8_t)(c & 0xFF);
    }
    _spi->transfer(chunk, (size_t)(n * 2));
    idx += n;
  }
  endWrite();
  _windowFirstWrite = false;
}

void Adafruit_ILI9341_STM32::drawPixel(int16_t x, int16_t y, uint16_t color) {
  if (x < 0 || x >= _width || y < 0 || y >= _height) return;
  startWrite();
  setAddrWindowNoCS((uint16_t)x, (uint16_t)y, (uint16_t)x, (uint16_t)y);
  _spi->transfer16(color);
  endWrite();
}

void Adafruit_ILI9341_STM32::drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) {
  if (x < 0 || x >= _width || h <= 0) return;
  if (y < 0) {
    h += y;
    y = 0;
  }
  if (y >= _height || h <= 0) return;
  if (y + h > _height) h = _height - y;

  startWrite();
  setAddrWindowNoCS((uint16_t)x, (uint16_t)y, (uint16_t)x, (uint16_t)(y + h - 1));
  writeColorRunNoCS(color, (uint32_t)h);
  endWrite();
}

void Adafruit_ILI9341_STM32::drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) {
  if (y < 0 || y >= _height || w <= 0) return;
  if (x < 0) {
    w += x;
    x = 0;
  }
  if (x >= _width || w <= 0) return;
  if (x + w > _width) w = _width - x;

  startWrite();
  setAddrWindowNoCS((uint16_t)x, (uint16_t)y, (uint16_t)(x + w - 1), (uint16_t)y);
  writeColorRunNoCS(color, (uint32_t)w);
  endWrite();
}

void Adafruit_ILI9341_STM32::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  if (w <= 0 || h <= 0) return;
  if (x < 0) {
    w += x;
    x = 0;
  }
  if (y < 0) {
    h += y;
    y = 0;
  }
  if (x >= _width || y >= _height || w <= 0 || h <= 0) return;
  if (x + w > _width) w = _width - x;
  if (y + h > _height) h = _height - y;

  startWrite();
  setAddrWindowNoCS((uint16_t)x, (uint16_t)y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));
  writeColorRunNoCS(color, (uint32_t)w * (uint32_t)h);
  endWrite();
}

void Adafruit_ILI9341_STM32::fillScreen(uint16_t color) {
  fillRect(0, 0, _width, _height, color);
}

uint16_t Adafruit_ILI9341_STM32::readPixel(int16_t x, int16_t y) {
  if (x < 0 || x >= _width || y < 0 || y >= _height) return 0;

  // ILI9341 の読出しクロック上限は低いため 10MHz 以下で読み出す
  _spi->beginTransaction(SPISettings(8000000, MSBFIRST, SPI_MODE0));
  digitalWrite(_cs, LOW);

  writeCmdNoCS(ILI9341_CASET);
  digitalWrite(_dc, HIGH);
  _spi->transfer16((uint16_t)x);
  _spi->transfer16((uint16_t)x);

  writeCmdNoCS(ILI9341_PASET);
  digitalWrite(_dc, HIGH);
  _spi->transfer16((uint16_t)y);
  _spi->transfer16((uint16_t)y);

  writeCmdNoCS(ILI9341_RAMRD);
  digitalWrite(_dc, HIGH);
  (void)_spi->transfer(0x00); // ダミーリード
  uint8_t r = _spi->transfer(0x00);
  uint8_t g = _spi->transfer(0x00);
  uint8_t b = _spi->transfer(0x00);

  digitalWrite(_cs, HIGH);
  _spi->endTransaction();

  return color565(r, g, b);
}

uint16_t Adafruit_ILI9341_STM32::color565(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
