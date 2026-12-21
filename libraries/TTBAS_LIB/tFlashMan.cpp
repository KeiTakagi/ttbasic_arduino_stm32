//
// 豊四季Tiny BASIC for Arduino STM32 フラッシュメモリ統合管理クラス
// STM32duino (Arduino_Core_STM32) 対応版
// 修正日 2026/12/20:
//   - STM32duino標準 <EEPROM.h> 依存を完全撤去し、eeprom_buffer[1024] の常駐SRAM 1KBを解放
//   - TFlash 2ページ交互追記型ウェアレベリング仮想EEPROM(電源断耐性・RAM 0B)へ刷新
//   - saveProgram() を実使用サイズ(必要ページ数のみ)の消去・書込みに対応させて高速化
//   - TFlash ファームウェア保護下限アドレスとの重複スロットへの消去・書込みを安全拒否
//

#include <tFlashMan.h>
#include <ttbasic_error.h>
#include <string.h>

#define FLASH_START_ADDRESS    ((uint32_t)(0x08000000UL)) // STM32 共通フラッシュメモリ先頭アドレス
#define FLASH_EEPROM_USE       2U                         // 仮想EEPROM利用ページ数 (A/B交互バンク)

// 仮想EEPROMページヘッダ (先頭4バイト)
// STM32 Flashは 1->0 のみの追記が可能なため、仮マジック(0xE55F) -> 確定マジック(0xE550) へ遷移させる
#define EEP_MAGIC_STAGING      0xE55FU
#define EEP_MAGIC_VALID        0xE550U
#define EEP_HEADER_BYTES       4U
#define EEP_ENTRY_BYTES        4U
#define EEP_EMPTY_WORD         0xFFFFU
#define EEP_MAX_UNIQUE_KEYS    240U  // コンパクション後にも余裕を残すユニークキー上限
#define EEP_USER_KEY_MAX       233U  // ユーザーキー 0..233 (システム設定 65530..65535 と合わせ計240個)

// 仮想EEPROMキーの妥当性検証 (システム設定 65530..65535 または ユーザー領域 0..233)
static inline bool isValidEepKey(uint16_t address) {
  return (address >= 65530U) || (address <= EEP_USER_KEY_MAX);
}

// 仮想EEPROM 2ページのベースアドレス算出
static inline uint32_t eepPageAddr(uint16_t totalPageNum, uint16_t pageSize, uint8_t bank) {
  uint32_t basePage = (uint32_t)(totalPageNum - FLASH_EEPROM_USE + bank);
  return FLASH_START_ADDRESS + basePage * (uint32_t)pageSize;
}

static inline uint16_t readHalfWord(uint32_t addr) {
  return *((volatile const uint16_t*)(uintptr_t)addr);
}

static inline uint16_t pageCapacityEntries(uint16_t pageSize) {
  if (pageSize <= EEP_HEADER_BYTES) return 0U;
  return (uint16_t)((pageSize - EEP_HEADER_BYTES) / EEP_ENTRY_BYTES);
}

// 有効なアクティブバンクを判定 (戻り値: 0 or 1, 未初期化時は -1)
static int8_t findActiveEepBank(uint16_t totalPageNum, uint16_t pageSize, uint16_t* outSeq = NULL) {
  if (totalPageNum < FLASH_EEPROM_USE) return -1;
  uint32_t p0 = eepPageAddr(totalPageNum, pageSize, 0);
  uint32_t p1 = eepPageAddr(totalPageNum, pageSize, 1);
  bool v0 = (readHalfWord(p0) == EEP_MAGIC_VALID);
  bool v1 = (readHalfWord(p1) == EEP_MAGIC_VALID);

  if (v0 && !v1) {
    if (outSeq) *outSeq = readHalfWord(p0 + 2U);
    return 0;
  }
  if (!v0 && v1) {
    if (outSeq) *outSeq = readHalfWord(p1 + 2U);
    return 1;
  }
  if (v0 && v1) {
    uint16_t s0 = readHalfWord(p0 + 2U);
    uint16_t s1 = readHalfWord(p1 + 2U);
    // モジュロ比較でシーケンスラップアラウンドにも対応
    if ((int16_t)(s1 - s0) >= 0) {
      if (outSeq) *outSeq = s1;
      return 1;
    }
    if (outSeq) *outSeq = s0;
    return 0;
  }
  return -1;
}

