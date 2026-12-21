//
// キーボード入力のTTYコード変換 (Xbox Chatpad / PS/2 キーボード切替対応)
// 修正日 2026/12/19:
//   - ttconfig.h の KEYBOARD_DEVICE により Xbox Chatpad (1: デフォルト) と
//     PS/2 キーボード (0: PB4/PB5, 日本語/US配列・ローマ字カナ入力対応) を切替可能に統合
//   - 不要な tTVscreen.h 依存を撤去（非NTSCビルドへの巻き込み・マクロ衝突解消）
//   - STM32duino 3.1.0 の Serial2 未定義環境 (ENABLE_HWSERIAL2未指定) に自動対応
//   - XboxChatpad 特殊キーコードと mcurses/TTBASIC キーコードの不一致を補正
//

#if defined(__has_include)
  #if __has_include("ttconfig.h")
    #include "ttconfig.h"
  #elif __has_include("../../ttbasic/ttconfig.h")
    #include "../../ttbasic/ttconfig.h"
  #endif
#endif

#ifndef KEYBOARD_DEVICE
  #define KEYBOARD_DEVICE 1  // デフォルト: Xbox Chatpad (0: PS/2, 1: Xbox Chatpad)
#endif

#if !defined(DISPLAY_DEVICE) || (DISPLAY_DEVICE != 0)

#if (KEYBOARD_DEVICE == 0) || (KEYBOARD_DEVICE == 1)
#include <string.h>
template <size_t N>
class KeyRingBuffer {
private:
  uint8_t _buf[N];
  volatile uint8_t _head = 0;
  volatile uint8_t _tail = 0;
public:
  bool isEmpty() const { return _head == _tail; }
  void put(uint8_t c) {
    uint8_t next = (_head + 1) % N;
    if (next != _tail) {
      _buf[_head] = c;
      _head = next;
    }
  }
  uint8_t get() {
    uint8_t c = _buf[_tail];
    _tail = (_tail + 1) % N;
    return c;
  }
  void clear() { _head = _tail = 0; }
};

uint8_t   flgKana = false;    // カナ入力モード
KeyRingBuffer<16> kbuf;       // キーバッファ


//子音状態遷移コード
enum :uint8_t {
  _romaji_top = 0,
  _romaji_b, _romaji_c, _romaji_d, _romaji_f, _romaji_g,  _romaji_h, _romaji_j, _romaji_k, _romaji_l, _romaji_m,
  _romaji_n, _romaji_p, _romaji_q, _romaji_r, _romaji_s,  _romaji_t, _romaji_v, _romaji_w, _romaji_x, _romaji_y,
  _romaji_z, _romaji_by,_romaji_ch,_romaji_cy,_romaji_dh, _romaji_dw,_romaji_dy,_romaji_fw,_romaji_fy,_romaji_gw,
  _romaji_gy,_romaji_hy,_romaji_jy,_romaji_kw,_romaji_ky, _romaji_lt,_romaji_ly,_romaji_my,_romaji_ny,_romaji_py,
  _romaji_qw,_romaji_qy,_romaji_ry,_romaji_sh,_romaji_sw,_romaji_sy, _romaji_th,_romaji_ts,_romaji_tw,_romaji_ty,
  _romaji_vy,_romaji_wh,_romaji_xt,_romaji_xy,_romaji_zy,  
};

// カタカタ文字列変換テーブル
// カタカナ文字列圧縮テーブル (長さ別パック: 旧1120B -> 675B / 445B削減)
// ID 0: 空, 1..54: 1バイト, 55..154: 2バイト, 155..201: 3バイト
static constexpr uint8_t kRkLen1Count = 54U;
static constexpr uint8_t kRkLen2Count = 100U;
static constexpr uint16_t kRkBase2 = 54U;
static constexpr uint16_t kRkBase3 = 254U;

