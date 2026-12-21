//
// file: TPS2.cpp
// STM32duino (Arduino_Core_STM32) 対応版 PS/2インタフェース
// 修正日 2026/10/31, STM32duino公式コア対応
//                   旧libmaple GPIO/EXTI依存からArduino標準pinMode/digitalWrite/digitalRead/attachInterrupt、
//                   およびCMSIS NVIC_EnableIRQ/DisableIRQ/SetPriorityに刷新
//

#include <TPS2.h>

volatile static uint8_t _clkPin; // CLKピン
volatile static uint8_t _datPin; // DATピン
volatile static uint8_t _clkDir; // CLK入出力方向
volatile static uint8_t _datDir; // CLK入出力方向
volatile static uint8_t _bus;    // バス状態
volatile static uint8_t _err;    // 直前のAPIエラー

static uint8_t  _queue[QUEUESIZE];  // 受信バッファ
volatile static uint16_t _q_top; // バッファ取出し位置
volatile static uint16_t _q_btm; // バッファ挿入位置
volatile static uint8_t  _q_s;   // キュー操作排他セマフォ

volatile static uint8_t _flg_rs;   // 送受信モード 0:受信 1:送信

volatile static uint8_t _sendState = 0;   // ビット処理状態
volatile static uint8_t _sendData  = 0;   // 送信データ
volatile static uint8_t _sendParity = 1;  // パリティビット  
volatile static IRQn_Type _irq_num;       // 割り込みベクター番号

static IRQn_Type pinToIRQn(uint8_t pin) {
  uint32_t pin_num = STM_PIN(digitalPinToPinName(pin));
  if (pin_num == 0) return EXTI0_IRQn;
  if (pin_num == 1) return EXTI1_IRQn;
  if (pin_num == 2) return EXTI2_IRQn;
  if (pin_num == 3) return EXTI3_IRQn;
  if (pin_num == 4) return EXTI4_IRQn;
  if (pin_num <= 9) return EXTI9_5_IRQn;
  return EXTI15_10_IRQn;
}

// CLK変化割り込み許可
void TPS2::enableInterrupts() {
  NVIC_EnableIRQ(_irq_num);
}

// CLK変化割り込み禁止
void TPS2::disableInterrupts() {
  NVIC_DisableIRQ(_irq_num);
}

// 割り込み優先レベルの設定
void TPS2::setPriority(uint8_t n) {
  NVIC_SetPriority(_irq_num, n);
}

// ポート番号の設定
void TPS2::setPort(uint8_t clk, uint8_t dat) {
  _clkPin = clk; 
  _datPin = dat;
}

uint8_t TPS2::error() { return _err; }

void TPS2::begin(uint8_t clk, uint8_t dat) {
  setPort(clk, dat);
  _irq_num = pinToIRQn(_clkPin);
  
  // バスを停止状態に設定
  clkSet_Out();
  datSet_Out();
  mode_stop();
  _err = 0;
  
  clear_queue();  
  
  attachInterrupt(digitalPinToInterrupt(_clkPin), clkPinHandle, FALLING);  
  disableInterrupts();
}

void TPS2::end() {
  disableInterrupts();
  detachInterrupt(digitalPinToInterrupt(_clkPin));
}

// CLKを出力モードに設定
void TPS2::clkSet_Out() {
  pinMode(_clkPin, OUTPUT_OPEN_DRAIN);
  _clkDir = D_OUT;  
}

// CLKを入力モードに設定
void TPS2::clkSet_In() {
  pinMode(_clkPin, INPUT_PULLUP);
  _clkDir = D_IN;
}

// DATを出力モードに設定
void TPS2::datSet_Out() {
  pinMode(_datPin, OUTPUT_OPEN_DRAIN);
  _datDir = D_OUT;    
}

// DATを入力モードに設定
void TPS2::datSet_In() {
  pinMode(_datPin, INPUT_PULLUP);
  _datDir = D_IN;
}

// CLKから出力
void TPS2::Clk_Out(uint8_t val) {
  if (_clkDir == D_IN)
    clkSet_Out();    
  digitalWrite(_clkPin, val);
}

// CLKから入力
uint8_t TPS2::Clk_In() {
  if (_clkDir == D_OUT)
    clkSet_In();
  return digitalRead(_clkPin);
}

