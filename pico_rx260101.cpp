#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "hardware/adc.h"
#include "hardware/i2c.h"
#include "hardware/timer.h"
#include "hardware/uart.h"
#include "PicoHal.h"
#include <RadioLib.h>
#include <usr_lib/i2c_lcd.h>
#include "usr_lib/sht40/sht4x.h"
#include "usr_lib/sht40/sensirion_i2c_hal.h"

// [auto-detect] SHT40 是否在線上。開機偵測一次；不在線上時，每次量測前會再試一次，
//               所以感測器之後才接上也會被抓到。
static bool gSHT_present = false;
// SHT40 沒接時回報的原始值：0xFFFF 換算是 130 °C / 119 %RH，超出 SHT40 的量測範圍，
// host 看到就知道不是真的讀值。
#define SHT_RAW_ABSENT 0xff

#include "global_def.h"
#include "main.h"
#include "slv_rf_cmd_proc.h"
#include "cfg_flash.h"

#include "onewire_library/onewire_library.h"    // onewire library functions
#include "ow_rom.h"             // onewire ROM command codes
#include "ds18b20.h"            // ds18b20 function codes
//#define _LCD_DEBUG_SENSOR
// 分壓電阻配置 (單位: MΩ)
#define VOLTAGE_R1 1.5  // 下電阻 (連接 GND)
#define VOLTAGE_R2 1.0  // 上電阻 (連接外部電壓)

// 電壓校正係數 (根據實際測量調整)
// 計算方法: 校正係數 = 實際電壓 / 顯示電壓
// 例如: 實際 3.5V 顯示為 3.37V，則 校正係數 = 3.5 / 3.37 = 1.0386
#define VOLTAGE_CALIBRATION 1.0386  // 預設校正係數
//5.713649 /4096
//1.429 /1024
#define _EN_ADC
#define _EN_DS
// rf_state: 0 = 接收中, 1 = 發射中（transmit() 進行中）
// [fix] 加 volatile：主迴圈寫、ISR 讀
volatile uint8_t rf_state = 0;
//ds
OW ow;
// 全域變數宣告
PicoHal* hal = nullptr;
Module* module = nullptr;
SX1262* radio = nullptr;

// 中斷標誌
volatile bool receivedFlag = false;

//
TimeData Ary_currentTime = {0, 0, 0};
TimeData Ary_receiveTime = {0, 0, 0};
SensorData Ary_sensor;

//
uint8_t sub_min_div10(unsigned char );
uint32_t slv_nettime_ms(void);
int32_t  slv_nettime_err_ms(void);
// 中斷服務程式
void irqRadio(uint gpio, uint32_t events) {
    // 檢查是否為 DIO1 引腳中斷
    if (gpio == RADIO_DIO1_PIN) {
        if(rf_state == 0)
        {
// [beacon sync] 在 ISR 裡取時間戳記，而不是等主迴圈處理到才取。
//   DIO1 拉起的那一刻就是「收完整包」的時刻，這裡取到的是最準的；
//   等進到主迴圈再取，就會把主迴圈當下在忙什麼（LCD、DS18B20…）的延遲
//   全部算進對時誤差，那個是會變動的抖動，補償不掉。
gPARAM_rx_us = time_us_64();
receivedFlag = true;
        }
        else
        {
            // TxDone：只做標記。不要在 ISR 裡呼叫 radio->startReceive() 等 SPI 操作，
            // transmit() 正在主迴圈裡輪詢 DIO1；切回 RX 由主迴圈在 transmit() 之後做。
            rf_state = 0;
        }
        
    }
}
//
// 讀 DS18B20。回傳值（高位元組, 低位元組）：
//   實際溫度 : 16 位元有號數，單位 1/16 °C（例如 0x01BD = 27.8 °C）
//   0xDEAD   : 匯流排上沒有感測器（自動偵測，見下）
//   0xAA55   : 有感測器，但轉換逾時
void sub_poll_ds(unsigned char *dsh,unsigned char *dsl)
{
    // [auto-detect] 1-Wire 的 reset 之後，有裝置在線上就會回一個 presence 脈衝（把線拉低）。
    //   ow_reset() 回傳 false = 沒有任何裝置回應 → 這塊板子沒接 DS18B20，直接回報 0xDEAD，
    //   不做轉換也不等待。每次量測都會重新偵測，所以感測器之後接上或拔掉都會反映出來。
    if(!ow_reset (&ow))
    {
        *(dsh+0) = 0xde;
        *(dsl+0) = 0xad;
        return;
    }
    ow_send (&ow, OW_SKIP_ROM);
    ow_send (&ow, DS18B20_CONVERT_T);
    int tmro=0;
    
    while((tmro < 100)&&(ow_read(&ow) == 0)){
      sleep_ms(10);tmro++;
      }
       
      if(tmro < 100)
      {
    ow_reset (&ow);
    ow_send (&ow, OW_SKIP_ROM);
    ow_send (&ow, DS18B20_READ_SCRATCHPAD);
    
    *(dsl+0) = ow_read(&ow) ;//low
    *(dsh+0) = ow_read(&ow);
      }
      else{
        *(dsl+0) = 0x55;
        *(dsh+0) = 0xaa;
      }  
}
int64_t alarm_callback(alarm_id_t id, void *user_data) {
    // Put your timeout handler code in here
    return 0;
}

