//
// sdfiles.cpp
// SDカードファイル操作クラス
// 作成日 2017/06/04 by たま吉さん
// 修正履歴
//  2017/07/27, flist()で列数を指定可能
//  2018/11/16, fseek()の追加
//  2018/12/02, tmpOpen(),textOut()のオープン失敗時にSD.end()処理を行う追記
//  2026/12/19, 全体最適・脆弱性対策・高速化:
//              - USE_SD_CARD=0時の完全除外、未使用libBitmap依存削除
//              - tb_hal_puts/tb_hal_newline 連携でリンクエラー解消
//              - wildcard_match判定反転バグ修正、パストラバーサル/長パス検証追加
//              - File::read/write厳格戻り値検証、ハンドルリーク・二重SD.end修正
//              - readLine()の空行EOF誤認修正＆ブロック先読み高速化
//              - RTClock::unixToTm()利用によりnewlib localtime/tzset依存を完全撤廃
//

#include "sdfiles.h"

#if !defined(USE_SD_CARD) || (USE_SD_CARD == 1)

#include <sdbitmap.h>
#include <string.h>
#include <RTClock.h>

extern RTClock rtc;

// プラットフォーム層のコンソール出力関数（tb_platform_stm32.cpp で定義）
void tb_hal_puts(const char* s, uint8_t devno = 0);
void tb_hal_newline(uint8_t devno = 0);

#define SD_BEGIN() SD.begin(F_CPU / 4, cs)

// パス文字列の安全性検証（NULL、長さ超過、パストラバーサル ".." を拒否）
static bool isValidPath(const char* path, bool allowEmpty = false) {
  if (!path) return false;
  size_t len = 0;
  while (path[len] != '\0') {
    if (++len >= SD_PATH_LEN) return false;
  }
  if (len == 0) return allowEmpty;

  // セグメント単位で ".." を検出して拒否
  const char* p = path;
  while (*p) {
    while (*p == '/') p++;
    if (*p == '\0') break;
    const char* seg = p;
    while (*p && *p != '/') p++;
    if ((p - seg) == 2 && seg[0] == '.' && seg[1] == '.') {
      return false;
    }
  }
  return true;
}

// ワイルドカードでのマッチング (非再帰・安全設計)
// 一致: 0 / 不一致: 0以外
uint8_t wildcard_match(const char* wildcard, const char* target) {
  if (!wildcard || !target) return 1;
  const char* w = wildcard;
  const char* t = target;
  const char* star_w = NULL;
  const char* star_t = NULL;

  while (*t) {
    if (*w == '?' || *w == *t) {
      w++;
      t++;
    } else if (*w == '*') {
      star_w = w++;
      star_t = t;
    } else if (star_w) {
      w = star_w + 1;
      t = ++star_t;
    } else {
      return 1;
    }
  }
  while (*w == '*') {
    w++;
  }
  return (*w == '\0') ? 0 : 1;
}

// ファイルタイムスタンプコールバック関数（軽量グレゴリオ暦変換を使用）
void dateTime(uint16_t* date, uint16_t* time) {
  time_t tt = rtc.getTime();
  struct tm st;
  RTClock::unixToTm(tt, st);
  int year = st.tm_year + 1900;
  if (year < 1980 || year > 2107) {
    *date = FAT_DATE(2026, 1, 1);
    *time = FAT_TIME(0, 0, 0);
  } else {
    *date = FAT_DATE((uint16_t)year, (uint8_t)(st.tm_mon + 1), (uint8_t)st.tm_mday);
    *time = FAT_TIME((uint8_t)st.tm_hour, (uint8_t)st.tm_min, (uint8_t)st.tm_sec);
  }
}

// 初期設定
uint8_t sdfiles::init(uint8_t _cs) {
  cs = _cs;
  mounted = false;
  SdFile::dateTimeCallback(&dateTime);
  return 0;
}

#ifndef ENABLE_SD_DIAG_LOG
  #define ENABLE_SD_DIAG_LOG 0
#endif

#if ENABLE_SD_DIAG_LOG == 1
// SDカード診断ログ出力ヘルパー (Flash節約のため ENABLE_SD_DIAG_LOG==1 時のみコンパイル)
static void sdDiagPutHex(uint8_t v) {
  static const char hx[] = "0123456789ABCDEF";
  char s[5] = {'0', 'x', hx[(v >> 4) & 0x0F], hx[v & 0x0F], '\0'};
  tb_hal_puts(s, 0);
}