// DATから出力
void TPS2::Dat_Out(uint8_t val) {
  if (_datDir == D_IN)
    datSet_Out();    
  digitalWrite(_datPin, val);  
}

// データから入力
uint8_t TPS2::Dat_In() {
  if (_datDir == D_OUT)
    datSet_In();    
  return digitalRead(_datPin);  
}

// アイドル状態に設定
void TPS2::mode_idole(uint8_t dir){
  if (dir == D_IN) {
    clkSet_In();
    datSet_In();
  } else {
    Clk_Out(HIGH);
    Dat_Out(HIGH);    
  }
}

// 通信禁止
void TPS2::mode_stop() {
  Clk_Out(LOW);
  Dat_Out(HIGH);    
  delayMicroseconds(100);
}

// ホスト送信モード
void TPS2::mode_send() {
  Dat_Out(LOW);
  Clk_Out(HIGH); 
}

// CLKの状態変化待ち
uint8_t TPS2::wait_Clk(uint8_t val, uint32_t tm) {
  uint8_t err = 1;
  while (1) {
    if (Clk_In() == val) {
      err = 0;
      break;          
    }
    tm--;
    if (!tm)
      break;
    delayMicroseconds(1);
  }
  return err;
}

// DATの状態待ち
uint8_t TPS2::wait_Dat(uint8_t val, uint32_t tm) {
  uint8_t err = 1;
  while (1) {
    if (Dat_In() == val) {
      err = 0;
      break;          
    }
    tm--;
    if (!tm)
      break;
    delayMicroseconds(1);
  }
  _err = err;
  return err;  
}

// データ送信
uint8_t TPS2::hostSend(uint8_t data) {
  uint8_t err = 0;
  bool parity = true;

  disableInterrupts();
  mode_stop();
  mode_send();
 
  if (wait_Clk(LOW, 10000)) { err = 1; goto ERROR; }

  for (uint8_t i = 0; i < 8; i++) {
    delayMicroseconds(15);
    if (bitRead(data, i)) { parity = !parity; Dat_Out(HIGH); } else { Dat_Out(LOW); }
    if (wait_Clk(HIGH, 50)) { err = 2; goto ERROR; }
    if (wait_Clk(LOW, 50)) { err = 3; goto ERROR; }    
  }

  delayMicroseconds(15);
  if (parity) Dat_Out(HIGH); else Dat_Out(LOW);
  if (wait_Clk(HIGH, 50)) { err = 4; goto ERROR; }
  if (wait_Clk(LOW, 50)) { err = 6; goto ERROR; }    

  delayMicroseconds(15);
  Dat_Out(HIGH);
    
  if (wait_Dat(LOW, 50)) { err = 7; goto ERROR; }
  if (wait_Clk(LOW, 50)) { err = 8; goto ERROR; }
  
  if (wait_Dat(HIGH, 50)) { err = 9; goto ERROR; }
  if (wait_Clk(HIGH, 50)) { err = 10; goto ERROR; }

ERROR:
  mode_idole(D_IN);
  enableInterrupts();
  return err;  
}

uint8_t TPS2::rcev(uint8_t* rcv) {
  uint8_t err = 1;
  uint16_t tm = 1500;

  do {
    if (available()) {
      *rcv = dequeue();
      err = 0;
      break;
    }
    delayMicroseconds(1);
    tm--;
  } while (tm);
  return err;
}

uint8_t TPS2::HostRcev(uint8_t* rcv) {
  uint8_t data = 0;
  bool parity = true;
  uint8_t err = 0;

  disableInterrupts();

  if (wait_Clk(LOW, 1000)) { err = 1; goto ERROR; }    
  if (wait_Dat(LOW, 1)) { err = 2; goto ERROR; }
  if (wait_Clk(HIGH, 50)) { err = 3; goto ERROR; }      

  for (uint8_t i = 0; i < 8; i++) {
    if (wait_Clk(LOW, 50)) { err = 4; goto ERROR; }
    if (Dat_In()) { parity = !parity; data |= (1 << i); }
    if (wait_Clk(HIGH, 50)) { err = 5; goto ERROR; }
  }

  if (wait_Clk(LOW, 50)) { err = 6; goto ERROR; }
  if (Dat_In() != parity) { err = 7; goto ERROR; }
  if (wait_Clk(HIGH, 50)) { err = 8; goto ERROR; }

  if (wait_Clk(LOW, 50)) { err = 9; goto ERROR; }    
  if (wait_Dat(HIGH, 1)) { err = 10; goto ERROR; }
  if (wait_Clk(HIGH, 50)) { err = 11; goto ERROR; }      

ERROR:
  enableInterrupts();
  *rcv = data;
  return err;
}