bool repeating_timer_callback(__unused struct repeating_timer *t) {
//    printf("Repeat at %lld\n", time_us_64());

    if(gPARAM_fcnt_100ms >= 9)
    {
      gPARAM_fcnt_100ms=0;
      
      if(gPARAM_fcnt_1s >= 59)
      {gPARAM_fcnt_1s = 0;
         //sub_updtime(0x8,0,0,0,)
         if(Ary_currentTime.min >=59)
         {  
            Ary_currentTime.min = 0;
            if(Ary_currentTime.hour >=23)
            {Ary_currentTime.hour = 0;}
            else
            {Ary_currentTime.hour++;}
         }
         else
         {  
           Ary_currentTime.min ++;
         }
      }
      else
      {gPARAM_fcnt_1s++;}
      
      //if(gPARAM_fcnt_1s == 10)
      {
        gPARAM_HOUR = Ary_currentTime.hour;
        gPARAM_MIN10 = sub_min_div10(Ary_currentTime.min);
        actflag_set(0x80);//relay
      }
    Ary_currentTime.sec = gPARAM_fcnt_1s;
    
      actflag_set(0x1);  
      if(gPARAM_fcnt_1s % 10 == 1)
      {
        actflag_set(0x10);
      }
      else if(gPARAM_fcnt_1s % 30 == 6)
      {
        actflag_set(0x20);
      }
    }  
    else
    {gPARAM_fcnt_100ms++;}

    return true;
}

void param_init(void)
{
    int i;
    gPARAM_fcnt_100ms = 0;
    gPARAM_fcnt_1s = 0;
    gPARAM_actflag = 0;
    for(i=0;i<32;i++)
    {
      gPARAM_UR1TX_buf[i]=0;
      gPARAM_UR1RX_buf[i]=0;
      gPARAM_RFTX_buf[i]=0;
      gPARAM_RFRX_buf[i]=0;
    }
    
    for(i=0;i<6;i++)
    {
      gSCH_RLY[i] = 0xff;gSCH_RLY[i+24] = 0xff;gSCH_RLY[i+48] = 0xff;gSCH_RLY[i+72] = 0xff;
    }    
    for(i=6;i<17;i++)
    {
      gSCH_RLY[i] = 0;gSCH_RLY[i+24] = 0;gSCH_RLY[i+48] = 0;gSCH_RLY[i+72] = 0;
    }    
    // [fix] 原本是 i<23，第 23 時（gSCH_RLY[23]）沒設到、停在 0，和 17–22 時不一致
    for(i=17;i<24;i++)
    {
      gSCH_RLY[i] = 0xff;gSCH_RLY[i+24] = 0xff;gSCH_RLY[i+48] = 0xff;gSCH_RLY[i+72] = 0xff;
    }    

}