static const uint8_t RomaKamaPool[395] = {
  0xB1, 0xB4, 0xB2, 0xB5, 0xB3, 0xB6, 0xBE, 0xBC, 0xBA, 0xB8, 0xCC, 0xCA, 0xCD, 0xCB, 0xCE, 0xB9,
  0xB7, 0xA7, 0xAA, 0xA8, 0xAB, 0xA9, 0xCF, 0xD2, 0xD0, 0xD3, 0xD1, 0xC5, 0xC8, 0xC6, 0xC9, 0xC7,
  0xD7, 0xDA, 0xD8, 0xDB, 0xD9, 0xBB, 0xBF, 0xBD, 0xC0, 0xC3, 0xC1, 0xC4, 0xC2, 0xDC, 0xA6, 0xD4,
  0xD6, 0xD5, 0xAF, 0xAC, 0xAE, 0xAD, 0xCA, 0xDE, 0xCD, 0xDE, 0xCB, 0xDE, 0xCE, 0xDE, 0xCC, 0xDE,
  0xC0, 0xDE, 0xC3, 0xDE, 0xC1, 0xDE, 0xC4, 0xDE, 0xC2, 0xDE, 0xCC, 0xA7, 0xCC, 0xAA, 0xCC, 0xA8,
  0xCC, 0xAB, 0xB6, 0xDE, 0xB9, 0xDE, 0xB7, 0xDE, 0xBA, 0xDE, 0xB8, 0xDE, 0xBC, 0xDE, 0xCA, 0xDF,
  0xCD, 0xDF, 0xCB, 0xDF, 0xCE, 0xDF, 0xCC, 0xDF, 0xB8, 0xA7, 0xB8, 0xAA, 0xB8, 0xA8, 0xB8, 0xAB,
  0xB3, 0xDE, 0xB3, 0xAA, 0xB3, 0xA8, 0xBB, 0xDE, 0xBE, 0xDE, 0xBF, 0xDE, 0xBD, 0xDE, 0xC1, 0xAC,
  0xC1, 0xAA, 0xC1, 0xAE, 0xC1, 0xAD, 0xC1, 0xA8, 0xCC, 0xA9, 0xCC, 0xAC, 0xCC, 0xAE, 0xCC, 0xAD,
  0xCB, 0xAC, 0xCB, 0xAA, 0xCB, 0xA8, 0xCB, 0xAE, 0xCB, 0xAD, 0xB7, 0xAC, 0xB7, 0xAA, 0xB7, 0xA8,
  0xB7, 0xAE, 0xB7, 0xAD, 0xD0, 0xAC, 0xD0, 0xAA, 0xD0, 0xA8, 0xD0, 0xAE, 0xD0, 0xAD, 0xC6, 0xAC,
  0xC6, 0xAA, 0xC6, 0xA8, 0xC6, 0xAE, 0xC6, 0xAD, 0xB8, 0xA9, 0xB8, 0xAC, 0xB8, 0xAE, 0xB8, 0xAD,
  0xD8, 0xAC, 0xD8, 0xAA, 0xD8, 0xA8, 0xD8, 0xAE, 0xD8, 0xAD, 0xBC, 0xAC, 0xBC, 0xAA, 0xBC, 0xAE,
  0xBC, 0xAD, 0xBD, 0xA7, 0xBD, 0xAA, 0xBD, 0xA8, 0xBD, 0xAB, 0xBD, 0xA9, 0xBC, 0xA8, 0xC3, 0xAC,
  0xC3, 0xAA, 0xC3, 0xA8, 0xC3, 0xAE, 0xC3, 0xAD, 0xC2, 0xA7, 0xC2, 0xAA, 0xC2, 0xA8, 0xC2, 0xAB,
  0xC4, 0xA7, 0xC4, 0xAA, 0xC4, 0xA8, 0xC4, 0xAB, 0xC4, 0xA9, 0xB3, 0xA7, 0xB3, 0xAB, 0xBC, 0xDE,
  0xAC, 0xBC, 0xDE, 0xAA, 0xBC, 0xDE, 0xAE, 0xBC, 0xDE, 0xAD, 0xB3, 0xDE, 0xA7, 0xB3, 0xDE, 0xAA,
  0xB3, 0xDE, 0xA8, 0xB3, 0xDE, 0xAB, 0xCB, 0xDE, 0xAC, 0xCB, 0xDE, 0xAA, 0xCB, 0xDE, 0xA8, 0xCB,
  0xDE, 0xAE, 0xCB, 0xDE, 0xAD, 0xC3, 0xDE, 0xAC, 0xC3, 0xDE, 0xAA, 0xC3, 0xDE, 0xA8, 0xC3, 0xDE,
  0xAE, 0xC3, 0xDE, 0xAD, 0xC4, 0xDE, 0xA7, 0xC4, 0xDE, 0xAA, 0xC4, 0xDE, 0xA8, 0xC4, 0xDE, 0xAB,
  0xC4, 0xDE, 0xA9, 0xC1, 0xDE, 0xAC, 0xC1, 0xDE, 0xAA, 0xC1, 0xDE, 0xA8, 0xC1, 0xDE, 0xAE, 0xC1,
  0xDE, 0xAD, 0xB8, 0xDE, 0xA7, 0xB8, 0xDE, 0xAA, 0xB8, 0xDE, 0xA8, 0xB8, 0xDE, 0xAB, 0xB8, 0xDE,
  0xA9, 0xB7, 0xDE, 0xAC, 0xB7, 0xDE, 0xAA, 0xB7, 0xDE, 0xA8, 0xB7, 0xDE, 0xAE, 0xB7, 0xDE, 0xAD,
  0xBC, 0xDE, 0xA8, 0xCB, 0xDF, 0xAC, 0xCB, 0xDF, 0xAA, 0xCB, 0xDF, 0xA8, 0xCB, 0xDF, 0xAE, 0xCB,
  0xDF, 0xAD, 0xB3, 0xDE, 0xAC, 0xB3, 0xDE, 0xAE, 0xB3, 0xDE, 0xAD,
};

