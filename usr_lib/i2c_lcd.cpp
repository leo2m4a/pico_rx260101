#include <stdio.h>
#include "pico/stdlib.h"

#include "global_def.h"
#include "i2c_lcd.h"
#include "hardware/i2c.h"

// gPARAM_lcd_i2caddr 的唯一定義（標頭裡是 extern 宣告）。
// 開機時 lcd_detect_addr() 會把它改成實際有回應的位址；這個值是偵測失敗時的退路。
int gPARAM_lcd_i2caddr = 0x27;

//sub function
void i2c_write_byte(uint8_t val) {
//#ifdef i2c_default
//    i2c_write_blocking(i2c_default, addr, &val, 1, false);
//    
//#endif
i2c_write_blocking(I2C_PORT, gPARAM_lcd_i2caddr, &val, 1, false);
}

// [timing] HD44780 絕大多數指令的執行時間是 37 us，只有「清除畫面」(0x01) 和
//   「歸位」(0x02) 需要 1.52 ms，那兩個在 lcd_send_byte() 裡單獨補時間。
//   enable 脈寬與資料建立時間的規格是 ns 級，而透過 PCF8574 每寫一次 I2C
//   在 400 kHz 下本身就要約 50 us，早就蓋過去了，不需要靠 sleep 來湊。
//   原本 600 us x 3 次 x 2 個 nibble = 一個字元光 sleep 就 3.6 ms，LCD 更新會
//   直接卡住 RF 收發路徑（收到封包到送出回應之間曾經有 10.8 ms）。
//   降到 100 us 後一個字元約 0.8 ms，對 37 us 仍有 8 倍以上餘裕。
#define DELAY_US 100

// 清除畫面與歸位的執行時間 1.52 ms，額外等待（取 2 ms 留餘裕）。
#define LCD_SLOW_CMD_US 2000

void lcd_toggle_enable(uint8_t val) {
    // Toggle enable pin on LCD display
    // We cannot do this too quickly or things don't work
    sleep_us(DELAY_US);
    i2c_write_byte(val | LCD_ENABLE_BIT);
    sleep_us(DELAY_US);
    i2c_write_byte(val & ~LCD_ENABLE_BIT);
    sleep_us(DELAY_US);
}

// The display is sent a byte as two separate nibble transfers
void lcd_send_byte(uint8_t val, int mode) {
    uint8_t high = mode | (val & 0xF0) | LCD_BACKLIGHT;
    uint8_t low = mode | ((val << 4) & 0xF0) | LCD_BACKLIGHT;

    i2c_write_byte(high);
    lcd_toggle_enable(high);
    i2c_write_byte(low);
    lcd_toggle_enable(low);

    // 慢指令要等執行完才能下一個，否則 LCD 會吃掉後面的指令。
    if ((mode == LCD_COMMAND) &&
        ((val == LCD_CLEARDISPLAY) || (val == LCD_RETURNHOME)))
    {
        sleep_us(LCD_SLOW_CMD_US);
    }
}

void lcd_clear(void) {
    lcd_send_byte(LCD_CLEARDISPLAY, LCD_COMMAND);
}

// go to location on LCD
void lcd_set_cursor(int line, int position) {
    int val = (line == 0) ? 0x80 + position : 0xC0 + position;
    lcd_send_byte(val, LCD_COMMAND);
}

static inline void lcd_char(char val) {
    lcd_send_byte(val, LCD_CHARACTER);
}

void lcd_string(const char *s) {
    while (*s!='\0') {
        lcd_char(*s++);
    }
}

void lcd_hex(uint8_t bchar) {
  uint8_t bNum[16] = {'0','1','2','3','4','5','6','7','8','9','A','B','C','D','E','F'};
  uint8_t bHexh,bHexl;
  
  bHexh = (bchar>>4)&0x0f;
  lcd_char(*(bNum+bHexh));
  bHexl = (bchar>>0)&0x0f;
  lcd_char(*(bNum+bHexl));
}

// 以十進位顯示 0–99（超過 99 顯示 FF），與 master 的 lcd_hex2dec 相同
void conv_hex2dec_max100(uint8_t hex,uint8_t *dig10,uint8_t *dig1)
{
  if(hex > 99)
  {
    *(dig10+0) = 15;
    *(dig1+0)  = 15;
  }
  else
  {
    *(dig10+0) = hex / 10;
    *(dig1+0)  = hex % 10;
  }
}

void lcd_hex2dec(uint8_t hex) {
  uint8_t bNum[16] = {'0','1','2','3','4','5','6','7','8','9','A','B','C','D','E','F'};
  uint8_t dig10,dig1;

  conv_hex2dec_max100(hex,&dig10,&dig1);
  lcd_char(*(bNum+dig10));
  lcd_char(*(bNum+dig1));
}

// [auto-detect] PCF8574 背板的位址有兩種：PCF8574 = 0x27、PCF8574A = 0x3F。
// 開機時各試讀 1 byte，有回應（ACK）的就是這塊板子的 LCD，同一份韌體兩種板子都能用。
// 兩個都沒回應時維持 i2c_lcd.h 裡的預設值。讀 PCF8574 只會讀回腳位狀態，不影響 LCD。
static void lcd_detect_addr(void) {
    static const uint8_t cand[2] = {0x27, 0x3f};
    uint8_t dummy;
    for (int i = 0; i < 2; i++) {
        if (i2c_read_timeout_us(I2C_PORT, cand[i], &dummy, 1, false, 5000) == 1) {
            gPARAM_lcd_i2caddr = cand[i];
            return;
        }
    }
}

void lcd_init(void) {
    lcd_detect_addr();
    // HD44780 的 4-bit 初始化序列有自己的等待要求：第一個 0x03 之後要 >= 4.1 ms，
    // 第二個之後要 >= 100 us。原本是靠 DELAY_US 600 累積出來的副作用勉強湊到，
    // 現在延遲降低了就明確寫出來（只在開機跑一次，不影響執行時的延遲）。
    lcd_send_byte(0x03, LCD_COMMAND);
    sleep_ms(5);
    lcd_send_byte(0x03, LCD_COMMAND);
    sleep_us(200);
    lcd_send_byte(0x03, LCD_COMMAND);
    lcd_send_byte(0x02, LCD_COMMAND);

    lcd_send_byte(LCD_ENTRYMODESET | LCD_ENTRYLEFT, LCD_COMMAND);
    lcd_send_byte(LCD_FUNCTIONSET | LCD_2LINE, LCD_COMMAND);
    lcd_send_byte(LCD_DISPLAYCONTROL | LCD_DISPLAYON, LCD_COMMAND);
    lcd_clear();
}