void system_init(void)
{
    // Add your system initialisation code here

}
// [beacon sync] 目前的網路時間，單位是「當日毫秒數」（0 .. 86399999）。
//   精度不受 100 ms timer 限制：從 beacon 建立的錨點用硬體計時器往前推算。
//   這是將來 TDMA 算時槽要用的東西——時槽編號 = slv_nettime_ms() / 時槽長度。
//   gPARAM_net_valid 為 0（還沒收過 beacon）時回傳 0，呼叫端要自己先檢查。
//
//   誤差來源只剩三項，而且都比原本的 45 ms 小一個數量級：
//     1. BEACON_SYNC_OFFSET_MS estimate 與實際空中時間的差（可實測校準）
//     2. master 從整秒到真的開始發射之間的延遲（主迴圈處理時間）
//     3. 上次對時之後累積的時鐘漂移：20 秒的 beacon 間隔、雙邊各 ±30 ppm
//        最差約 1.2 ms（見 slv_nettime_err_ms()）
uint32_t slv_nettime_ms(void)
{
    uint64_t anchor_us;
    uint32_t anchor_ms;

    if (gPARAM_net_valid == 0) { return 0; }

    // 64 位元在 Cortex-M0+ 上不是單一指令讀寫，錨點又可能在中斷裡被更新，
    // 所以讀的時候要關中斷，避免讀到寫到一半的值。
    uint32_t irq_s = save_and_disable_interrupts();
    anchor_us = gPARAM_net_anchor_us;
    anchor_ms = gPARAM_net_anchor_ms;
    restore_interrupts(irq_s);

    uint64_t el_ms = (time_us_64() - anchor_us) / 1000u;
    return (uint32_t)((anchor_ms + el_ms) % 86400000u);
}

// [beacon sync] 目前網路時間的誤差上界（ms），由「距離上次對時多久」乘上時鐘漂移算出。
//   用途：TDMA 的保護時間要大於這個值，否則可能發到隔壁時槽去。
//   回傳 -1 表示還沒對過時，網路時間不可用。
//   NET_DRIFT_PPM 取雙邊各 ±30 ppm 的最差情況 60 ppm；RP2040 板上的晶振規格
//   通常是 ±30 ppm，若實測過可以改小。
#define NET_DRIFT_PPM 60
int32_t slv_nettime_err_ms(void)
{
    uint64_t anchor_us;

    if (gPARAM_net_valid == 0) { return -1; }

    uint32_t irq_s = save_and_disable_interrupts();
    anchor_us = gPARAM_net_anchor_us;
    restore_interrupts(irq_s);

    uint64_t since_ms = (time_us_64() - anchor_us) / 1000u;
    return (int32_t)((since_ms * NET_DRIFT_PPM) / 1000000u);
}

uint8_t sub_min_div10(unsigned char min_val)
{
       if(min_val>=50)  {return 5;}
  else if(min_val>=40)  {return 4;}
  else if(min_val>=30)  {return 3;}
  else if(min_val>=20)  {return 2;}
  else if(min_val>=10)  {return 1;}
  else                  {return 0;}

}