static const char* sdDiagErrorName(uint8_t err) {
  switch (err) {
    case 0x01: return "CMD0(no idle response / wiring,power,card)";
    case 0x02: return "CMD8(voltage check failed)";
    case 0x03: return "CMD17(read block failed)";
    case 0x04: return "CMD24(write block failed)";
    case 0x05: return "CMD25(write multi failed)";
    case 0x06: return "CMD58(read OCR failed)";
    case 0x07: return "ACMD23(set erase count failed)";
    case 0x08: return "ACMD41(init timeout / card busy or incompatible)";
    case 0x09: return "BAD_CSD(invalid CSD register)";
    case 0x0A: return "ERASE(failed)";
    case 0x0B: return "ERASE_SINGLE_BLOCK(failed)";
    case 0x0C: return "ERASE_TIMEOUT";
    case 0x0D: return "READ(data error)";
    case 0x0E: return "READ_REG(register read error)";
    case 0x0F: return "READ_TIMEOUT";
    case 0x10: return "STOP_TRAN";
    case 0x11: return "WRITE(data error)";
    case 0x12: return "WRITE_BLOCK_ZERO";
    case 0x13: return "WRITE_MULTIPLE";
    case 0x14: return "WRITE_PROGRAMMING";
    case 0x15: return "WRITE_TIMEOUT";
    case 0x16: return "SCK_RATE(invalid clock)";
    default:   return "UNKNOWN";
  }
}

static const char* sdDiagCardTypeName(uint8_t t) {
  switch (t) {
    case 1:  return "SD1(v1.x)";
    case 2:  return "SD2(v2.x SC)";
    case 3:  return "SDHC/SDXC";
    default: return "UNKNOWN";
  }
}