static const uint8_t RomaKamaIdx[56][5] = {
  {   1,   2,   3,   4,   5 },
  {  55,  56,  57,  58,  59 },
  {   6,   7,   8,   9,  10 },
  {  60,  61,  62,  63,  64 },
  {  65,  66,  67,  68,  11 },
  {  69,  70,  71,  72,  73 },
  {  12,  13,  14,  15,  11 },
  { 155, 156,  74, 157, 158 },
  {   6,  16,  17,   9,  10 },
  {  18,  19,  20,  21,  22 },
  {  23,  24,  25,  26,  27 },
  {  28,  29,  30,  31,  32 },
  {  75,  76,  77,  78,  79 },
  {  80,  81,  82,  83,  10 },
  {  33,  34,  35,  36,  37 },
  {  38,   7,   8,  39,  40 },
  {  41,  42,  43,  44,  45 },
  { 159, 160, 161, 162,  84 },
  {  46,  85,  86,  47,   5 },
  {  18,  19,  20,  21,  22 },
  {  48,  20,   3,  49,  50 },
  {  87,  88,  74,  89,  90 },
  { 163, 164, 165, 166, 167 },
  {  91,  92,  43,  93,  94 },
  {  91,  92,  95,  93,  94 },
  { 168, 169, 170, 171, 172 },
  { 173, 174, 175, 176, 177 },
  { 178, 179, 180, 181, 182 },
  {  65,  66,  67,  68,  96 },
  {  97,  66,  67,  98,  99 },
  { 183, 184, 185, 186, 187 },
  { 188, 189, 190, 191, 192 },
  { 100, 101, 102, 103, 104 },
  { 155, 156, 193, 157, 158 },
  {  80,   0,   0,   0,   0 },
  { 105, 106, 107, 108, 109 },
  {   0,   0,   0,   0,  51 },
  {  52,  19,  20,  53,  54 },
  { 110, 111, 112, 113, 114 },
  { 115, 116, 117, 118, 119 },
  { 194, 195, 196, 197, 198 },
  {  80,  81,  82,  83, 120 },
  { 121,  81,  82, 122, 123 },
  { 124, 125, 126, 127, 128 },
  { 129, 130,   8, 131, 132 },
  { 133, 134, 135, 136, 137 },
  { 129, 130, 138, 131, 132 },
  { 139, 140, 141, 142, 143 },
  { 144, 145, 146, 147,  45 },
  { 148, 149, 150, 151, 152 },
  {  91,  92,  95,  93,  94 },
  { 199, 160, 161, 200, 201 },
  { 153,  85,  86, 154,   5 },
  {   0,   0,   0,   0,  51 },
  {  52,  19,  19,  53,  54 },
  { 155, 156, 193, 157, 158 },
};