// 指定バンクへ1エントリ(4B)を書き込む共通ヘルパ (インライン展開によるFlash膨張を防止)
static __attribute__((noinline)) TFLASH_Status writeEepEntry(uint32_t entryAddr, uint16_t key, uint16_t val) {
  TFLASH_Status st = TFlash.write((uint16_t*)(uintptr_t)entryAddr, key);
  if (st == TFLASH_COMPLETE) {
    st = TFlash.write((uint16_t*)(uintptr_t)(entryAddr + 2U), val);
  }
  return st;
}

// 指定バンク内で最初に空いているエントリスロット番号を返す (満杯時は cap)
static __attribute__((noinline)) uint16_t findFreeEepSlot(uint32_t pageAddr, uint16_t cap) {
  uint32_t base = pageAddr + EEP_HEADER_BYTES;
  for (uint16_t i = 0; i < cap; i++) {
    uint32_t ea = base + (uint32_t)i * EEP_ENTRY_BYTES;
    if (readHalfWord(ea) == EEP_EMPTY_WORD && readHalfWord(ea + 2U) == EEP_EMPTY_WORD) {
      return i;
    }
  }
  return cap;
}

// 指定バンクの [0, count) に指定キーが既に含まれているか確認
static bool pageContainsKey(uint32_t pageAddr, uint16_t count, uint16_t key) {
  uint32_t base = pageAddr + EEP_HEADER_BYTES;
  for (uint16_t i = 0; i < count; i++) {
    if (readHalfWord(base + (uint32_t)i * EEP_ENTRY_BYTES) == key) {
      return true;
    }
  }
  return false;
}

// 指定バンクから指定キーの最新値を末尾→先頭方向に検索 (見つからなければ false)
static __attribute__((noinline)) bool findLatestKey(uint32_t pageAddr, uint16_t cap, uint16_t key, uint16_t* outVal) {
  uint32_t base = pageAddr + EEP_HEADER_BYTES;
  for (int32_t i = (int32_t)cap - 1; i >= 0; i--) {
    uint32_t ea = base + (uint32_t)i * EEP_ENTRY_BYTES;
    uint16_t k = readHalfWord(ea);
    if (k == key) {
      if (outVal) *outVal = readHalfWord(ea + 2U);
      return true;
    }
  }
  return false;
}

// 指定バンクのユニークキー数をカウント (既存キーは除く)
static uint16_t countUniqueKeys(uint32_t pageAddr, uint16_t usedCount, uint16_t excludeKey) {
  uint32_t base = pageAddr + EEP_HEADER_BYTES;
  uint16_t uniq = 0;
  for (int32_t i = (int32_t)usedCount - 1; i >= 0; i--) {
    uint32_t ea = base + (uint32_t)i * EEP_ENTRY_BYTES;
    uint16_t k = readHalfWord(ea);
    if (k == EEP_EMPTY_WORD || k == excludeKey) continue;
    // より後ろ (新しい位置) に同じキーがある場合はスキップ
    bool dupNewer = false;
    for (int32_t j = i + 1; j < (int32_t)usedCount; j++) {
      if (readHalfWord(base + (uint32_t)j * EEP_ENTRY_BYTES) == k) {
        dupNewer = true;
        break;
      }
    }
    if (!dupNewer) uniq++;
  }
  return uniq;
}

// 初期設定
void tFlashMan::init(uint16_t totalPageNum, uint16_t pageSize, uint16_t maxPrgNum, uint16_t prgPageNum) {
  _totalPageNum = totalPageNum;
  _pageSize     = pageSize;
  _maxPrgNum    = maxPrgNum;
  _prgPageNum   = prgPageNum;
  uint32_t used = (uint32_t)_prgPageNum * (uint32_t)_maxPrgNum + FLASH_EEPROM_USE;
  if (used >= (uint32_t)_totalPageNum) {
    _maxPrgNum = 0;
    _topPrgPageNo = _totalPageNum;
  } else {
    _topPrgPageNo = (uint16_t)(_totalPageNum - used);
  }
}