uint8_t sub_updtime(uint8_t mode,uint8_t hour,uint8_t min,uint8_t sec,TimeData * target_time)
{
  uint8_t mode_temp;
  uint8_t ret=0;
  
  mode_temp = mode;
  if((mode_temp & 0x4)==0x4)
  {
    mode_temp &= ~0x4;
    target_time->hour = hour;
  }
  if((mode_temp & 0x2)==0x2)
  {
    mode_temp &= ~0x2;
    target_time->min = min;
  }
  if((mode_temp & 0x1)==0x1)
  {
    mode_temp &= ~0x1;
    target_time->sec = sec;
  }
  if((mode_temp & 0x8)==0x8)
  {
    mode_temp &= ~0x8;
    if(target_time->sec == 59)
    {
      target_time->sec =0 ;
      ret !=  0x1;
      if(target_time->min == 59)
      {
        target_time->min = 0;
        ret |=  0x2;
        if(target_time->hour == 23)
      {
        target_time->hour = 0;
        ret |=  0x4;
      }
      else
      {target_time->min++;}
      }
      else
      {target_time->min++;}
    }
    else
    {
      target_time->sec++;
    }
  }
  
return ret;
}
int main()
{

    //add_alarm_in_ms(2000, alarm_callback, NULL, false);
    struct repeating_timer timer;
    const uint LED_PIN = PICO_DEFAULT_LED_PIN;
    int state;
    uint8_t ret=0;
    uint8_t u8temp1;
    unsigned char ds_temp_h,ds_temp_l;
    
    RspData rsp_data;
    
    stdio_init_all();

//ds18b20

    PIO pio = pio0;
    uint gpio_ds =16;

    uint offset;
#ifdef _EN_DS    
    offset = pio_add_program(pio,&onewire_program);
    
   
    ow_init(&ow,pio,offset,gpio_ds);
    // [auto-detect] 開啟內部弱上拉：沒接感測器時讓資料線穩定在高電位，偵測才不會誤判。
    //   這只是輔助，接了 DS18B20 仍然需要外接約 4.7 kΩ 的上拉電阻。
    gpio_pull_up(gpio_ds);
    
    sub_poll_ds(&ds_temp_h,&ds_temp_l);
//    ow_reset (&ow);
//    ow_send (&ow, OW_SKIP_ROM);
//    ow_send (&ow, DS18B20_CONVERT_T);
//    int tmro=0;
//    
//    while((tmro < 50)&&(ow_read(&ow) == 0)){
//      sleep_ms(10);tmro++;
//      }
//       
//      if(tmro < 50)
//      {
//    ow_reset (&ow);
//    ow_send (&ow, OW_SKIP_ROM);
//    ow_send (&ow, DS18B20_READ_SCRATCHPAD);
//    
//    ds_temp_l = ow_read(&ow) ;
//    ds_temp_h = ow_read(&ow);
//      }
//      else{
//        ds_temp_h = 0x55;
//        ds_temp_l = 0xaa;
//      }
#else
        ds_temp_h = 0xde;
        ds_temp_l = 0xad;
#endif
    //K0
    gpio_init(GPIO_K0_PIN);
    gpio_set_dir(GPIO_K0_PIN, GPIO_OUT);
    gpio_put(GPIO_K0_PIN, 0);
    // SPI initialisation. This example will use SPI at 1MHz.
    spi_init(SPI_PORT, 1000*1000);
    gpio_set_function(PIN_MISO, GPIO_FUNC_SPI);
    gpio_set_function(PIN_CS,   GPIO_FUNC_SIO);
    gpio_set_function(PIN_SCK,  GPIO_FUNC_SPI);
    gpio_set_function(PIN_MOSI, GPIO_FUNC_SPI);
    
    // Chip select is active-low, so we'll initialise it to a driven-high state
    gpio_set_dir(PIN_CS, GPIO_OUT);
    gpio_put(PIN_CS, 1);
    
    // 設定 GPIO 中斷 for radio
    gpio_set_irq_enabled_with_callback(RADIO_DIO1_PIN, GPIO_IRQ_EDGE_RISE, true, &irqRadio);
    
    // Create a new instance of the Pico HAL
    // SPI0, MISO 16, MOSI 19, SCK 18
    hal = new PicoHal(spi1, PIN_MISO, PIN_MOSI, PIN_SCK, 1000 * 1000);
    // Create a new instance of the radio module
    // NSS 17, DIO1 15, RST 21, BUSY 6
    module = new Module(hal, RADIO_CS_PIN, RADIO_DIO1_PIN, RADIO_RST_PIN,RADIO_BUSY_PIN);
    // Create a new instance of the SX1262 radio
    radio = new SX1262(module);
    // 922.5 MHz：台灣 LoRa 免執照頻段 920–925 MHz 的中間。master / slave 必須相同。
    state = radio->begin(922.5,125.0,7,5,0x12,RF_TX_POWER_DBM);
    if (state != RADIOLIB_ERR_NONE) {
        //printf("Failed to initialize radio, code %d\n", state);
        while (true);
    }
    // [tx power] 必須在 begin() 之後把 OCP 設回 SX1262 的裝置預設值，否則 PA 電流
    //            被 RadioLib 壓在 60 mA，實際輸出達不到 RF_TX_POWER_DBM 設定的功率。
    //            詳細原因見 global_def.h 的 RF_OCP_MA 註解。
    state = radio->setCurrentLimit(RF_OCP_MA);
    if (state != RADIOLIB_ERR_NONE) {
        gPARAM_rf_ocp_ma = 0;          // 設定失敗
    } else {
        // 讀回暫存器確認真的寫進去了（getCurrentLimit() 是讀 OCP 暫存器再換算）
        gPARAM_rf_ocp_ma = (uint16_t)(radio->getCurrentLimit() + 0.5f);
    }
    state = radio->startReceive();
    // For more examples of SPI use see https://github.com/raspberrypi/pico-examples/tree/master/spi

    // I2C Initialisation. Using it at 400Khz.
    i2c_init(I2C_PORT, 400*1000);
    
    gpio_set_function(I2C_SDA, GPIO_FUNC_I2C);
    gpio_set_function(I2C_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(I2C_SDA);
    gpio_pull_up(I2C_SCL);
    // For more examples of I2C use see https://github.com/raspberrypi/pico-examples/tree/master/i2c
    sensirion_i2c_hal_init();
    // Initialize the SHT40 sensor
    // [auto-detect] 原本初始化或偵測失敗就停在 while(1)，SHT40 沒接整塊板子開不了機。
    //               現在只記下「不在線上」，其他功能（LCD、RF、DS18B20、relay）照常運作。
    gSHT_present = (sht4x_init(SHT4X_I2C_ADDR_44) == 0) && (sht4x_probe() == 0);
    if (!gSHT_present) {
        printf("SHT40 sensor not found\n");
        Ary_sensor.temp_h = SHT_RAW_ABSENT;
        Ary_sensor.temp_l = SHT_RAW_ABSENT;
        Ary_sensor.humi_h = SHT_RAW_ABSENT;
        Ary_sensor.humi_l = SHT_RAW_ABSENT;
    }

    // Timer example code - This example fires off the callback after 2000ms
    //add_alarm_in_ms(2000, alarm_callback, NULL, false);
    
    // [timer] 負數 = 每 100 ms 固定觸發（對齊絕對時間，晚了下一拍會補回）。
    //         正數是「上一次 callback 結束後再等 100 ms」，每一拍的延遲都會累積，時鐘會越走越慢。
    add_repeating_timer_ms(-100, repeating_timer_callback, NULL, &timer);
    // For more examples of timer use see https://github.com/raspberrypi/pico-examples/tree/master/timer

    // Set up our UART
    uart_init(UART_ID, BAUD_RATE);
    // Set the TX and RX pins by using the function select on the GPIO
    // Set datasheet for more information on function select
    gpio_set_function(UART_TX_PIN, GPIO_FUNC_UART);
    gpio_set_function(UART_RX_PIN, GPIO_FUNC_UART);
    
    // Use some the various UART functions to send out data
    // In a default system, printf will also output via the default UART
    
    // Send out a string, with CR/LF conversions
    uart_puts(UART_ID, " Hello, UART!\n");
    
    // For more examples of UART use see https://github.com/raspberrypi/pico-examples/tree/master/uart

    adc_init();
    adc_gpio_init(26);  // ADC0 = GPIO 26
    
    gpio_init(LED_PIN);
    gpio_set_dir(LED_PIN, GPIO_OUT);
    gpio_put(LED_PIN, 0);

    //param initial
    param_init();
    
    lcd_init();
    lcd_set_cursor(0,8);
    lcd_string(FW_VERSION);   // 版號定義在 global_def.h
    lcd_hex(PARAM_SID);

    // [tx power] slave 的 stdio 兩個都關掉（見 CMakeLists.txt），printf 沒有去處，
    //   所以只有 LCD 可以回報。OCP 沒設到預期值 → 實際輸出會低於 RF_TX_POWER_DBM，
    //   這是真的故障，停住讓人看到。正常情況不佔開機時間也不佔 LCD 版面。
    if (gPARAM_rf_ocp_ma < (uint16_t)RF_OCP_MA)
    {
      char sOcp[17];
      snprintf(sOcp, sizeof(sOcp), "!OCP %u", (unsigned)gPARAM_rf_ocp_ma);
      lcd_set_cursor(1,0);
      lcd_string(sOcp);
      sleep_ms(3000);
    }
    // [cfg] 從 flash 讀回上次存的排程與排程開關（param_init() 設的預設值在這裡被覆蓋）。
    //       第 0 行第 14 格顯示來源：P = 正式區、R = 由暫存區復原、D = 沒資料用預設值。
    {
      cfg_data_t cfg;
      int cfg_st = cfg_flash_boot(&cfg);
      if(cfg_st >= 0)
      {
        int ci;
        gCTRL_SCH_EN = (cfg.sch_en != 0) ? 1 : 0;
        for(ci=0;ci<CFG_SCH_RLY_SIZE;ci++)
        {gSCH_RLY[ci] = cfg.sch_rly[ci];}
      }
      lcd_set_cursor(0,14);
      lcd_string((cfg_st == 0) ? "P" : ((cfg_st == 1) ? "R" : "D"));
    }
    // DS18B20 顯示位置：第 2 行第 2–5 格（原本在第 6–9 格，後兩格會被「送出回應的秒數」蓋掉）
    lcd_set_cursor(1,2);
    lcd_hex(ds_temp_h);
    lcd_hex(ds_temp_l);
    
    while (true) {
      if (receivedFlag) {
            // 關閉中斷，避免處理過程中被打斷
            gpio_set_irq_enabled(RADIO_DIO1_PIN, GPIO_IRQ_EDGE_RISE, false);
            
            // 清除標誌
            receivedFlag = false;
            // [fix] 依實際收到的長度讀取（原本固定 12 bytes，較長的下行封包會被截掉）。
            //   - getPacketLength()：取得剛收到的封包長度（SX126x GetRxBufferStatus）
            //   - readData(buf, len)：實際讀 min(len, 封包長度)；len = 0 會整包讀完，
            //     但 LoRa 最長 255 bytes，所以要先限制在 buffer 大小內，避免寫爆。
            size_t rx_len = radio->getPacketLength();
            if (rx_len > sizeof(gPARAM_RFRX_buf)) { rx_len = sizeof(gPARAM_RFRX_buf); }
            memset(&gPARAM_RFRX_buf[0], 0, sizeof(gPARAM_RFRX_buf));   // 清掉上一包較長封包的殘留
            state = radio->readData(&gPARAM_RFRX_buf[0], rx_len);
            //lcd_set_cursor(1,8);
            //     lcd_hex(gPARAM_RFRX_buf[0]);
             //    lcd_hex(gPARAM_RFRX_buf[1]);
            if (state == RADIOLIB_ERR_NONE) {
                 //process rx data
                 ret = slv_rf_cmd_proc(&gPARAM_RFRX_buf[0],&gPARAM_RFTX_buf[0],&gPARAM_RFTX_leng);
            lcd_set_cursor(1,0);
            lcd_hex(ret);
                 if(ret >0)
                 {
                   actflag_set(0x40);
                 }
                 #if 0
                 if(gPARAM_RFRX_buf[0] == 0x55)
                 {
                   //set fcnt
                   gPARAM_fcnt_1s = gPARAM_RFRX_buf[7];
                 } 
                 else if(gPARAM_RFRX_buf[0] == 0xa9) 
                    {
                        //send rsp
                        actflag_set(0x40);
                    }      
                 #endif                     
                 
                //printf("Frequency Error: %.2f Hz\n", radio.getFrequencyError());
                //printf("Packet Length: %d bytes\n", radio.getPacketLength());
            } else {
                //printf("Failed to read packet, code %d\n", state);
            }

            state = radio->startReceive();            
            // 重新啟用中斷
            gpio_set_irq_enabled(RADIO_DIO1_PIN, GPIO_IRQ_EDGE_RISE, true);
      }
      
      if((gPARAM_actflag & 0x1) == 0x1)
      {
        actflag_clr(0x1);
        //toggle led
        if((gPARAM_fcnt_1s & 0x1) == 0x1){ gpio_put(LED_PIN, 1); }
        else {gpio_put(LED_PIN, 0);}
        //
        lcd_set_cursor(0,0);
        // 時、分、秒改用十進位顯示（與 master 相同）
        lcd_hex2dec((uint8_t)(Ary_currentTime.hour&0xff));
        lcd_hex2dec((uint8_t)(Ary_currentTime.min&0xff));
        lcd_hex2dec((uint8_t)(gPARAM_fcnt_1s&0xff));
        
      }
      else if((gPARAM_actflag & 0x2) == 0x2)
      {actflag_clr(0x02);}
      else if((gPARAM_actflag & 0x4) == 0x4)
      {
        actflag_clr(0x04);
        // [fix] gPARAM_fcnt_1s / Ary_currentTime 也會在 timer ISR 裡被更新，
        //       主迴圈對時寫入時先關中斷，避免寫到一半被 ISR 進位蓋掉
        uint32_t irq_s = save_and_disable_interrupts();
        // [fix #4] 100 ms 計數一起歸零：原本只設秒數，秒的邊界仍沿用本地舊相位，最多差 0.9 s。
        //          master 在整秒時發 beacon，收到時就當成這一秒的開頭。
        //
        // [beacon sync] 這裡的 100 ms 計數仍然只能用 100 ms 為單位，而 BEACON_SYNC_OFFSET_MS
        //   預設是 45 ms（比一跳還小），整數部分算出來是 0，所以這個計數器的行為跟以前一樣。
        //   只有當 beacon 變長到超過 100 ms（例如改用 SF9 以上）時，這裡才會真的補上跳數。
        //   真正的補償在下面的網路時間錨點，那個不受 100 ms 解析度限制。
        gPARAM_fcnt_100ms = BEACON_SYNC_OFFSET_MS / 100;
        gPARAM_fcnt_1s = Ary_receiveTime.sec;
        Ary_currentTime.sec = Ary_receiveTime.sec;
        Ary_currentTime.min = Ary_receiveTime.min;
        Ary_currentTime.hour = Ary_receiveTime.hour;

        // [beacon sync] 建立微秒級的網路時間錨點。
        //   gPARAM_rx_us 是 DIO1 拉起（收完整包）那一刻的本地時間；那一刻 master 的時間
        //   是 beacon 裡帶的 時:分:秒 再加上 BEACON_SYNC_OFFSET_MS（beacon 的空中時間）。
        //   兩者配成一對，之後就能用 time_us_64() 推算出任意時刻的網路時間。
        //   這裡已經在關中斷的區間內，讀 64 位元的 gPARAM_rx_us 不會被 ISR 寫到一半。
        {
          uint32_t sod_ms = ((uint32_t)Ary_receiveTime.hour * 3600u
                           + (uint32_t)Ary_receiveTime.min  * 60u
                           + (uint32_t)Ary_receiveTime.sec) * 1000u;
          gPARAM_net_anchor_us = gPARAM_rx_us;
          gPARAM_net_anchor_ms = (sod_ms + BEACON_SYNC_OFFSET_MS) % 86400000u;
          gPARAM_net_valid     = 1;
        }
        restore_interrupts(irq_s);
      }
      else if((gPARAM_actflag & 0x8) == 0x8)
      {
        actflag_clr(0x08);
        //relay or io action
        if((gVAR_RLY & 0x1) == 0x1)
        {gpio_put(GPIO_K0_PIN, 1);}
        else if((gVAR_RLY & 0x1) == 0x0)
        {gpio_put(GPIO_K0_PIN, 0);}
      }
      else if((gPARAM_actflag & 0x20) == 0x20)
      {
        actflag_clr(0x20);
        //measure sht40
        // Measure temperature and humidity
        // [auto-detect] 不在線上時先再偵測一次，還是沒有就跳過量測、回報 0xFFFF
        if (!gSHT_present) {
            gSHT_present = (sht4x_probe() == 0);
        }
        if (!gSHT_present) {
            Ary_sensor.temp_h = SHT_RAW_ABSENT;
            Ary_sensor.temp_l = SHT_RAW_ABSENT;
            Ary_sensor.humi_h = SHT_RAW_ABSENT;
            Ary_sensor.humi_l = SHT_RAW_ABSENT;
        } else {
        sht_error = sht4x_measure_blocking_read_raw(&temp_raw, &humi_raw);
        if (sht_error == 0) {
            // Successfully read data
            #ifdef _LCD_DEBUG_SENSOR
            lcd_set_cursor(1,4);
            lcd_hex((uint8_t)((temp_raw>>8)&0xff));
            lcd_hex((uint8_t)((temp_raw)&0xff));
            lcd_hex((uint8_t)((humi_raw>>8)&0xff));
            lcd_hex((uint8_t)((humi_raw)&0xff));
            #endif
            Ary_sensor.temp_h = ((temp_raw>>8)&0xff);
            Ary_sensor.temp_l = ((temp_raw>>0)&0xff);
            Ary_sensor.humi_h = ((humi_raw>>8)&0xff);
            Ary_sensor.humi_l = ((humi_raw>>0)&0xff);
        } else {
            // Error reading data
            lcd_set_cursor(1,8);
            lcd_string("Err");
            gSHT_present = false;   // 讀取失敗（例如被拔掉）：下次量測前重新偵測
        }
        }
        #ifdef _EN_ADC
        // 讀取 ADC0 電壓
        adc_select_input(0);  // 選擇 ADC0
        uint16_t adc_raw = adc_read();
        Ary_sensor.adc0_h = ((adc_raw>>8)&0xff);
        Ary_sensor.adc0_l = ((adc_raw>>0)&0xff);
        //float adc_voltage = adc_raw * 3.3f / 4095.0f;
        
        // 分壓計算: 未校正電壓 = ADC電壓 × (R1+R2)/R1
        //float raw_voltage = adc_voltage * ((VOLTAGE_R1 + VOLTAGE_R2) / VOLTAGE_R1);
        
        // 校正後的電壓
        //float actual_voltage = raw_voltage * VOLTAGE_CALIBRATION;
        #ifdef _LCD_DEBUG_SENSOR
            lcd_hex((uint8_t)((adc_raw>>8)&0xff));
            lcd_hex((uint8_t)((adc_raw)&0xff));
        #endif
        #endif
        #ifdef _EN_DS    
          sub_poll_ds(&ds_temp_h,&ds_temp_l);
          Ary_sensor.ds0_h = ds_temp_h;
          Ary_sensor.ds0_l = ds_temp_l;
          // 每次量測完（每 30 秒）就更新 LCD，畫面上永遠是最新一次的讀值
          lcd_set_cursor(1,2);
          lcd_hex(ds_temp_h);
          lcd_hex(ds_temp_l);
        #else
          Ary_sensor.ds0_h = 0xde;
          Ary_sensor.ds0_l = 0xad;
        #endif
      }
      else if((gPARAM_actflag & 0x40) == 0x40)
      {
        actflag_clr(0x40);
        //compose rsp
        #if 0
        rsp_data.hdr = 0x9a;
        rsp_data.length = 0x10;
        rsp_data.mid = 0x01;
        rsp_data.sid = 0x81;
        rsp_data.sec = gPARAM_fcnt_1s;
        rsp_data.data5 = Ary_sensor.temp_h;
        rsp_data.data6 = Ary_sensor.temp_l;
        rsp_data.data7 = 0;
        rf_state = 1;
          state = radio->transmit((uint8_t*)&rsp_data, sizeof(RspData));
        #endif
        rf_state = 1;
          state = radio->transmit(&gPARAM_RFTX_buf[0], gPARAM_RFTX_leng);
          // [fix] 送完立刻切回 RX（原本在 LCD 之後，LCD 寫入很慢，期間收不到）；
          //       不論成功或失敗都把 rf_state 歸零。
          rf_state = 0;
          radio->startReceive();
          
          if (state == RADIOLIB_ERR_NONE) {
              printf("success!\n");
          } else {
              printf("failed, code %d\n", state);
          }          
   lcd_set_cursor(1,8);
        lcd_hex2dec((uint8_t)(gPARAM_fcnt_1s&0xff));
        
      }
      else if((gPARAM_actflag & 0x80) == 0x80)      
      {
        actflag_clr(0x80);
        
        u8temp1 = gSCH_RLY[gPARAM_HOUR]>>gPARAM_MIN10;
        #if 1
         lcd_set_cursor(1,10);
            lcd_hex2dec((uint8_t)((gPARAM_HOUR)&0xff));
            lcd_hex2dec((uint8_t)((gPARAM_MIN10)&0xff));
            lcd_hex((uint8_t)((u8temp1)&0xff));
            #endif
        // 排程啟用時才由排程控制 relay；停用時 relay 只聽手動命令（flag 0x8 那一段）。
        if(gCTRL_SCH_EN != 0)
        {
          if((u8temp1 & 0x1) == 0x1)
            {gpio_put(GPIO_K0_PIN, 1); gVAR_RLY |= 0x1;}
          else
            {gpio_put(GPIO_K0_PIN, 0); gVAR_RLY &= ~0x1;}
          // gVAR_RLY 同步成實際輸出：poll 回應裡的 relay 狀態才會是真的，
          // 之後停用排程時 relay 也會停在當下的狀態，不會突然跳動。
        }
      }
      else if((gPARAM_actflag & 0x100) == 0x100)
      {
        actflag_clr(0x100);
        // [cfg] 排程或排程開關被改過 → 存進 flash。
        //       放在主迴圈（不在命令處理裡）是因為寫入要關中斷數十 ms，
        //       先讓 RF 回應送出去，再做這件事。
        {
          cfg_data_t cfg;
          int ci;
          cfg.sch_en = gCTRL_SCH_EN;
          for(ci=0;ci<CFG_SCH_RLY_SIZE;ci++)
          {cfg.sch_rly[ci] = gSCH_RLY[ci];}
          lcd_set_cursor(0,14);
          lcd_string((cfg_flash_save(&cfg) == 0) ? "S" : "F");   // S = 存好、F = 失敗
        }
      }
      //  printf("Hello, world!\n");
        sleep_ms(1);
    }
}