static const char* decodeRomaKama(uint8_t id, char out[4]) {
  if (id == 0U) {
    out[0] = '\0';
    return out;
  }
  uint16_t off;
  uint8_t len;
  if (id <= kRkLen1Count) {
    off = (uint16_t)(id - 1U);
    len = 1U;
  } else if (id <= (uint8_t)(kRkLen1Count + kRkLen2Count)) {
    off = (uint16_t)(kRkBase2 + (uint16_t)(id - 1U - kRkLen1Count) * 2U);
    len = 2U;
  } else {
    off = (uint16_t)(kRkBase3 + (uint16_t)(id - 1U - kRkLen1Count - kRkLen2Count) * 3U);
    len = 3U;
  }
  for (uint8_t i = 0; i < len; ++i) {
    out[i] = (char)RomaKamaPool[off + i];
  }
  out[len] = '\0';
  return out;
}

// 例外([nn])
const char RomaKama_nn[4] ="\xdd"; // 'ﾝ'

// 母音テーブル
const char BoonTable[] = { 
  'a','e','i','o','u',
};

// 子音テーブル
const char ShionTable[] = {
  'b' ,'c' ,'d' ,'f' ,'g' ,'h' ,'j' ,'k' ,'l' ,'m' ,'n' ,'p' ,'q' ,'r' ,'s' ,'t' ,'v' ,'w' ,'x' ,'y' ,'z',
};

// 2文字子音テーブル Xh系列
const char Shion_Xh_Table[][2] = {
  { _romaji_c, _romaji_ch },{ _romaji_d, _romaji_dh },{ _romaji_s, _romaji_sh }, { _romaji_t, _romaji_th },
  { _romaji_w, _romaji_wh },  
};

// 2文字子音テーブル Xw系列
const char Shion_Xw_Table[][2] = {
  { _romaji_d, _romaji_dw },{ _romaji_f, _romaji_fw },{ _romaji_g, _romaji_gw },{ _romaji_k, _romaji_kw }, 
  { _romaji_q, _romaji_qw },{ _romaji_s, _romaji_sw },{ _romaji_t, _romaji_tw }, 
};

// 2文字子音テーブル Xt系列
const char Shion_Xt_Table[][2] = {
  {  _romaji_x, _romaji_xt } ,  {  _romaji_l, _romaji_lt } ,
};

// 2文字子音テーブル Xy系列
const char Shion_Xy_Table[][2] = {
  { _romaji_b, _romaji_by },{ _romaji_c, _romaji_xy },{ _romaji_d, _romaji_dy },{ _romaji_f, _romaji_fy },
  { _romaji_g, _romaji_gy },{ _romaji_h, _romaji_hy },{ _romaji_j, _romaji_jy },{ _romaji_k, _romaji_ky },
  { _romaji_l, _romaji_ly },{ _romaji_m, _romaji_my },{ _romaji_n, _romaji_ny },{ _romaji_p, _romaji_py }, 
  { _romaji_q, _romaji_qy },{ _romaji_r, _romaji_ry },{ _romaji_s, _romaji_sy },{ _romaji_t, _romaji_ty },
  { _romaji_v, _romaji_vy },{ _romaji_x, _romaji_xy },{ _romaji_z, _romaji_zy }, 
};

int16_t romaji_sts = _romaji_top;  // 状態遷移コード
uint8_t flgTsu = false;            // 小さいﾂ付加フラグ
char kataStr[6];                   // 確定カタカナ文字列

