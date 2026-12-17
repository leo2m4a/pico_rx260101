#ifndef GLOBAL_DEF_ISR_SAFE_H
#define GLOBAL_DEF_ISR_SAFE_H
#include <stdint.h>
#include "hardware/sync.h"

// [fix] ISR 與主迴圈共用變數的保護
// gPARAM_actflag 會被 timer ISR 設旗標、被主迴圈清旗標。
// `x |= m` / `x &= ~m` 是「讀 → 改 → 寫」三步，主迴圈做到一半被 ISR 打斷，
// ISR 剛設的旗標就會被主迴圈寫回的舊值蓋掉（掉旗標）。
// RP2040 的 Cortex-M0+ 沒有 LDREX/STREX，所以用「短暫關中斷」保證原子性。
// 一律用下面兩個函式改旗標（ISR 內呼叫也安全）。
extern volatile uint32_t gPARAM_actflag;

static inline void actflag_set(uint32_t m)
{
  uint32_t s = save_and_disable_interrupts();
  gPARAM_actflag |= m;
  restore_interrupts(s);
}

static inline void actflag_clr(uint32_t m)
{
  uint32_t s = save_and_disable_interrupts();
  gPARAM_actflag &= ~m;
  restore_interrupts(s);
}
#endif

// 韌體版號：開機時顯示在 LCD，用來確認新程式真的燒進去了。每次改完程式請加一號。
//
// [格式] 開頭一個字母（m = master、s = slave），後面三碼是**十六進位**流水號。
//   所以遞增順序是 ... 008, 009, 00a, 00b ... 00e, 00f, 010, 011 ...
//   也就是 00f 的下一版是 010（不是 00a 跳到 010，也不是 019 跳到 020）。
//   到目前為止用到的數字都只有 0-9，所以舊版號當成十六進位讀是一樣的值，
//   不需要回頭重編。
//   選十六進位是因為 LCD 上只有三格可用，十六進位每格的資訊量比較大：
//   三碼十進位到 999 就滿了，十六進位可以到 fff（4095 版）。
#define FW_VERSION "s015"

// ---------------------------------------------------------------------------
// [beacon sync] beacon 對時的系統性偏移補償
// ---------------------------------------------------------------------------
// master 是在「整秒的開頭」把 beacon 送出去的，slave 則是在「收完整包之後」才對時。
// 中間隔著一整個封包的空中時間。原本的程式把 gPARAM_fcnt_100ms 直接歸零，等於把
// 「收完的那一刻」當成整秒的開頭，所以 slave 的時鐘固定比 master 慢這麼多。
//
// 重點是這是「系統性偏移」而不是抖動——每次都差一樣多，所以可以直接扣掉。
//
// 數值怎麼算的（目前參數：SF7 / BW125 / CR 4-5 / preamble 8 / CRC on、beacon 12 bytes）：
//   符號時間  Tsym = 2^SF / BW = 128 / 125000 = 1.024 ms
//   前導碼    (8 + 4.25) x 1.024                        = 12.54 ms
//   酬載符號  8 + ceil((8*12 - 4*7 + 28 + 16) / (4*7)) * 5 = 28 symbols
//   酬載      28 x 1.024                                = 28.67 ms
//   空中時間  合計                                      = 41.22 ms
//   再加上 slave 這端從 DIO1 中斷到時間戳記的延遲，約 1 ms 以內
//   -> 取 45 ms，留一點餘量給實測微調
//
// 要改這個值的時機：beacon 封包長度變了、SF / BW / CR / preamble 長度變了。
// 換算公式：payload_symbols = 8 + ceil((8*PL - 4*SF + 28 + 16*CRC - 20*IH) / (4*(SF-2*DE))) * (CR+4)
//           airtime_ms      = (preamble + 4.25 + payload_symbols) * 2^SF / BW * 1000
//
// 怎麼實際校準：master 和 slave 都接上示波器或邏輯分析儀看 DIO1，量 master 開始發射
// 到 slave DIO1 拉起的時間差；或者讓兩邊各拉一支 GPIO 在整秒翻轉，直接比相位。
//
// 設 0 就是回到原本未補償的行為。
#define BEACON_SYNC_OFFSET_MS 45

// ---------------------------------------------------------------------------
// [rf] 發射相關設定
// ---------------------------------------------------------------------------
// 發射功率（dBm）。SX1262 可設範圍 -9 .. +22。master / slave 不必相同。
//
// 注意：920-925 MHz 在台灣屬「低功率射頻電機」，實際允許的上限依 NCC
//   低功率射頻器材技術規範（LP0002）為準；而且天線增益要計入 EIRP，
//   模組的輸出功率不等於實際輻射功率。調高之前請先確認法規上限。
#define RF_TX_POWER_DBM 20