// 実行時の実搭載Flash容量に合わせて総ページ数を安全更新 (64KB/128KB両対応)
void tFlashMan::syncHardwareLimits() {
  uint16_t hwPages = TFlash.getTotalPages(_pageSize);
  if (hwPages >= (FLASH_EEPROM_USE + _prgPageNum) && hwPages != _totalPageNum) {
    init(hwPages, _pageSize, _maxPrgNum, _prgPageNum);
  }
}

// 指定スロットがファームウェア保護領域と重複せず書込み可能か判定
bool tFlashMan::isSlotWritable(uint8_t prgNo) const {
  if (prgNo >= _maxPrgNum) return false;
  uint32_t slotStart = FLASH_START_ADDRESS +
      (uint32_t)(_topPrgPageNo + (uint32_t)prgNo * _prgPageNum) * (uint32_t)_pageSize;
  uint32_t slotEnd = slotStart + (uint32_t)_prgPageNum * (uint32_t)_pageSize;
  return (slotStart >= TFlash.getMinAddress()) && (slotEnd <= TFlash.getEndAddress());
}

// 指定プログラムの消去（旧タイポ互換ラッパ）
uint8_t tFlashMan::eraceProgram(uint8_t prgNo) {
  return eraseProgram(prgNo);
}

// 仮想EEPROMから指定アドレスのデータ読み込み
uint8_t tFlashMan::EEPRead(uint16_t address, uint16_t* pData) {
  if (!pData) return ERR_SYS;
  if (!isValidEepKey(address)) {
    *pData = 0;
    return ERR_EEPROM_OUT_SIZE;
  }
  int8_t bank = findActiveEepBank(_totalPageNum, _pageSize);
  if (bank < 0) {
    *pData = 0xFFFFU;
    return ERR_OK;
  }
  uint32_t pageAddr = eepPageAddr(_totalPageNum, _pageSize, (uint8_t)bank);
  uint16_t cap = pageCapacityEntries(_pageSize);
  uint16_t val = 0xFFFFU;
  findLatestKey(pageAddr, cap, address, &val);
  *pData = val;
  return ERR_OK;
}