// 文字コードから母音コード(0～4)に変換する
inline int16_t charToBoonCode(uint8_t c) {
  for (uint8_t i=0; i < sizeof(BoonTable); i++)
    if (c == BoonTable[i])
       return i;
  return -1;
}

// 文字コードから子音コードに変換する
inline int16_t charToShionCode(uint8_t c) {
  for (uint8_t i=0; i < sizeof(ShionTable); i++)
    if (c == ShionTable[i])
       return i+1;
  return -1;
}

// ローマ字カタカタ変換
// 直前の状態遷移から次の状態に遷移する
char* pRomaji2Kana(uint8_t c) {
  int16_t code;
  char*   ptr;
  char    rkTmp[4];

  // 小文字変換
  if (c >= 'A' && c <= 'Z')
    c = c - 'A' + 'a';

  // 文字範囲チェック
  // (後で長音・濁音・半濁音・句点・読点の許可する対応の追加)
  if (c < 'a' || c > 'z')
    goto STS_ERROR;
  
  code = charToBoonCode(c); // 母音チェック
  if (code >= 0) {
    // 母音の場合,文字列を確定する
    if (romaji_sts >= _romaji_top && romaji_sts <= _romaji_zy) {
      ptr = (char*)decodeRomaKama(RomaKamaIdx[romaji_sts][code], rkTmp);
      goto STS_DONE;    // 変換完了
    } else
      goto STS_ERROR;  // 変換エラー
  } else {
    // 母音でない場合、子音コードを取得
    code = charToShionCode(c);
    if (code < 0) 
       goto STS_ERROR; // 子音でない(エラー)         
    if (romaji_sts == _romaji_top) {
      // 初期状態で子音コードなら次の状態に遷移
      romaji_sts = code;
      goto STS_NEXT;
    } else if (romaji_sts >= _romaji_b && romaji_sts <= _romaji_z) {
      // 1文字子音受理済みからの子音入力の対応
      if ( romaji_sts == code) {
        // 同じ子音が連続
        if (!flgTsu) {
           if (code == _romaji_n) {
             // nn('ﾝ')の場合
             ptr = (char*)RomaKama_nn;
             goto STS_DONE;    // 変換完了             
           } else {
             flgTsu = true;  // 小さい'ﾂ'の先頭付加フラグの設定
             goto STS_NEXT;
           }
        } else
          // 既に小さい'ﾂ'の先頭付加フラグがセットされている場合はエラー
          goto STS_ERROR;
      } else {
        // 2文字子音への遷移チェック
        switch(code) {
        case _romaji_h:
          for (uint16_t i=0; i < (sizeof(Shion_Xh_Table)/sizeof(Shion_Xh_Table[0])); i++)
            if ( Shion_Xh_Table[i][0] == romaji_sts) {
              romaji_sts =  Shion_Xh_Table[i][1];
              goto STS_NEXT;
            }
          goto STS_ERROR;
        case _romaji_w:
          for (uint16_t i=0; i < (sizeof(Shion_Xw_Table)/sizeof(Shion_Xw_Table[0])); i++)
            if ( Shion_Xw_Table[i][0] == romaji_sts) {
              romaji_sts =  Shion_Xw_Table[i][1];
              goto STS_NEXT;
            }
          goto STS_ERROR;
        case _romaji_t:
          for (uint16_t i=0; i < (sizeof(Shion_Xt_Table)/sizeof(Shion_Xt_Table[0])); i++)
            if ( Shion_Xt_Table[i][0] == romaji_sts) {
              romaji_sts =  Shion_Xt_Table[i][1];
              goto STS_NEXT;
            }
          goto STS_ERROR;
        case _romaji_y:
          for (uint16_t i=0; i < (sizeof(Shion_Xy_Table)/sizeof(Shion_Xy_Table[0])); i++)
            if ( Shion_Xy_Table[i][0] == romaji_sts) {
              romaji_sts =  Shion_Xy_Table[i][1];
              goto STS_NEXT;
            }
          goto STS_ERROR;
        default:
          goto STS_ERROR;
        }     
      }
    }
  }
  
STS_NEXT:  // 次の状態へ
  return NULL;
  
STS_ERROR: // [状態遷移エラー]
  romaji_sts = _romaji_top;  // 状態の初期化
  flgTsu = false;            // 小さい'ﾂ'の先頭付加フラグクリア
  return NULL;
  
STS_DONE:  // [ローマ字カタカナ変換 遷移完了]
  if (flgTsu) {
    kataStr[0] = 0xaf; // 'ｯ' の設定
    strcpy(kataStr + 1, ptr);
  } else {
    strcpy(kataStr, ptr);
  }
  romaji_sts = _romaji_top;  // 状態の初期化
  flgTsu = false;            // 小さい'ﾂ'の先頭付加フラグクリア
  return kataStr;

}


