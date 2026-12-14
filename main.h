//parameter
uint32_t gPARAM_fcnt_100ms;
uint32_t gPARAM_fcnt_1s;
volatile uint32_t gPARAM_actflag;   // [fix] volatile：ISR 與主迴圈共用

// [tx power] begin() 之後讀回的 OCP 設定值（mA）。預期為 RF_OCP_MA (140)。
//   0 = setCurrentLimit() 失敗；明顯小於 140（例如 RadioLib 留下的 60）表示
//   OCP 沒設成功，實際發射功率會低於 RF_TX_POWER_DBM 的設定。開機時會在 LCD 示警。
uint16_t gPARAM_rf_ocp_ma = 0;

// ---------------------------------------------------------------------------
// [beacon sync] 微秒級的網路時間錨點
// ---------------------------------------------------------------------------
// 為什麼要另外弄一套：gPARAM_fcnt_100ms 的解析度就是 100 ms 一跳，而 beacon 的
//   系統性偏移只有 45 ms——比一跳還小，根本沒辦法用那個計數器表達。要補償就只能
//   去動 100 ms timer 的相位（取消再重設），但那等於把整個系統時鐘的來源拿掉重接，
//   萬一重設失敗時鐘就停了，風險不值得。
//
// 所以改成「不動既有時鐘，另外記一個錨點」：記住某一個已知的 master 時刻，以及
//   它對應的本地硬體計時器讀值。之後任何需要優於 100 ms 精度的地方（TDMA 時槽）
//   都從這個錨點推算，精度由 time_us_64() 決定而不是 timer 相位。
//   既有的 gPARAM_fcnt_100ms / Ary_currentTime 行為完全不變，顯示和既有邏輯不受影響。
volatile uint64_t gPARAM_rx_us = 0;          // DIO1 RxDone 當下的 time_us_64()（ISR 寫入）
volatile uint64_t gPARAM_net_anchor_us = 0;  // 錨點：本地時間
volatile uint32_t gPARAM_net_anchor_ms = 0;  // 錨點：對應的 master 當日毫秒數（已含偏移補償）
volatile uint8_t  gPARAM_net_valid = 0;      // 0 = 還沒收過 beacon，網路時間不可用

uint32_t gVAR_btn_u=0;
uint32_t gVAR_btn_d=0;

uint8_t gVAR_RLY = 0;
uint8_t gVAR_IO = 0;
uint8_t gVAR_ADC0 = 0;

uint8_t gCTRL_SCH_EN = 1;   // 排程開關：1 = 啟用（開機預設，與原本行為相同）、0 = 停用。由 host 經 0x78 addr 0 切換

//volatile bool timer_fired = false;
uint8_t gPARAM_UR1RX_buf[32];
uint8_t gPARAM_UR1RX_buf_lat[32];
uint8_t gPARAM_UR1RX_buf_cnt;
uint8_t gPARAM_UR1RX_buf_leng;
uint8_t gPARAM_UR1RX_buf_ptr;

uint8_t gPARAM_UR1TX_buf[32];

//
int16_t sht_error;

int32_t temp_raw;
uint32_t humi_raw;

//radio
uint8_t gPARAM_RFTX_buf[32];
uint8_t gPARAM_RFRX_buf[32];

uint8_t gPARAM_RFTX_leng;

//
uint8_t gPARAM_MIN10;
uint8_t gPARAM_HOUR;
uint8_t gSCH_RLY[24*4];
//uint8_t gSCH_RLY0[24];