// 仮想EEPROMの指定アドレスへのデータ書込み (追記型ログ・RAM 0B)
uint16_t tFlashMan::EEPWrite(uint16_t address, uint16_t data) {
  if (!isValidEepKey(address)) {
    return ERR_EEPROM_OUT_SIZE;
  }
  uint16_t cap = pageCapacityEntries(_pageSize);
  if (cap < 2U) return ERR_SYS;

  uint16_t curSeq = 0;
  int8_t bank = findActiveEepBank(_totalPageNum, _pageSize, &curSeq);

  // 未初期化時はバンク0を初期フォーマット
  if (bank < 0) {
    uint32_t p0 = eepPageAddr(_totalPageNum, _pageSize, 0);
    TFlash.unlock();
    TFLASH_Status st = TFlash.erasePage(p0);
    if (st == TFLASH_COMPLETE) st = TFlash.write((uint16_t*)(uintptr_t)(p0 + 2U), 1U);
    if (st == TFLASH_COMPLETE) st = TFlash.write((uint16_t*)(uintptr_t)p0, EEP_MAGIC_VALID);
    if (st == TFLASH_COMPLETE) {
      st = writeEepEntry(p0 + EEP_HEADER_BYTES, address, data);
    }
    TFlash.lock();
    return (st == TFLASH_COMPLETE) ? ERR_OK : ERR_SYS;
  }

  uint32_t curAddr = eepPageAddr(_totalPageNum, _pageSize, (uint8_t)bank);

  // 同一値ならFlash書込みをスキップして寿命保護
  uint16_t curVal = 0xFFFFU;
  if (findLatestKey(curAddr, cap, address, &curVal) && curVal == data) {
    return ERR_OK;
  }

  // 空きスロットがあれば消去なし・4バイト追記のみで即完了
  uint16_t slot = findFreeEepSlot(curAddr, cap);
  if (slot < cap) {
    uint32_t ea = curAddr + EEP_HEADER_BYTES + (uint32_t)slot * EEP_ENTRY_BYTES;
    TFlash.unlock();
    TFLASH_Status st = writeEepEntry(ea, address, data);
    TFlash.lock();
    return (st == TFLASH_COMPLETE) ? ERR_OK : ERR_SYS;
  }

  // 満杯時: 他方バンクへ有効エントリの最新版のみコンパクション (RAM 0B)
  if (countUniqueKeys(curAddr, cap, address) >= EEP_MAX_UNIQUE_KEYS) {
    return ERR_EEPROM_OUT_SIZE;
  }

  uint8_t nextBank = (uint8_t)(bank ^ 1);
  uint32_t nextAddr = eepPageAddr(_totalPageNum, _pageSize, nextBank);
  uint16_t nextSeq = (uint16_t)(curSeq + 1U);
  if (nextSeq == 0U) nextSeq = 1U;

  TFlash.unlock();
  TFLASH_Status st = TFlash.erasePage(nextAddr);
  if (st == TFLASH_COMPLETE) st = TFlash.write((uint16_t*)(uintptr_t)(nextAddr + 2U), nextSeq);
  if (st == TFLASH_COMPLETE) st = TFlash.write((uint16_t*)(uintptr_t)nextAddr, EEP_MAGIC_STAGING);

  uint16_t dstIdx = 0;
  uint32_t srcBase = curAddr + EEP_HEADER_BYTES;
  uint32_t dstBase = nextAddr + EEP_HEADER_BYTES;

  // 旧ページ末尾から走査して各キーの最新値だけを新ページへコピー
  for (int32_t i = (int32_t)cap - 1; i >= 0 && st == TFLASH_COMPLETE; i--) {
    uint32_t sea = srcBase + (uint32_t)i * EEP_ENTRY_BYTES;
    uint16_t k = readHalfWord(sea);
    if (k == EEP_EMPTY_WORD || k == address) continue;
    if (pageContainsKey(nextAddr, dstIdx, k)) continue;
    if (dstIdx >= (uint16_t)(cap - 1U)) {
      st = TFLASH_ERROR_PG;
      break;
    }
    uint16_t v = readHalfWord(sea + 2U);
    st = writeEepEntry(dstBase + (uint32_t)dstIdx * EEP_ENTRY_BYTES, k, v);
    dstIdx++;
  }

  // 新しいエントリを追記
  if (st == TFLASH_COMPLETE && dstIdx < cap) {
    st = writeEepEntry(dstBase + (uint32_t)dstIdx * EEP_ENTRY_BYTES, address, data);
  }

  // 仮マジック -> 有効マジックへ遷移 (1->0ビット反転のみなので再消去不要)
  if (st == TFLASH_COMPLETE) {
    st = TFlash.write((uint16_t*)(uintptr_t)nextAddr, EEP_MAGIC_VALID);
  }
  // 新バンク確定後のみ旧バンクを消去
  if (st == TFLASH_COMPLETE) {
    (void)TFlash.erasePage(curAddr);
  }
  TFlash.lock();
  return (st == TFLASH_COMPLETE) ? ERR_OK : ERR_SYS;
}

// 仮想EEPROMにシステム環境設定を保存 (差分項目のみ追記・通常ページ消去0回)
uint8_t tFlashMan::saveConfig(SystemConfig& config) {
  if (EEPWrite(CONFIG_NTSC,      (uint16_t)config.NTSC)      != ERR_OK) return ERR_SYS;
  if (EEPWrite(CONFIG_NTSC_HPOS, (uint16_t)config.NTSC_HPOS) != ERR_OK) return ERR_SYS;
  if (EEPWrite(CONFIG_NTSC_VPOS, (uint16_t)config.NTSC_VPOS) != ERR_OK) return ERR_SYS;
  if (EEPWrite(CONFIG_KBD,       (uint16_t)config.KEYBOARD)  != ERR_OK) return ERR_SYS;
  if (EEPWrite(CONFIG_PRG,       (uint16_t)config.STARTPRG)  != ERR_OK) return ERR_SYS;
  if (EEPWrite(65535U,           0xA55AU)                    != ERR_OK) return ERR_SYS;
  return ERR_OK;
}