static void sdDiagReportFailure(uint8_t csPin) {
  // 1. MISO(PA6) の電気状態チェック (INPUT / INPUT_PULLUP)
  pinMode(PA6, INPUT);
  uint8_t m_flt = (uint8_t)digitalRead(PA6);
  pinMode(PA6, INPUT_PULLUP);
  uint8_t m_pu = (uint8_t)digitalRead(PA6);

  tb_hal_puts("[SD DIAG] FAIL: all SPI1 clocks (18M/9M/4.5MHz)", 0);
  tb_hal_newline(0);
  tb_hal_puts("[SD DIAG] CS=", 0);
  sdDiagPutHex(csPin);
  tb_hal_puts(" MISO(flt/pu)=", 0);
  sdDiagPutHex((uint8_t)((m_flt << 4) | m_pu));
  if (m_flt == 0 && m_pu == 0) {
    tb_hal_puts(" -> LOW stuck (GND short or card pulling LOW)", 0);
  } else if (m_flt == 0 && m_pu == 1) {
    tb_hal_puts(" -> FLOATING (disconnected or missing pull-up)", 0);
  } else {
    tb_hal_puts(" -> HIGH OK", 0);
  }
  tb_hal_newline(0);

  // 2. Sd2Card / SdVolume / SdFile 段階別診断
  Sd2Card dCard;
  SdVolume dVol;
  SdFile dRoot;
  if (!dCard.init(SPI_HALF_SPEED, csPin)) {
    uint8_t ec = dCard.errorCode();
    tb_hal_puts("[SD DIAG] STAGE=card.init err=", 0);
    sdDiagPutHex(ec);
    tb_hal_puts(" (", 0);
    tb_hal_puts(sdDiagErrorName(ec), 0);
    tb_hal_puts(") data=", 0);
    sdDiagPutHex(dCard.errorData());
    tb_hal_newline(0);
  } else if (!dVol.init(dCard)) {
    uint8_t ec = dCard.errorCode();
    tb_hal_puts("[SD DIAG] STAGE=volume.init err=", 0);
    sdDiagPutHex(ec);
    tb_hal_puts(" cardType=", 0);
    tb_hal_puts(sdDiagCardTypeName(dCard.type()), 0);
    tb_hal_puts(" (check FAT16/FAT32; exFAT/NTFS/FAT12 unsupported)", 0);
    tb_hal_newline(0);
  } else if (!dRoot.openRoot(dVol)) {
    tb_hal_puts("[SD DIAG] STAGE=openRoot fatType=", 0);
    sdDiagPutHex(dVol.fatType());
    tb_hal_puts(" (root dir open failed)", 0);
    tb_hal_newline(0);
  } else {
    dRoot.close();
    tb_hal_puts("[SD DIAG] STAGE=diag_OK cardType=", 0);
    tb_hal_puts(sdDiagCardTypeName(dCard.type()), 0);
    tb_hal_puts(" fatType=", 0);
    sdDiagPutHex(dVol.fatType());
    tb_hal_puts(" (passed at SPI_HALF_SPEED)", 0);
    tb_hal_newline(0);
    dCard.end();
    return;
  }
  dCard.end();

  // 3. card.init 失敗時はソフトSPI(約125kHz)でCMD0を直接送信しHW/SWを切り分け
  SPI.end();
  pinMode(csPin, OUTPUT); digitalWrite(csPin, HIGH);
  pinMode(PA5, OUTPUT);   digitalWrite(PA5, LOW);
  pinMode(PA7, OUTPUT);   digitalWrite(PA7, HIGH);
  pinMode(PA6, INPUT_PULLUP);
  auto swXfer = [](uint8_t out) -> uint8_t {
    uint8_t in = 0;
    for (uint8_t b = 0; b < 8; b++) {
      digitalWrite(PA7, (out & 0x80) ? HIGH : LOW);
      out <<= 1;
      delayMicroseconds(4);
      digitalWrite(PA5, HIGH);
      in = (uint8_t)((in << 1) | (digitalRead(PA6) ? 1 : 0));
      delayMicroseconds(4);
      digitalWrite(PA5, LOW);
    }
    return in;
  };
  for (uint8_t i = 0; i < 10; i++) swXfer(0xFF);
  digitalWrite(csPin, LOW);
  const uint8_t cmd0[6] = {0x40, 0x00, 0x00, 0x00, 0x00, 0x95};
  for (uint8_t i = 0; i < 6; i++) swXfer(cmd0[i]);
  uint8_t r1 = 0xFF;
  for (uint8_t i = 0; i < 16; i++) {
    r1 = swXfer(0xFF);
    if ((r1 & 0x80) == 0) break;
  }
  digitalWrite(csPin, HIGH);
  tb_hal_puts("[SD DIAG] SW-SPI CMD0 R1=", 0);
  sdDiagPutHex(r1);
  if (r1 == 0x01) {
    tb_hal_puts(" -> HW OK (check STM32 SPI1 config)", 0);
  } else if (r1 == 0xFF) {
    tb_hal_puts(" -> NO RESPONSE (check PA4/PA5/PA7 wiring, VCC/J1, slot, card)", 0);
  } else if (r1 == 0x00) {
    tb_hal_puts(" -> LOW STUCK (check MISO short, power drop, card)", 0);
  }
  tb_hal_newline(0);
}
#endif

// SDカードのマウント状態をキャッシュし、毎回SD.begin()/SD.end()するオーバーヘッドを解消
// 高速クロック(18MHz)で失敗する旧式SDカード(64MB等)や長配線向けに段階的フォールバックを実施
bool sdfiles::ensureMounted() {
  if (mounted) return true;
  if (SD.begin(F_CPU / 4, cs)) {
    mounted = true;
#if ENABLE_SD_DIAG_LOG == 1
    tb_hal_puts("[SD DIAG] MOUNT OK (18MHz)", 0);
    tb_hal_newline(0);
#endif
    return true;
  }
  if (SD.begin(F_CPU / 8, cs)) {
    mounted = true;
#if ENABLE_SD_DIAG_LOG == 1
    tb_hal_puts("[SD DIAG] MOUNT OK (9MHz fallback)", 0);
    tb_hal_newline(0);
#endif
    return true;
  }
  if (SD.begin(F_CPU / 16, cs)) {
    mounted = true;
#if ENABLE_SD_DIAG_LOG == 1
    tb_hal_puts("[SD DIAG] MOUNT OK (4.5MHz fallback)", 0);
    tb_hal_newline(0);
#endif
    return true;
  }
#if ENABLE_SD_DIAG_LOG == 1
  sdDiagReportFailure(cs);
#endif
  return false;
}

// エラー時や再初期化時にマウント状態を明示破棄
void sdfiles::forceUnmount() {
  if (tfile) {
    tfile.close();
  }
  if (mounted) {
    SD.end();
    mounted = false;
  }
}

