#ifndef _USER_I2C_LCD_
#define _USER_I2C_LCD_
//LCD part
// commands
const int LCD_CLEARDISPLAY = 0x01;
const int LCD_RETURNHOME = 0x02;
const int LCD_ENTRYMODESET = 0x04;
const int LCD_DISPLAYCONTROL = 0x08;
const int LCD_CURSORSHIFT = 0x10;
const int LCD_FUNCTIONSET = 0x20;
const int LCD_SETCGRAMADDR = 0x40;
const int LCD_SETDDRAMADDR = 0x80;

// flags for display entry mode
const int LCD_ENTRYSHIFTINCREMENT = 0x01;
const int LCD_ENTRYLEFT = 0x02;

// flags for display and cursor control
const int LCD_BLINKON = 0x01;
const int LCD_CURSORON = 0x02;
const int LCD_DISPLAYON = 0x04;

// flags for display and cursor shift
const int LCD_MOVERIGHT = 0x04;
const int LCD_DISPLAYMOVE = 0x08;

// flags for function set
const int LCD_5x10DOTS = 0x04;
const int LCD_2LINE = 0x08;
const int LCD_8BITMODE = 0x10;

// flag for backlight control
const int LCD_BACKLIGHT = 0x08;

const int LCD_ENABLE_BIT = 0x04;

// LCD 的 I2C 位址，在 lcd_init() 開機時自動偵測（PCF8574 = 0x27、PCF8574A = 0x3f）。
// 兩個都沒回應時維持 i2c_lcd.cpp 裡的預設值 0x27。
//
// [註] 這裡宣告成 extern 而不是 static。原本寫成「static int ... = 0x27;」放在標頭裡，
//   每個 include 這個標頭的 .cpp 都會各自拿到一份獨立的變數：lcd_detect_addr() 偵測的
//   結果只會寫進 i2c_lcd.cpp 那一份，其他檔案讀到的永遠是預設值。目前只有 i2c_lcd.cpp
//   真的用到它，所以看不出問題，但任何想讀這個位址的新程式都會踩到。
//   改成 extern 之後整個專案共用同一個變數，定義在 i2c_lcd.cpp。
extern int gPARAM_lcd_i2caddr;

// Modes for lcd_send_byte
#define LCD_CHARACTER  1
#define LCD_COMMAND    0

#define MAX_LINES      2
#define MAX_CHARS      16

void i2c_write_byte(uint8_t val);
void lcd_toggle_enable(uint8_t val);
void lcd_send_byte(uint8_t val, int mode);
void lcd_clear(void);
void lcd_set_cursor(int line, int position);
static inline void lcd_char(char val);
void lcd_string(const char *s);
void lcd_hex(uint8_t bchar);
void lcd_hex2dec(uint8_t hex);
void conv_hex2dec_max100(uint8_t hex,uint8_t *dig10,uint8_t *dig1);
void lcd_init(void);
#endif