// 仮想EEPROMからシステム環境設定をロード
uint8_t tFlashMan::loadConfig(SystemConfig& config) {
  uint16_t magic = 0;
  EEPRead(65535U, &magic);
  if (magic != 0xA55AU) {
    config.NTSC      = 0;
    config.NTSC_HPOS = 0;
    config.NTSC_VPOS = 0;
    config.KEYBOARD  = 0;
    config.STARTPRG  = -1;
    return 1; // 未初期化
  }

  uint16_t data = 0;
  if (EEPRead(CONFIG_NTSC, &data) == ERR_OK)      config.NTSC      = (int16_t)data;
  if (EEPRead(CONFIG_NTSC_HPOS, &data) == ERR_OK) config.NTSC_HPOS = (int16_t)data;
  if (EEPRead(CONFIG_NTSC_VPOS, &data) == ERR_OK) config.NTSC_VPOS = (int16_t)data;
  if (EEPRead(CONFIG_KBD, &data) == ERR_OK)       config.KEYBOARD  = (int16_t)data;
  if (EEPRead(CONFIG_PRG, &data) == ERR_OK)       config.STARTPRG  = (int16_t)data;
  return ERR_OK;
}

// 仮想EEPROMのフォーマット
uint8_t tFlashMan::EEPFormat() {
  uint32_t p0 = eepPageAddr(_totalPageNum, _pageSize, 0);
  uint32_t p1 = eepPageAddr(_totalPageNum, _pageSize, 1);
  TFlash.unlock();
  TFLASH_Status st = TFlash.erasePage(p0);
  if (st == TFLASH_COMPLETE) st = TFlash.erasePage(p1);
  if (st == TFLASH_COMPLETE) st = TFlash.write((uint16_t*)(uintptr_t)(p0 + 2U), 1U);
  if (st == TFLASH_COMPLETE) st = TFlash.write((uint16_t*)(uintptr_t)p0, EEP_MAGIC_VALID);
  TFlash.lock();
  return (st == TFLASH_COMPLETE) ? ERR_OK : ERR_SYS;
}

// 指定プログラム 格納先頭アドレスの取得 (範囲外アクセス防止ガード付き)
uint8_t* tFlashMan::getPrgAddress(uint8_t prgNo) {
  if (prgNo >= _maxPrgNum) return NULL;
  return (uint8_t*)(FLASH_START_ADDRESS + (uint32_t)(_topPrgPageNo + (uint32_t)prgNo * _prgPageNum) * (uint32_t)_pageSize);
}

// 指定プログラムの消去 (ファームウェア保護領域との重複スロットを安全拒否)
uint8_t tFlashMan::eraseProgram(uint8_t prgNo) {
  if (!isSlotWritable(prgNo)) return 1;
  uint8_t* pAdr = getPrgAddress(prgNo);
  if (!pAdr) return 1;

  TFLASH_Status status = TFLASH_COMPLETE;
  TFlash.unlock();
  uint32_t flash_adr = (uint32_t)(uintptr_t)pAdr;

  for (uint8_t i = 0; i < _prgPageNum; i++) {
    status = TFlash.erasePage(flash_adr + (uint32_t)_pageSize * i);
    if (status != TFLASH_COMPLETE) {
      break;
    }
  }
  TFlash.lock();
  return (status == TFLASH_COMPLETE) ? 0 : 1;
}

