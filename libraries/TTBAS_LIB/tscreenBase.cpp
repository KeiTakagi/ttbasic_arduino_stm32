// 
// スクリーン制御基本クラス ヘッダーファイル(Arduino STM32)
// 作成日 2017/06/27 by たま吉さん
// 修正日 2017/08/05 ファンクションキーをNTSC版同様に利用可能対応
// 修正日 2017/08/12 edit_scrollUp() で最終行が2行以上の場合の処理ミス修正
// 修正日 2017/10/15 定義競合のためKEY_F1、KEY_F(n)をKEY_Fn1、KEY_Fn(n)変更
// 修正日 2018/01/07 [ENTER]キー処理用にKEY_LFを追加
// 修正日 2018/08/22, KEY_F(n)をKEY_F1,KEY_F2 .. の定義に変更対応
// 修正日 2018/08/23, SC_KEY_XXX をKEY_XXXに変更
// 修正日 2018/08/29 editLine()（半角入力版）の追加
// 修正日 2018/09/14 子tTermscreenクラスのsplitLine()、margeLine() を本クラス実装に移行
//

#include "tscreenBase.h"

#if DEPEND_TTBASIC == 1
  int16_t getPrevLineNo(int16_t lineno);
  int16_t getNextLineNo(int16_t lineno);
  char* getLineStr(int16_t lineno);
#endif

// スクリーンの初期設定
// 引数
//  w      : スクリーン横文字数
//  h      : スクリーン縦文字数
//  l      : 1行の最大長
//  extmem : 外部獲得メモリアドレス NULL:なし NULL以外 あり
// 戻り値
//  なし
void tscreenBase::init(uint16_t w, uint16_t h, uint16_t l, uint8_t* extmem) {
  if (w == 0 || h == 0) return;
  width   = w;
  height  = h;
  maxllen = l;
  pos_x   = 0;
  pos_y   = 0;
  flgCur  = 0;
  
  // デバイスの初期化
  INIT_DEV();

  // 直前の獲得メモリの開放
  if (!flgExtMem) {
    if (screen != NULL) {
      free(screen);
      screen = NULL;
    }
  }

  // スクリーン用バッファ領域の設定
  if (extmem == NULL) {
    flgExtMem = 0;
    screen = (uint8_t*)malloc((size_t)width * height);
  } else {
    flgExtMem = 1;
    screen = extmem;
  }
  
  if (screen == NULL) {
    return; // メモリ確保失敗時の安全ガード
  }

  cls();
  show_curs(true);
  MOVE((uint8_t)pos_y, (uint8_t)pos_x);

  // 編集機能の設定
  flgIns = true;
}

// スクリーン利用終了
void tscreenBase::end() {
  
  // デバイスの終了処理
  END_DEV();

  // 動的確保したメモリーの開放
  if (!flgExtMem) {
    if (screen != NULL) {
      free(screen);
      screen = NULL;
    }
  }
}

// 指定行の1行分クリア
void tscreenBase::clerLine(uint16_t l) {
  if (!screen || l >= height) return;
  memset(screen + (size_t)width * l, 0, width);
  CLEAR_LINE((uint8_t)l);
  MOVE((uint8_t)pos_y, (uint8_t)pos_x);
}

// スクリーンのクリア
void tscreenBase::cls() {
  CLEAR();
  if (screen) {
    memset(screen, 0, (size_t)width * height);
  }
}

// スクリーンリフレッシュ表示
void tscreenBase::refresh() {
  if (!screen) return;
  for (uint16_t i = 0; i < height; i++)
    refresh_line(i);
  MOVE((uint8_t)pos_y, (uint8_t)pos_x);
}

// 行のリフレッシュ表示
void tscreenBase::refresh_line(uint16_t l) {
  if (!screen || l >= height) return;
  CLEAR_LINE((uint8_t)l);
  for (uint16_t j = 0; j < width; j++) {
    uint8_t ch = VPEEK(j, l);
    if (IS_PRINT(ch)) {
      WRITE((uint8_t)j, (uint8_t)l, ch);
    }
  }
}

// 1行分スクリーンのスクロールアップ
void tscreenBase::scroll_up() {
  if (!screen || height == 0) return;
  if (height > 1) {
    memmove(screen, screen + width, (size_t)(height - 1U) * width);
  }
  draw_cls_curs();
  SCROLL_UP();
  clerLine((uint16_t)(height - 1U));
  MOVE((uint8_t)pos_y, (uint8_t)pos_x);
}

