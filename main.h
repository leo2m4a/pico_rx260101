//parameter
uint32_t gPARAM_fcnt_100ms;
uint32_t gPARAM_fcnt_1s;
volatile uint32_t gPARAM_actflag;   // [fix] volatile：ISR 與主迴圈共用

// [tx power] begin() 之後讀回的 OCP 設定值（mA）。預期為 RF_OCP_MA (140)。
//   0 = setCurrentLimit() 失敗；明顯小於 140（例如 RadioLib 留下的 60）表示
//   OCP 沒設成功，實際發射功率會低於 RF_TX_POWER_DBM 的設定。開機時會在 LCD 示警。
uint16_t gPARAM_rf_ocp_ma = 0;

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