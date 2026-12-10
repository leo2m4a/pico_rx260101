#include "sensirion_i2c_hal.h"
#include "pico/stdlib.h"
#include "hardware/i2c.h"

// SHT40 走獨立的 i2c0（GPIO4 = SDA、GPIO5 = SCL），和 LCD 的 I2C1（GPIO6/7）分開。
// 注意：s009 曾經把這裡改成 i2c1 / GPIO6、7，結果 SHT40 偵測不到，temp/humd 回 FFFF。
// 依據是 s006 以前偵測失敗會卡在 while(1)，而當時板子開機正常，代表 SHT40 確實在 i2c0。
#define I2C_PORT i2c0
#define I2C_SDA_PIN 4
#define I2C_SCL_PIN 5

/**
 * Initialize I2C communication on the Raspberry Pi Pico.
 * 100 kHz。這條 i2c0 只有 SHT40，而且只靠 RP2040 內部提升電阻（約 50-80 kΩ），
 * 拉快到 400 kHz 上升時間不一定夠，也沒有好處，所以維持 100 kHz。
 */
void sensirion_i2c_hal_init(void) {
    i2c_init(I2C_PORT, 100 * 1000);
    gpio_set_function(I2C_SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(I2C_SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(I2C_SDA_PIN);
    gpio_pull_up(I2C_SCL_PIN);
}

/**
 * Release I2C communication resources.
 */
void sensirion_i2c_hal_free(void) {
    i2c_deinit(I2C_PORT);
}

/**
 * Execute one read transaction on the I2C bus, reading a given number of bytes.
 * If the device does not acknowledge the read command, an error shall be
 * returned.
 *
 * @param address 7-bit I2C address
 * @param data    pointer to the buffer where the data is to be stored
 * @param count   number of bytes to read from I2C and store in data
 * @return        0 on success, error code otherwise
 */
int8_t sensirion_i2c_hal_read(uint8_t address, uint8_t* buffer, uint8_t count) {
    int result = i2c_read_blocking(I2C_PORT, address, buffer, count, false);
    return (result == count) ? 0 : -1;
}

/**
 * Execute one write transaction on the I2C bus, sending a given number of
 * bytes. The bytes in the supplied buffer must be sent to the given address. If
 * the slave device does not acknowledge any of the bytes, an error shall be
 * returned.
 *
 * @param address 7-bit I2C address
 * @param data    pointer to the buffer containing the data to write
 * @param count   number of bytes to read from data and send to I2C
 * @return        0 on success, error code otherwise
 */
int8_t sensirion_i2c_hal_write(uint8_t address, const uint8_t* buffer, uint8_t count) {
    int result = i2c_write_blocking(I2C_PORT, address, buffer, count, false);
    return (result == count) ? 0 : -1;
}

/**
 * Sleep for a given number of microseconds. The function should delay the
 * execution for at least the given time, but may also sleep longer.
 *
 * @param useconds the sleep time in microseconds
 */
void sensirion_i2c_hal_sleep_us(uint32_t useconds) {
    sleep_us(useconds);
}