// 1行分スクリーンのスクロールダウン
void tscreenBase::scroll_down() {
  if (!screen || height == 0) return;
  if (height > 1) {
    memmove(screen + width, screen, (size_t)(height - 1U) * width);
  }
  draw_cls_curs();
  SCROLL_DOWN();
  clerLine(0);
  MOVE((uint8_t)pos_y, (uint8_t)pos_x);
}

// 指定行に空白行挿入 (最下行超過ガード付き)
void tscreenBase::Insert_newLine(uint16_t l) {
  if (!screen || height < 2 || l >= (uint16_t)(height - 1U)) return;
  if (l + 2U < height) {
    memmove(screen + (size_t)(l + 2U) * width,
            screen + (size_t)(l + 1U) * width,
            (size_t)width * (height - 2U - l));
  }
  memset(screen + (size_t)(l + 1U) * width, 0, width);
  INSLINE((uint8_t)(l + 1U));
}

// 現在のカーソル位置の文字削除 (バッファ境界チェック・画面高超過ガード付き)
void tscreenBase::delete_char() {
  if (!screen || pos_x >= width || pos_y >= height) return;
  uint8_t* start_adr = &VPEEK(pos_x, pos_y);
  uint8_t* top = start_adr;
  uint8_t* screen_end = screen + (size_t)width * height;
  uint16_t ln = 0;

  if (!*top) // 0文字削除不能
    return;

  while (top < screen_end && *top) { ln++; top++; } // 行端,長さ調査
  if (ln > 1U) {
    memmove(start_adr, start_adr + 1, (size_t)(ln - 1U)); // 1文字詰める
  }
  *(top - 1) = 0;
  uint16_t lines = (uint16_t)((pos_x + ln) / width + 1U);
  for (uint16_t i = 0; i < lines; i++) {
    if (pos_y + i < height)
      refresh_line((uint16_t)(pos_y + i));
  }
  MOVE((uint8_t)pos_y, (uint8_t)pos_x);
}

// 文字の出力
void tscreenBase::putch(uint8_t c) {
  if (!screen || pos_x >= width || pos_y >= height) return;
  VPOKE(pos_x, pos_y, c); // VRAMへの書込み
  WRITE((uint8_t)pos_x, (uint8_t)pos_y, c); // スクリーンへの書込み
  movePosNextNewChar();
}


// 現在のカーソル位置に文字を挿入 (バッファ境界チェック・アンダーフロー/オーバーフロー防止付き)
void tscreenBase::Insert_char(uint8_t c) {
  if (!screen || width == 0 || height == 0 || pos_x >= width || pos_y >= height) return;
  uint8_t* screen_end = screen + (size_t)width * height;
  uint8_t* start_adr = &VPEEK(pos_x, pos_y);
  uint8_t* last = start_adr;
  uint16_t ln = 0;

  // 入力位置の既存文字列長(カーソル位置からの長さ)の参照
  while (last < screen_end && *last) {
    ln++;
    last++;
  }
  if (ln == 0 || flgIns == false) {
    // 文字列長さが0または上書きモードの場合、そのまま1文字表示
    if (pos_y + (pos_x + ln + 1U) / width >= height) {
      if (pos_y > 0) {
        scroll_up();
        start_adr -= width;
        MOVE((uint8_t)(pos_y - 1U), (uint8_t)pos_x);
      }
    } else if ((pos_x + ln >= (uint16_t)(width - 1U)) && !VPEEK(width - 1U, pos_y)) {
      Insert_newLine((uint16_t)(pos_y + (pos_x + ln) / width));
    }
    putch(c);
  } else {
    // 挿入処理が必要の場合
    if (pos_y + (pos_x + ln + 1U) / width >= height) {
      if (pos_y > 0) {
        scroll_up();
        start_adr -= width;
        MOVE((uint8_t)(pos_y - 1U), (uint8_t)pos_x);
      }
    } else if (((pos_x + ln + 1U) % width == (uint16_t)(width - 1U)) &&
               (start_adr + ln < screen_end) && !(start_adr[ln])) {
      Insert_newLine((uint16_t)(pos_y + (pos_x + ln) / width));
    }
    // 画面末尾を絶対に超えない範囲で1文字シフト
    if (start_adr >= screen && start_adr < screen_end) {
      size_t avail = (size_t)(screen_end - start_adr);
      if (avail > 1U) {
        size_t move_len = (ln < avail - 1U) ? (size_t)ln : (avail - 1U);
        memmove(start_adr + 1, start_adr, move_len);
      }
      *start_adr = c;
      movePosNextNewChar();

      uint16_t lines = (uint16_t)((pos_x + ln) / width + 1U);
      for (uint16_t i = 0; i < lines; i++) {
        if (pos_y + i < height)
          refresh_line((uint16_t)(pos_y + i));
      }
      MOVE((uint8_t)pos_y, (uint8_t)pos_x);
    }
  }
}