// OCP（過電流保護）上限，單位 mA。SX1262 的裝置預設是 140 mA。
//
// 為什麼要自己設：RadioLib 的 SX126x::begin() 會寫入 setCurrentLimit(60.0)，
//   把 OCP 壓到 60 mA；而 SX126x::setOutputPower() 的流程是
//   「讀出目前 OCP → 呼叫 SetPaConfig → 把剛才讀到的值寫回」，
//   所以 SetPaConfig 本來會把 OCP 回復成裝置預設 140 mA，卻又被那個 60 蓋回去。
//   SX1262 在 +22 dBm 時的典型總消耗電流是 118 mA（Semtech AN1200.37, 3.3 V），
//   PA 電流被掐在 60 mA 的話，實際輸出就達不到設定的功率。
//   因此必須在 begin() 之後呼叫 setCurrentLimit(RF_OCP_MA) 設回來。
//   設好之後再呼叫 setOutputPower() 也會維持此值（因為它是讀了再寫回）。
//
// 調高 OCP 等於允許更大的 TX 突波電流（約 100 mA 以上，持續一個封包的
//   airtime，SF7/BW125 下 12-20 bytes 約 41-57 ms）。USB 供電沒問題，
//   電池或較弱的 LDO 要確認不會掉壓重開。
#define RF_OCP_MA 140.0f

// SPI Defines
// We are going to use SPI 0, and allocate it to the following GPIO pins
// Pins can be changed, see the GPIO function select table in the datasheet for information on GPIO assignments
#define SPI_PORT spi1
#define PIN_MISO 12
#define PIN_CS   13
#define PIN_SCK  10
#define PIN_MOSI 11

// I2C defines
// This example will use I2C0 on GPIO8 (SDA) and GPIO9 (SCL) running at 400KHz.
// Pins can be changed, see the GPIO function select table in the datasheet for information on GPIO assignments
#define I2C_PORT i2c1
#define I2C_SDA 6
#define I2C_SCL 7

// UART defines
// By default the stdout UART is `uart0`, so we will use the second one
#define UART_ID uart1
#define BAUD_RATE 115200

// Use pins 4 and 5 for UART1
// Pins can be changed, see the GPIO function select table in the datasheet for information on GPIO assignments
#define UART_TX_PIN 8
#define UART_RX_PIN 9

#define UART_EXT 21
// NSS pin
#define RADIO_CS_PIN 3
// DIO1 pin (中斷引腳)
#define RADIO_DIO1_PIN 20
// Reset pin
#define RADIO_RST_PIN 15
// Busy pin
#define RADIO_BUSY_PIN 2

//------ADC
// 分壓電阻配置 (單位: MΩ)
#define VOLTAGE_R1 1.5  // 下電阻 (連接 GND)
#define VOLTAGE_R2 1.0  // 上電阻 (連接外部電壓)
//------
#define PARAM_SID 0x84
// 電壓校正係數 (根據實際測量調整)
// 計算方法: 校正係數 = 實際電壓 / 顯示電壓
// 例如: 實際 3.5V 顯示為 3.37V，則 校正係數 = 3.5 / 3.37 = 1.0386
#define VOLTAGE_CALIBRATION 1.0386  // 預設校正係數

//#define GPIO_BTN_U_PIN 18
#define GPIO_BTN_D_PIN 19

#define GPIO_K0_PIN 28

#define CMD_ECHO 0x55
#define RSP_ECHO 0xaa

#define CMD_SLVWR 0x78
#define RSP_SLVWR 0x89

#define SC_BCN 0
#define SC_PING 0xaa
#define SC_READ 0x35
#define SC_WRITE 0x11

#define VAL_SCH_EN  0x1e
#define VAL_SCH_DIS 0xf1
#define VAL_PWD0 0x16
#define VAL_PWD1 0x08

typedef struct {
    uint8_t temp_h;
    uint8_t temp_l;
    uint8_t humi_h;
    uint8_t humi_l;
    uint8_t adc0_h;
    uint8_t adc0_l;
    uint8_t ds0_h;
    uint8_t ds0_l;
} __attribute__((packed)) SensorData;  // 總共 6 bytes


typedef struct {
    uint8_t hour;
    uint8_t min;
    uint8_t sec;
} __attribute__((packed)) TimeData;  // 總共 4 bytes

// 感測器資料結構（使用 packed 避免記憶體對齊問題）
typedef struct {
    uint8_t hdr;
    uint8_t length;
    uint8_t mid;
    uint8_t sid;
    uint8_t sec;
    uint8_t data5;//ofs0
    uint8_t data6;
    uint8_t data7;
    uint8_t data8;//ofs3
    uint8_t data9;//ofs4
    uint8_t data10;
    uint8_t data11;
    uint8_t data12;//ofs7
    uint8_t data13;
    uint16_t checksum;       // CRC-16 校驗碼 (2 bytes)
} __attribute__((packed)) RspData;  // 總共 14 bytes