// 取得した1文字をカナ入力モードに応じて変換し、リングバッファ経由で返す共通処理
static uint8_t processKanaInput(uint8_t c) {
  if (c == 0u) {
    return !kbuf.isEmpty() ? kbuf.get() : 0u;
  }
  if (!flgKana) {
    return c;
  }
  const char *ptr = pRomaji2Kana(static_cast<char>(c));
  if (ptr) {
    const size_t len = strlen(ptr);
    for (size_t i = 0; i < len; ++i) {
      kbuf.put(static_cast<uint8_t>(ptr[i]));
    }
  } else {
    if (romaji_sts == _romaji_top) {
      switch (c) {
        case '[': c = 0xA2u; break;
        case ']': c = 0xA3u; break;
        case ',': c = 0xA4u; break;
        case '.': c = 0xA1u; break;
        case '@': c = 0xDEu; break;
        case '{': c = 0xDFu; break;
        case '-': c = 0xB0u; break;
      }
      return c;
    }
    return 0u;
  }
  return !kbuf.isEmpty() ? kbuf.get() : 0u;
}
#endif // (KEYBOARD_DEVICE == 0) || (KEYBOARD_DEVICE == 1)

#if KEYBOARD_DEVICE == 1
// ============================================================================
// 【キーボードモード 1: Xbox Chatpad (デフォルト)】
// ============================================================================
#include <XboxChatpad.h>
#include "ps22tty.h"

namespace {

// TTBASIC / mcurses 側の特殊キー定義（mcurses.h とのマクロ衝突回避のため定数化）
constexpr uint8_t kTtyKeyDelete   = 0x02u; // KEY_DC
constexpr uint8_t kTtyKeyInsert   = 0x05u; // KEY_IC
constexpr uint8_t kTtyKeyPageDown = 0x10u; // KEY_NPAGE
constexpr uint8_t kTtyKeyPageUp   = 0x11u; // KEY_PPAGE

#if defined(ARDUINO_ARCH_STM32) && !defined(HAVE_HWSERIAL2)
// STM32duino公式コア (2.x: HardwareSerial / 3.x: Uart) で ENABLE_HWSERIAL2 未定義時は
// USART2 (PA_3=RX, PA_2=TX) を遅延生成。setupPS2() 未参照時は --gc-sections で完全除去される
static HardwareSerial& getChatpadSerial() {
  using ChatpadUart = decltype(Serial2);
  static ChatpadUart chatpadSerial(PA_3, PA_2);
  return chatpadSerial;
}
#else
static HardwareSerial& getChatpadSerial() {
  return Serial2;
}
#endif

} // namespace

XboxChatpad kb;

void setupPS2(uint8_t kb_type) {
  (void)kb_type;
  // チャットパッドのセットアップ
  kb.begin(getChatpadSerial());
  kbuf.clear();
  flgKana = false;
  romaji_sts = _romaji_top;
}

void endPS2(void) {
  kb.end();
}