// 改行
void tscreenBase::newLine() {
  if (height == 0) return;
  uint16_t y = (uint16_t)(pos_y + 1U);
  if (y >= height) {
    scroll_up();
    y = (uint16_t)(height - 1U);
  }
  MOVE((uint8_t)y, 0);
}

// カーソルを１文字分次に移動
void tscreenBase::movePosNextNewChar() {
  if (width == 0 || height == 0) return;
  uint16_t x = (uint16_t)(pos_x + 1U);
  uint16_t y = pos_y;
  if (x >= width) {
    x = 0;
    y++;
    if (y >= height) {
      scroll_up();
      y = (uint16_t)(height - 1U);
    }
  }
  MOVE((uint8_t)y, (uint8_t)x);
}

// カーソルを1文字分前に移動
void tscreenBase::movePosPrevChar() {
  if (pos_x > 0) {
    if ( IS_PRINT(VPEEK(pos_x-1 , pos_y))) {
       MOVE(pos_y, pos_x-1);
    }
  } else {
   if(pos_y > 0) {
      if (IS_PRINT(VPEEK(width-1, pos_y-1))) {
         MOVE(pos_y-1, width - 1);
      } 
   }    
  }
}

// カーソルを1文字分次に移動
void tscreenBase::movePosNextChar() {
  if (pos_x+1 < width) {
    if ( IS_PRINT( VPEEK(pos_x ,pos_y)) ) {
      MOVE(pos_y, pos_x+1);
    }
  } else {
    if (pos_y+1 < height) {
        if ( IS_PRINT( VPEEK(0, pos_y + 1)) ) {
          MOVE(pos_y+1, 0);
        }
    }
  }
}

// カーソルを次行に移動
void tscreenBase::movePosNextLineChar() {
  if (pos_y+1 < height) {
    if ( IS_PRINT(VPEEK(pos_x, pos_y + 1)) ) {
      // カーソルを真下に移動
      MOVE(pos_y+1, pos_x);
    } else {
      // カーソルを次行の行末文字に移動
      int16_t x = pos_x;
      while(1) {
        if (IS_PRINT(VPEEK(x, pos_y + 1)) ) 
           break;  
        if (x > 0)
          x--;
        else
          break;
      }      
      MOVE(pos_y+1, x);      
    }
  } else if (pos_y+1 == height) {
    edit_scrollUp();    
  }
}

// カーソルを前行に移動
void tscreenBase::movePosPrevLineChar() {
  if (pos_y > 0) {
    if ( IS_PRINT(VPEEK(pos_x, pos_y-1)) ) {
      // カーソルを真上に移動
      MOVE(pos_y-1, pos_x);
    } else {
      // カーソルを前行の行末文字に移動
      int16_t x = pos_x;
      while(1) {
        if (IS_PRINT(VPEEK(x, pos_y - 1)) ) 
           break;  
        if (x > 0)
          x--;
        else
          break;
      }      
      MOVE(pos_y-1, x);      
    }
  } else if (pos_y == 0){
    edit_scrollDown();
  }
}

// カーソルを行末に移動
void tscreenBase::moveLineEnd() {
  int16_t x = width-1;
  while(1) {
    if (IS_PRINT(VPEEK(x, pos_y)) ) 
       break;  
    if (x > 0)
      x--;
    else
      break;
  }        
  MOVE(pos_y, x);     
}

// スクリーン表示の最終表示の行先頭に移動
void tscreenBase::moveBottom() {
  int16_t y = height-1;
  while(y) {
    if (IS_PRINT(VPEEK(0, y)) ) 
       break;
    y--;
  }
  MOVE(y,0);
}

// カーソルを指定位置に移動
void tscreenBase::locate(uint16_t x, uint16_t y) {
  if (width == 0 || height == 0) return;
  if (x >= width)  x = (uint16_t)(width - 1U);
  if (y >= height) y = (uint16_t)(height - 1U);
  MOVE((uint8_t)y, (uint8_t)x);
}

// カーソル位置の文字コード取得
uint16_t tscreenBase::vpeek(uint16_t x, uint16_t y) {
  if (!screen || x >= width || y >= height)
    return 0;
  return VPEEK(x, y);
}