uint8_t TPS2::response(uint8_t *rcv) {
  uint8_t tm = 250;
  uint8_t err = 0;
  while (1) {
    err = HostRcev(rcv);
    if (!err) break;          
    tm--;
    if (!tm) break;
  }
  return err;  
}

uint8_t TPS2::send(uint8_t data) {
  _sendData = data;
  _flg_rs = 1;
  _sendState = 0;
  
  disableInterrupts();
  mode_stop();
  mode_send();
  clkSet_In();
  
  enableInterrupts();
  uint32_t startMs = millis();
  while (_flg_rs) {
    if ((uint32_t)(millis() - startMs) >= 200UL) {
      // キーボード未接続・抜去時の永久停止を防止
      _err = 0xFF;
      _flg_rs = 0;
      _sendState = 0;
      break;
    }
  }

  disableInterrupts();
  mode_idole(D_IN);
  enableInterrupts();
  return _err;  
}

void TPS2::clkPinHandleSend() {
  if (Clk_In()) {
    return;
  }

  _sendState++;
  if (_sendState >= 1 && _sendState <= 8) {
    delayMicroseconds(15);
    if (_sendData & 1) {
      Dat_Out(HIGH);
      _sendParity++;
    } else {
      Dat_Out(LOW);
    }
    _sendData >>= 1;
    return;
  } else if (_sendState == 9) {
    delayMicroseconds(15);
    Dat_Out(_sendParity & 1);
    return;
  } else if (_sendState == 10) {
    delayMicroseconds(15);
    Dat_Out(HIGH); 
    return;
  } else if (_sendState == 11) {
    _sendParity = 1;
    _sendState = 0;
    _flg_rs = 0;
    return;
  } else {
    _err = _sendState;
    _sendParity = 1;
    _sendState = 0;
    _flg_rs = 0;
    return;
  }
}

void TPS2::clkPinHandle() {
  volatile static uint8_t state = 0;
  volatile static uint8_t data = 0;
  volatile static uint8_t parity = 1;

  if (_flg_rs) {
    clkPinHandleSend();
    return;
  }

  if (Clk_In()) {
    return;
  }
  
  state++;
  if (state == 1) {	
    if (Dat_In()) {
      _err = state;
      state = 0; data = 0; parity = 1;
      return;
    }
  } else if (state >= 2 && state <= 9) {
    data >>= 1;
    if (Dat_In()) {
      data |= 0x80;
      parity++;
    }	   
  } else if (state == 10) {
    if (Dat_In()) {
      if (!(parity & 0x01)) {
        _err = state;
        state = 0; data = 0; parity = 1;
        return;
      }
    } else {
      if (parity & 0x01) {
        _err = state;
        state = 0; data = 0; parity = 1;
        return;
      }
    }
  } else if (state == 11) {
    if (!Dat_In()) {
      _err = state;
      state = 0; data = 0; parity = 1;
      return;
    }
    enqueue(data);
    state = 0; data = 0; parity = 1;
    return;
  } else {
    _err = state;
    state = 0; data = 0; parity = 1;
    return;
  }
}

void TPS2::clear_queue() {
  _q_s = 1;
  _q_top = 0;
  _q_btm = 0;
  _q_s = 0;
}

uint8_t TPS2::enqueue(uint8_t data) {
  _q_s = 1;
  uint16_t n = (uint16_t)((_q_top + 1U) % QUEUESIZE);
  uint8_t rc = 0;
  if (n != _q_btm) {
    _queue[_q_top] = data;
    _q_top = n;
  } else {
    rc = 1;
  }
  _q_s = 0;
  return rc;
}

uint8_t TPS2::dequeue() {
  _q_s = 1;
  uint16_t val = 0;

  if (_q_top != _q_btm) {
    val = _queue[_q_btm];
    _q_btm = (_q_btm + 1) % QUEUESIZE;
  }
  _q_s = 0;
  return val;	
}

uint8_t TPS2::available() {
  _q_s = 1;
  uint8_t d = (_q_top != _q_btm) ? 1 : 0; 
  _q_s = 0; 
  return d;
}

inline void TPS2::q_s() { while(_q_s); }