// キー入力文字の取得 (人 + K でローマ字カナ入力モード切替)
uint8_t ps2read(void) {
  keyEvent k = kb.read(); // キー入力情報
  if (!k.code || k.code == KEY_ERROR || !k.BREAK) {
    return !kbuf.isEmpty() ? kbuf.get() : 0u;
  }

  // 人 + K (KEY_KANA) でローマ字カナ入力モードをトグル
  if (k.code == KEY_KANA) {
    flgKana = !flgKana;
    romaji_sts = _romaji_top;
    kbuf.clear();
    return 0u;
  }

  // XboxChatpad の特殊キーコードを TTBASIC (mcurses) 期待値へマッピング
  uint8_t c = k.code;
  switch (c) {
    case KEY_DELETE:   return kTtyKeyDelete;
    case KEY_INSERT:   return kTtyKeyInsert;
    case KEY_PAGEDOWN: return kTtyKeyPageDown;
    case KEY_PAGEUP:   return kTtyKeyPageUp;
    default:           break;
  }

  // 制御文字・矢印キー等 (0x20未満または0x7F以上) はカナ変換を通さずそのまま返す
  if ((c < 0x20u) || (c >= 0x7Fu)) {
    return c;
  }
  return processKanaInput(c);
}

#elif KEYBOARD_DEVICE == 0
// ============================================================================
// 【キーボードモード 0: PS/2 キーボード (PB4=CLK, PB5=DATA)】
// ============================================================================
#include <string.h>
#include <TKeyboard.h>
#include <mcurses.h>
#include "ps22tty.h"

// ============================================================================
const int IRQpin  = PB4;  // CLK(D+)
const int DataPin = PB5;  // Data(D-) 

TKeyboard kb;                 // PS/2キーボードドライバ

// PS/2キーボードのセットアップ
void setupPS2(uint8_t kb_type) {
  // PS/2 キーボードの利用開始
  // begin()の引数： CLKピンNo、DATAピンNo、LED制御あり/なし、USキーボードを利用する/しない
  if ( kb.begin(IRQpin, DataPin, true, kb_type) ) {
    // 初期化に失敗時はエラーメッセージ表示
    //Serial.println("PS/2 Keyboard initialize error.");
  } 
  
  kbuf.clear();
  //kb.setPriority(0);
}

void endPS2(void) {
  kb.end();
}


// ============================================================================
// 【初心者向け解説: キーイベントからTTY文字コードへの変換 (cnv2tty)】
// PS/2キーボードドライバ (TKeyboard) から渡された生のキー押下・離鍵イベント (keyEvent) を、
// ターミナルで処理可能な文字コード（ASCII文字、Ctrl+キー制御文字、矢印キー等のファンクションコード）
// に変換します。
//   - BREAK（キーを離したイベント）は無視して0を返します。
//   - Ctrl+A〜Z は制御コード 0x01〜0x1A に変換します。
//   - カーソルキーやファンクションキーは端末エミュレータ用内部コード (KEY_LEFT等) に変換します。
// ============================================================================
uint8_t cnv2tty(keyEvent k) {
  int16_t rc = 0;
  if (!k.code || k.BREAK)
      return 0;

  // CTRLとの併用
  if (k.CTRL) {
    //Serial.println(k.code,DEC);
    if(!k.KEY) {
      if (k.code >= 'a' && k.code <= 'z') {
        rc = k.code - 'a' + 1;
      } else if (k.code >= 'A' && k.code <= 'Z') {
        rc = k.code - 'A' + 1;
      } else {
        switch(k.code) {
          case PS2_AT:         rc = 0;    break;
          case PS2_L_brackets: rc = 0x1b; break;
          case PS2_Pipe2:      rc = 0x1c; break;
          case PS2_R_brackets: rc = 0x1d; break;  
          case PS2_Hat:        rc = 0x1e; break;  
          case PS2_Ro:         rc = 0x1f; break;
        }
      }
      if (rc == 11) {
        if (flgKana) {
          flgKana = false;
        } else {
          flgKana = true;
        }
        return 0;
      }
      return rc;
    }
  }
  
  // 通常のASCIIコード
  if(!k.KEY) {
    rc = k.code;
    return rc;
  }
  
  // 特殊キーの場合
  switch(k.code) {
    case PS2_Insert:     rc = KEY_IC;       break;
    case PS2_Home:       rc = KEY_HOME;     break;
    case PS2_PageUp:     rc = KEY_PPAGE;    break;
    case PS2_PageDown:   rc = KEY_NPAGE;    break;
    case PS2_End:        rc = KEY_END;      break;
    case PS2_L_Arrow:    rc = KEY_LEFT;     break;
    case PS2_Up_Arrow:   rc = KEY_UP;       break;
    case PS2_R_Arrow:    rc = KEY_RIGHT;    break;
    case PS2_Down_Arrow: rc = KEY_DOWN;     break;
    case PS2_ESC:        rc = KEY_ESCAPE;   break;
    case PS2_Tab:        rc = KEY_TAB;      break;
    case PS2_Space:      rc = 32;           break;
    case PS2_Backspace:  rc = KEY_BACKSPACE;break;
    case PS2_Delete:     rc = KEY_DC;       break;
    case PS2_Enter:      rc = KEY_CR;       break;
    case PS2_F1:         rc = KEY_CTRL_L;   break;
    case PS2_F2:         rc = KEY_CTRL_D;   break;
    case PS2_F3:         rc = KEY_CTRL_N;   break;
    case PS2_F5:         rc = KEY_CTRL_R;   break;
    case PS2_F7:         rc = KEY_F7;       break;
    case PS2_F8:         rc = KEY_F8;       break;
    case PS2_Romaji: 
      if (flgKana) {
        flgKana = false;
      } else {
        flgKana = true;
      }
      break;
  }
  return rc;
}