// 行データの入力確定
uint8_t tscreenBase::enter_text() {
  if (!screen || width == 0 || height == 0) return false;
  // 画面最終セルのNUL終端を保証してオーバーリードを防止
  uint8_t* screen_end = screen + (size_t)width * height;
  if (screen_end[-1] != 0) screen_end[-1] = 0;

  // 現在のカーソル位置の行先頭アドレス取得
  uint8_t *ptr = &VPEEK(0, pos_y);
  if (pos_x == 0 && pos_y > 0)
    ptr--;

  // ポインタをさかのぼって、前行からの文字列の連続性を調べる
  uint8_t *top = ptr;
  while (top > screen && *top != 0)
    top--;
  if (top != screen || *top == 0) {
    if (*top == 0 && top + 1 < screen_end) top++;
  }
  text = top;
  return true;
}

// 指定行の行番号の取得
int16_t tscreenBase::getLineNum(int16_t l) {
  if (!screen || l < 0 || l >= (int16_t)height || width == 0) return -1;
  uint8_t* ptr = screen + (size_t)width * (uint16_t)l;
  uint8_t* screen_end = screen + (size_t)width * height;
  uint32_t n = 0;
  int16_t rc = -1;
  while (ptr < screen_end && isDigit(*ptr)) {
    n = n * 10U + (uint32_t)(*ptr - '0');
    if (n > 32767U) {
      n = 0;
      break;
    }
    ptr++;
  }
  if (!n) {
    rc = -1;
  } else {
    if (ptr + 1 < screen_end && *ptr == 32 && *(ptr + 1) > 0)
      rc = (int16_t)n;
    else
      rc = -1;
  }
  return rc;
}

// 編集中画面をスクロールアップする
uint8_t tscreenBase::edit_scrollUp() {
  static uint16_t prvlineNum = 0; // 直前の処理行の行数
#if DEPEND_TTBASIC == 0
  scroll_up();
#else
  if (!screen || width == 0 || height == 0) return 0;
  int16_t lineno, nm;
  char* ltext;
  lineno = getLineNum((int16_t)(height - 1U)); // 最終行の表示行番号の取得
  if (lineno <= 0) {
    lineno = (int16_t)prvlineNum;
  }
  if (lineno > 0) {
    nm = getNextLineNo(lineno);
    if (nm > 0) {
      ltext = getLineStr(nm);
      if (ltext) {
        size_t total = (size_t)width * height;
        size_t len = strlen(ltext);
        if (len >= total) len = total - 1U;
        uint16_t rows = (uint16_t)(len / width + 1U);
        if (rows > height) rows = height;
        for (uint16_t i = 0; i < rows; i++) {
          scroll_up();
        }
        uint16_t start_row = (uint16_t)(height - rows);
        uint8_t* dst = &VPEEK(0, start_row);
        size_t dst_cap = (size_t)rows * width;
        if (len >= dst_cap) len = dst_cap - 1U;
        memcpy(dst, ltext, len);
        dst[len] = '\0';
        for (uint16_t i = 0; i < rows; i++)
          refresh_line((uint16_t)(height - 1U - i));
        prvlineNum = (uint16_t)nm;
      }
    } else {
      prvlineNum = 0;
      scroll_up();
    }
  } else {
    scroll_up();
  }
  MOVE((uint8_t)pos_y, (uint8_t)pos_x);
#endif
  return 0;
}

// 編集中画面をスクロールダウンする
uint8_t tscreenBase::edit_scrollDown() {
#if DEPEND_TTBASIC == 0
  scroll_down();
#else
  if (!screen || width == 0 || height == 0) return 0;
  int16_t lineno, prv_nm;
  char* ltext;
  lineno = getLineNum(0);
  if (lineno > 0) {
    prv_nm = getPrevLineNo(lineno);
    if (prv_nm > 0) {
      ltext = getLineStr(prv_nm);
      if (ltext) {
        size_t total = (size_t)width * height;
        size_t len = strlen(ltext);
        if (len >= total) len = total - 1U;
        uint16_t rows = (uint16_t)(len / width + 1U);
        if (rows > height) rows = height;
        for (uint16_t i = 0; i < rows; i++) {
          scroll_down();
        }
        uint8_t* dst = &VPEEK(0, 0);
        size_t dst_cap = (size_t)rows * width;
        if (len >= dst_cap) len = dst_cap - 1U;
        memcpy(dst, ltext, len);
        dst[len] = '\0';
        for (uint16_t i = 0; i < rows; i++)
          refresh_line(i);
      }
    } else {
      scroll_down();
    }
  } else {
    scroll_down();
  }
  MOVE((uint8_t)pos_y, (uint8_t)pos_x);
#endif
  return 0;
}