// バイナリファイルのロード
uint8_t sdfiles::load(char* fname, uint8_t* ptr, uint16_t sz) {
  if (!isValidPath(fname) || !ptr) return SD_ERR_OPEN_FILE;
  File myFile;
  uint8_t rc;
  uint8_t head[2];

  if (!ensureMounted())
    return SD_ERR_INIT;
  if (SD.exists(fname)) {
    myFile = SD.open(fname, FILE_READ);
    if (myFile) {
      if (myFile.read(head, 2) == 2 && myFile.read(ptr, sz) == (int)sz) {
        rc = 0;
      } else {
        rc = SD_ERR_READ_FILE;
      }
      myFile.close();
    } else {
      rc = SD_ERR_OPEN_FILE;
    }
  } else {
    rc = SD_ERR_OPEN_FILE;
  }
  if (rc == SD_ERR_READ_FILE) forceUnmount();
  return rc;
}

// バイナリファイルのセーブ
uint8_t sdfiles::save(char* fname, uint8_t* ptr, uint16_t sz) {
  if (!isValidPath(fname) || !ptr) return SD_ERR_OPEN_FILE;
  File myFile;
  const uint8_t head[2] = { 0, 0 };
  uint8_t rc = SD_ERR_OPEN_FILE;

  if (!ensureMounted())
    return SD_ERR_INIT;

  if (SD.exists(fname))
    SD.remove(fname);

  if (checkDir(fname)) {
    myFile = SD.open(fname, FILE_WRITE);
    if (myFile) {
      if (myFile.write(head, 2) == 2 && myFile.write(ptr, sz) == sz) {
        rc = 0;
      } else {
        rc = SD_ERR_WRITE_FILE;
      }
      myFile.close();
    } else {
      rc = SD_ERR_OPEN_FILE;
    }
  }
  if (rc == SD_ERR_WRITE_FILE) forceUnmount();
  return rc;
}

// テキストファイルの出力
int8_t sdfiles::textOut(char* fname, int16_t sline, int16_t ln) {
  if (!isValidPath(fname) || sline < 0 || ln <= 0) return -SD_ERR_OPEN_FILE;
  char str[SD_TEXT_LEN];
  int32_t cnt = 0;
  int32_t end_line = (int32_t)sline + (int32_t)ln;
  int8_t rc = 0;

  uint8_t open_rc = tmpOpen(fname, 0);
  if (open_rc) {
    return (int8_t)(-(int8_t)open_rc);
  }

  if (tfile.isDirectory()) {
    tmpClose();
    return -SD_ERR_NOT_FILE;
  }

  while (1) {
    int16_t rlen = readLine(str, sizeof(str));
    if (rlen < 0) {
      rc = 0; // EOF
      break;
    }
    if (cnt >= sline) {
      tb_hal_puts("'", 0);
      tb_hal_puts(str, 0);
      tb_hal_newline(0);
    }
    cnt++;
    if (cnt >= end_line) {
      rc = 1; // 継続可能
      break;
    }
  }
  tmpClose();
  return rc;
}

// ファイルリスト出力
uint8_t sdfiles::flist(char* _dir, char* wildcard, uint8_t clmnum) {
  if (!isValidPath(_dir, true)) return SD_ERR_OPEN_FILE;
  uint16_t cnt = 0;
  uint8_t rc = 0;
  if (clmnum == 0) clmnum = 1;

  if (!ensureMounted())
    return SD_ERR_INIT;

  const char* openPath = (_dir[0] == '\0') ? "/" : _dir;
  if (SD.exists(openPath) || strcmp(openPath, "/") == 0) {
    File dir = SD.open(openPath);
    if (dir) {
      dir.rewindDirectory();
      while (true) {
        File entry = dir.openNextFile();
        if (!entry) {
          break;
        }
        const char* ename = entry.name();
        size_t len = strlen(ename);
        if (!wildcard || wildcard_match(wildcard, ename) == 0) {
          if (entry.isDirectory()) {
            tb_hal_puts(ename, 0);
            tb_hal_puts("*", 0);
            len++;
          } else {
            tb_hal_puts(ename, 0);
          }
          if (((cnt + 1U) % clmnum) == 0U) {
            tb_hal_newline(0);
          } else {
            for (size_t i = len; i < 14U; i++)
              tb_hal_puts(" ", 0);
          }
          cnt++;
        }
        entry.close();
      }
      dir.close();
    } else {
      rc = SD_ERR_OPEN_FILE;
    }
  } else {
    rc = SD_ERR_OPEN_FILE;
  }
  if (cnt && (cnt % clmnum) != 0U)
    tb_hal_newline(0);
  return rc;
}