// ============================================================================
// 【初心者向け解説: ターミナル入力文字の取得 (ps2read)】
// エディタやBASICシステムが1文字の入力を要求する際に呼び出すメイン関数です。
//
// [動作シーケンス]:
//   1. バッファチェック: 前回入力の変換残り（例: "キャ" の "ャ"）がリングバッファ
//      (kbuf) に残っていれば、即座にそれを1文字返します。
//   2. キーボード読み取り: 新たなキー入力を PS/2 ドライバから取得し、cnv2tty() で変換します。
//   3. カナ変換モード判定:
//      - 英数モード時: そのまま文字コードを返します。
//      - カナモード時: pRomaji2Kana() でローマ字変換を行い、完成したカタカナ文字列を
//        kbuf に格納して先頭の1文字を取り出して返します。
// ============================================================================
uint8_t ps2read(void) {
  char* ptr;
  char c;
  uint8_t len;
  keyEvent k; // キー入力情報
  
  k = kb.read(); 
  c = cnv2tty(k);

  if (c == 0) {
    if (!kbuf.isEmpty())
      return kbuf.get();
    else
      return 0;       
  }
  
  if (flgKana) {
    ptr = pRomaji2Kana(c);
    if (ptr) {
      len = strlen(ptr);
      for (int16_t i = 0 ; i < len; i++) {
        kbuf.put(ptr[i]);        
      }
    } else {
      if (romaji_sts == _romaji_top) {
        switch(c) {
          case '[': c = 0xa2;break;
          case ']': c = 0xa3;break;
          case ',': c = 0xa4;break;
          case '.': c = 0xa1;break;
          case '@': c = 0xde;break;
          case '{': c = 0xdf;break;
          case '-': c = 0xb0;break;
        }
        return c;
        
      } else 
        return 0;
    }
    
    if (!kbuf.isEmpty()) {
      return kbuf.get();
    } else {
      return 0;
    }
  }
  return c;
}



#elif KEYBOARD_DEVICE == 2
// ============================================================================
// 【キーボードモード 2: 接続なし】
// ============================================================================
#include "ps22tty.h"

void setupPS2(uint8_t kb_type) {
  (void)kb_type;
}

void endPS2(void) {
}

uint8_t ps2read(void) {
  return 0;
}

#else
  #error "不正な KEYBOARD_DEVICE 指定です。0(PS/2キーボード), 1(Xbox Chatpad), 2(接続なし) のいずれかを指定してください。"
#endif // KEYBOARD_DEVICE

#endif // !defined(DISPLAY_DEVICE) || (DISPLAY_DEVICE != 0)