// 指定プログラムの保存 (実使用サイズ指定時は必要ページのみ消去・書込みして高速化＆寿命延長)
uint8_t tFlashMan::saveProgram(uint8_t prgNo, uint8_t* prgData, uint16_t dataLen) {
  if (!prgData || !isSlotWritable(prgNo)) return 1;
  uint8_t* pAdr = getPrgAddress(prgNo);
  if (!pAdr) return 1;

  uint32_t maxBytes = (uint32_t)_pageSize * _prgPageNum;
  uint32_t writeLen = (dataLen > 0U && (uint32_t)dataLen <= maxBytes) ? (uint32_t)dataLen : maxBytes;
  uint8_t needPages = (uint8_t)((writeLen + (uint32_t)_pageSize - 1U) / (uint32_t)_pageSize);
  if (needPages == 0U) needPages = 1U;
  if (needPages > _prgPageNum) needPages = (uint8_t)_prgPageNum;

  uint32_t flash_adr = (uint32_t)(uintptr_t)pAdr;
  TFLASH_Status status = TFLASH_COMPLETE;
  TFlash.unlock();
  // 使用ページのみ消去 (旧データ先頭が残らないよう保存済み後半ページが存在する場合は消去)
  uint8_t erasePages = needPages;
  for (uint8_t i = needPages; i < _prgPageNum; i++) {
    if (readHalfWord(flash_adr + (uint32_t)_pageSize * i) != 0xFFFFU) {
      erasePages = (uint8_t)_prgPageNum;
      break;
    }
  }
  for (uint8_t i = 0; i < erasePages; i++) {
    status = TFlash.erasePage(flash_adr + (uint32_t)_pageSize * i);
    if (status != TFLASH_COMPLETE) {
      TFlash.lock();
      return 1;
    }
  }

  uint32_t remain = writeLen;
  uint8_t* src = prgData;
  for (uint8_t i = 0; i < needPages && remain > 0U; i++) {
    uint16_t chunk = (remain > (uint32_t)_pageSize) ? _pageSize : (uint16_t)remain;
    status = TFlash.write((uint16_t*)(uintptr_t)(flash_adr + (uint32_t)_pageSize * i), src, chunk);
    if (status != TFLASH_COMPLETE) {
      break;
    }
    src += chunk;
    remain -= chunk;
  }
  TFlash.lock();
  return (status == TFLASH_COMPLETE) ? 0 : 1;
}

// 指定プログラムの有無のチェック
uint8_t tFlashMan::isExistPrg(uint8_t prgNo) {
  if (prgNo >= _maxPrgNum) return false;
  uint8_t* flash_adr = getPrgAddress(prgNo);
  if (!flash_adr) return false;
  return (*flash_adr == 0xff && *(flash_adr + 1) == 0xff) ? false : true;
}

// 指定プログラムのロード (P-CODE終端までのみコピーして高速化・未使用領域は0クリア)
uint8_t tFlashMan::loadProgram(uint8_t prgNo, uint8_t* prgData) {
  if (prgNo >= _maxPrgNum || !prgData) return ERR_NOPRG;
  uint8_t* flash_adr = getPrgAddress(prgNo);
  if (!flash_adr || !isExistPrg(prgNo)) {
    return ERR_NOPRG;
  }
  size_t total = (size_t)_pageSize * _prgPageNum;
  size_t copyLen = 0;
  while (copyLen < total) {
    uint8_t recLen = flash_adr[copyLen];
    if (recLen == 0U || recLen == 0xFFU || recLen < 4U || (total - copyLen) < recLen) {
      break;
    }
    copyLen += recLen;
  }
  if (copyLen > 0U) {
    memcpy(prgData, flash_adr, copyLen);
  }
  if (copyLen < total) {
    memset(prgData + copyLen, 0, total - copyLen);
  }
  return 0;
}

// ワードデータ書き込み（保存スロット領域かつファームウェア保護領域外かつ2バイト境界のみ許可）
void tFlashMan::write(uint32_t flash_adr, uint16_t c) {
  if (_maxPrgNum == 0 || (flash_adr & 1UL) != 0UL) return;
  uint32_t area_start = FLASH_START_ADDRESS + (uint32_t)_topPrgPageNo * (uint32_t)_pageSize;
  uint32_t area_size  = (uint32_t)_maxPrgNum * (uint32_t)_prgPageNum * (uint32_t)_pageSize;
  if (flash_adr < area_start || flash_adr < TFlash.getMinAddress() ||
      (flash_adr - area_start) + 2UL > area_size) {
    return;
  }
  TFlash.unlock();
  TFlash.write((uint16_t*)(uintptr_t)flash_adr, c);
  TFlash.lock();
}