// ファイルパスのディレクトリが存在するかチェック
uint8_t sdfiles::checkDir(char* fname) {
  if (!isValidPath(fname, true)) return 0;
  if (fname[0] == '\0') return 1;

  char tmpPath[SD_PATH_LEN];
  size_t len = strlen(fname);
  if (len >= sizeof(tmpPath)) return 0;
  memcpy(tmpPath, fname, len + 1);

  int8_t flgDir = 0;
  for (int16_t i = (int16_t)len - 1; i > 0; i--) {
    if (tmpPath[i] == '/') {
      tmpPath[i] = '\0';
      flgDir = 1;
      break;
    }
  }

  if (flgDir) {
    return SD.exists(tmpPath) ? 1 : 0;
  }
  return 1;
}

// 一時ファイルオープン
uint8_t sdfiles::tmpOpen(char* tfname, uint8_t mode) {
  if (!isValidPath(tfname)) return SD_ERR_OPEN_FILE;
  if (tfile) {
    tfile.close();
  }
  if (!ensureMounted())
    return SD_ERR_INIT;

  if (mode) {
    if (SD.exists(tfname))
      SD.remove(tfname);
    if (checkDir(tfname)) {
      tfile = SD.open(tfname, FILE_WRITE);
    } else {
      return SD_ERR_OPEN_FILE;
    }
  } else {
    if (SD.exists(tfname)) {
      tfile = SD.open(tfname, FILE_READ);
    } else {
      return SD_ERR_OPEN_FILE;
    }
  }
  if (!tfile) {
    forceUnmount();
    return SD_ERR_OPEN_FILE;
  }
  return 0;
}

// 一時ファイルクローズ (マウントは維持して連続アクセスを高速化)
uint8_t sdfiles::tmpClose() {
  if (tfile)
    tfile.close();
  return 0;
}

// 文字列出力
uint8_t sdfiles::puts(char* s) {
  if (!tfile || !s) return 1;
  size_t slen = strlen(s);
  if (slen == 0) return 0;
  return (tfile.write((const uint8_t*)s, slen) == slen) ? 0 : 1;
}

// 1バイト出力
uint8_t sdfiles::putch(char c) {
  if (!tfile) return 1;
  return (tfile.write((uint8_t)c) == 1) ? 0 : 1;
}

// 1バイト読込
int16_t sdfiles::read() {
  if (!tfile) return -1;
  return (int16_t)tfile.read();
}

// ファイル位置のシーク
uint8_t sdfiles::seek(uint32_t pos) {
  if (!tfile) return 0;
  return tfile.seek(pos) ? 1 : 0;
}

// 1行分読込み（ブロック先読みによる高速化＆空行とEOFの厳格分離）
// 戻り値: -1 = EOF / エラー, 0以上 = 読み込んだ文字数（空行なら0）
int16_t sdfiles::readLine(char* str, size_t max_len) {
  if (!tfile || !str || max_len == 0) return -1;

  size_t len = 0;
  size_t limit = max_len - 1U;
  bool any_read = false;
  uint8_t buf[32];

  while (len < limit) {
    uint32_t pos_before = tfile.position();
    size_t want = limit - len;
    if (want > sizeof(buf)) want = sizeof(buf);
    int got = tfile.read(buf, want);
    if (got <= 0) break;
    any_read = true;

    for (int i = 0; i < got; i++) {
      uint8_t ch = buf[i];
      if (ch == 0x0d) continue;
      if (ch == 0x0a) {
        // 改行以降を読みすぎた分だけファイル位置を巻き戻す
        if (i + 1 < got) {
          tfile.seek(pos_before + (uint32_t)(i + 1));
        }
        str[len] = '\0';
        return (int16_t)len;
      }
      str[len++] = (char)ch;
      if (len >= limit) {
        if (i + 1 < got) {
          tfile.seek(pos_before + (uint32_t)(i + 1));
        }
        break;
      }
    }
  }
  str[len] = '\0';
  return any_read ? (int16_t)len : -1;
}