// ライン編集（半角入力版）
// 中断の場合、0を返す
uint8_t tscreenBase::editLine() {
  uint16_t basePos_x = pos_x;
  uint16_t basePos_y = pos_y;
  uint16_t ch;  // 入力文字  
  
  show_curs(true);
  for(;;) {
    ch = get_ch();
    switch(ch) {
      case KEY_CR:          // [Enter]キー
        show_curs(false);
        text = &VPEEK(basePos_x, basePos_y);
        return 1;
        break;
 
      case KEY_HOME:       // [HOMEキー] 行先頭移動
        locate(basePos_x, basePos_y);
        break;
        
      case KEY_F5:         // [F5],[CTRL_R] 画面更新
        //beep();
        refresh();  break;

      case KEY_END:        // [ENDキー] 行の右端移動
         moveLineEnd();
         break;

      case KEY_IC:         // [Insert]キー
        flgIns = !flgIns;
        break;        

      case KEY_BACKSPACE:  // [BS]キー
        if (pos_x > basePos_x) {
          movePosPrevChar();
          delete_char();
        }
        break;        

      case KEY_RIGHT:      // [→]キー
        if (pos_x < width-1) {
          movePosNextChar();
        }
        break;

      case KEY_LEFT:       // [←]キー
        if (pos_x > basePos_x) {
          movePosPrevChar();
        }
        break;

      case KEY_DC:         // [Del]キー
      case KEY_CTRL_X:
        delete_char();
        break;        
    
      case KEY_CTRL_C:   // [CTRL_C] 中断
      case KEY_ESCAPE:
        show_curs(false);
        return 0;

      default:               // その他
        if (IS_PRINT((uint8_t)ch) && (pos_x < (uint16_t)(width - 1U))) {
          Insert_char((uint8_t)ch);
        }
        break;
    }
  }
}

// 現在行の末尾に次の行を結合する
void tscreenBase::margeLine() {
  if (!screen || height < 2 || pos_y >= (uint16_t)(height - 1U))
    return;
  uint8_t* screen_end = screen + (size_t)width * height;

  uint8_t* start_adr = &VPEEK(0, pos_y);
  uint8_t* top = start_adr;
  uint16_t ln = 0;
  while (top < screen_end && *top) { ln++; top++; }

  if (ln > width)
    return;

  uint8_t* next_start_adr = &VPEEK(0, pos_y + 1U);
  uint8_t* next_top = next_start_adr;
  uint16_t next_ln = 0;
  while (next_top < screen_end && *next_top) { next_ln++; next_top++; }

  size_t avail = (top < screen_end) ? (size_t)(screen_end - top) : 0;
  if (next_ln > avail) next_ln = (uint16_t)avail;
  if (next_ln == 0) return;

  uint16_t offset = 0;
  if (ln + next_ln >= width) {
    offset = (uint16_t)(width - ln);
  }

  // 行の結合
  memmove(top, next_start_adr, next_ln);

  // 結合元のデータ消去
  if (offset > 0 && next_ln >= offset) {
    memset(next_start_adr + next_ln - offset, 0, offset);
  } else {
    memset(next_start_adr, 0, next_ln);
  }
  refresh();
}

// カーソル位置で行を分割する
void tscreenBase::splitLine() {
  if (!screen || pos_x >= width || pos_y >= height) return;
  uint8_t* screen_end = screen + (size_t)width * height;
  uint8_t* start_adr = &VPEEK(pos_x, pos_y);
  uint8_t* top = start_adr;
  uint16_t ln = 0;

  if (!*top) // 0文字分割不能
    return;

  while (top < screen_end && *top) { ln++; top++; }
  if (pos_x + ln > (uint16_t)(width - 1U))
    ln = (uint16_t)(width - pos_x);

  uint16_t insLine = (uint16_t)(ln / width + 1U);
  if (pos_y + insLine > (uint16_t)(height - 1U)) {
    return; // 分割不能
  }

  // 下の行に空白挿入
  for (uint16_t i = 0; i < insLine; i++) {
    Insert_newLine(pos_y);
  }

  // 分割行の移動
  memmove(&VPEEK(0, pos_y + 1U), start_adr, ln);

  // 移動元の消去
  memset(start_adr, 0, ln);

  refresh();
}