// ファイルがテキストファイルかチェック
int8_t sdfiles::IsText(char* fname) {
  if (!isValidPath(fname)) return -SD_ERR_OPEN_FILE;
  File myFile;
  uint8_t head[2] = { 0, 0 };
  int8_t rc = -SD_ERR_NOT_FILE;

  if (!ensureMounted())
    return -SD_ERR_INIT;

  if (SD.exists(fname)) {
    myFile = SD.open(fname, FILE_READ);
    if (myFile) {
      if (myFile.isDirectory()) {
        rc = -SD_ERR_NOT_FILE;
      } else {
        int n = myFile.read(head, 2);
        if (n <= 0) {
          rc = -SD_ERR_READ_FILE;
        } else if (n == 2 && head[0] == 0 && head[1] == 0) {
          rc = 0; // バイナリ
        } else {
          rc = 1; // テキスト
        }
      }
      myFile.close();
    } else {
      rc = -SD_ERR_OPEN_FILE;
    }
  }
  if (rc == -SD_ERR_READ_FILE) forceUnmount();
  return rc;
}

// ビットマップファイルのロード
uint8_t sdfiles::loadBitmap(char* fname, uint8_t* ptr, int16_t x, int16_t y, int16_t w, int16_t h, uint8_t mode) {
  if (!isValidPath(fname) || !ptr || x < 0 || y < 0 || w <= 0 || h <= 0)
    return SD_ERR_OPEN_FILE;
  uint8_t rc = SD_ERR_OPEN_FILE;

  if (!ensureMounted())
    return SD_ERR_INIT;

  sdbitmap bitmap;
  if (SD.exists(fname)) {
    bitmap.setFilename(fname);
    if (!bitmap.open()) {
      rc = bitmap.getBitmapEx(ptr, (uint16_t)x, (uint16_t)y, (uint16_t)w, (uint16_t)h, mode)
           ? SD_ERR_READ_FILE : 0;
      bitmap.close();
    }
  }
  if (rc == SD_ERR_READ_FILE) forceUnmount();
  return rc;
}

// ビットマップファイルのグラフィックVRAMへのロード
uint8_t sdfiles::loadBitmapToGVRAM(char* fname, uint8_t* ptr, int16_t x, int16_t y,
                                   int16_t bw, int16_t bx, int16_t by, int16_t w, int16_t h,
                                   uint8_t mode, uint8_t vmode) {
  if (!isValidPath(fname) || !ptr || x < 0 || y < 0 || bx < 0 || by < 0 || w <= 0 || h <= 0 || bw < 0)
    return SD_ERR_OPEN_FILE;
  uint8_t rc = SD_ERR_OPEN_FILE;

  if (!ensureMounted())
    return SD_ERR_INIT;

  sdbitmap bitmap;
  bitmap.setFilename(fname);
  if (!bitmap.open()) {
    rc = bitmap.getBitmap(ptr, (uint16_t)x, (uint16_t)y, (uint16_t)bx, (uint16_t)by,
                          (uint16_t)w, (uint16_t)h, mode, (uint16_t)bw, vmode)
         ? SD_ERR_READ_FILE : 0;
    bitmap.close();
  }
  if (rc == SD_ERR_READ_FILE) forceUnmount();
  return rc;
}

// ディレクトリの作成
uint8_t sdfiles::mkdir(char* fname) {
  if (!isValidPath(fname)) return SD_ERR_OPEN_FILE;
  uint8_t rc = SD_ERR_OPEN_FILE;

  if (!ensureMounted())
    return SD_ERR_INIT;

  if (!SD.exists(fname) && SD.mkdir(fname)) {
    rc = 0;
  }
  return rc;
}

// ディレクトリの削除
uint8_t sdfiles::rmdir(char* fname) {
  if (!isValidPath(fname)) return SD_ERR_OPEN_FILE;
  uint8_t rc = SD_ERR_OPEN_FILE;

  if (!ensureMounted())
    return SD_ERR_INIT;

  if (SD.rmdir(fname)) {
    rc = 0;
  }
  return rc;
}

// ファイルの削除
uint8_t sdfiles::remove(char* fname) {
  if (!isValidPath(fname)) return SD_ERR_OPEN_FILE;
  uint8_t rc = SD_ERR_OPEN_FILE;

  if (!ensureMounted())
    return SD_ERR_INIT;

  if (SD.remove(fname)) {
    rc = 0;
  }
  return rc;
}

#endif // !defined(USE_SD_CARD) || (USE_SD_CARD == 1)
