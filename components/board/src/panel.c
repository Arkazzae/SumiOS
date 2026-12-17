#include "board/panel.h"

#include <string.h>

#include "board/pins.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sweep.h"

enum {
    SLPOUT = 0x11,
    INVON = 0x21,
    DISPON = 0x29,
    CASET = 0x2a,
    RASET = 0x2b,
    RAMWR = 0x2c,
    MADCTL = 0x36,
    COLMOD = 0x3a,
    GSCAN = 0x45,
    RAMCTRL = 0xb0,
};

enum {
    WRITE_HZ = 40 * 1000 * 1000,
    READ_HZ = 6 * 1000 * 1000, /* The datasheet allows 6.6 MHz. */
    BUFFERS = 3,
    FIRST_LINE = 40, /* The controller has more memory than the glass has pixels. */
    FIRST_ROW = 53,
};

/* Command, number of parameters, parameters. Voltages and gamma are the ones this board ships with. */
static const uint8_t setup[] = {
    0xb7, 1, 0x35,
    0xbb, 1, 0x28,
    0xc0, 1, 0x0c,
    0xc2, 2, 0x01, 0xff,
    0xc3, 1, 0x10,
    0xc4, 1, 0x20,
    0xd0, 2, 0xa4, 0xa1,
    0xe0, 14, 0xd0, 0x00, 0x02, 0x07, 0x0a, 0x28, 0x32, 0x44, 0x42, 0x06, 0x0e, 0x12, 0x14, 0x17,
    0xe1, 14, 0xd0, 0x00, 0x02, 0x07, 0x0a, 0x28, 0x31, 0x54, 0x47, 0x0e, 0x1c, 0x17, 0x1b, 0x1e,
    COLMOD, 1, 0x55,          /* RGB565 */
    MADCTL, 1, 0x48,          /* Own orientation, our top on the side of its last column, BGR glass */
    RAMCTRL, 2, 0x00, 0xe8,   /* Low byte first, 5 bits become 6 by repeating the highest */
    INVON, 0,
};

static DMA_ATTR __attribute__((aligned(16))) uint16_t buffers[BUFFERS][PANEL_GROUP * PANEL_ROWS];
static spi_transaction_t transfers[BUFFERS];
static unsigned next, in_flight;
static spi_device_handle_t writer, reader;
static esp_timer_handle_t alarm;
static SemaphoreHandle_t rang;
static int64_t seen_at; /* When the refresh gets to the last picture. */

static void transmit(spi_device_handle_t device, int is_data, const uint8_t *bytes, size_t n)
{
    gpio_set_level(PIN_PANEL_DATA_COMMAND, is_data);
    for (size_t k; n; bytes += k, n -= k) {
        k = n < 4 ? n : 4;
        spi_transaction_t t = {.flags = SPI_TRANS_USE_TXDATA, .length = k * 8};
        memcpy(t.tx_data, bytes, k);
        ESP_ERROR_CHECK(spi_device_polling_transmit(device, &t));
    }
}

static void command(uint8_t code, const uint8_t *parameters, size_t n)
{
    transmit(writer, 0, &code, 1);
    transmit(writer, 1, parameters, n);
}

static void collect(void)
{
    spi_transaction_t *done;
    ESP_ERROR_CHECK(spi_device_get_trans_result(writer, &done, portMAX_DELAY));
    in_flight--;
}

void panel_wait(void)
{
    while (in_flight)
        collect();
}

uint16_t *panel_buffer(void)
{
    if (in_flight == BUFFERS)
        collect();
    return buffers[next];
}

static void ring(void *unused)
{
    xSemaphoreGive(rang);
}

static void sleep_us(int64_t us)
{
    ESP_ERROR_CHECK(esp_timer_start_once(alarm, (uint64_t)us));
    xSemaphoreTake(rang, portMAX_DELAY);
}

void panel_window(int x, int columns)
{
    /* Nobody would see a second picture during the same refresh. */
    int64_t early = seen_at - esp_timer_get_time();
    if (early > 0)
        sleep_us(early);
    /* Three times are always enough. If the counter ever stood still, a torn picture would be better
     * than none. */
    int line = panel_line();
    for (int i = 0, us; i < 3 && (us = sweep_wait(line, x, columns)) > 0; i++) {
        sleep_us(us);
        line = panel_line();
    }
    seen_at = esp_timer_get_time() + sweep_next(line, x);
    unsigned first = (unsigned)(FIRST_LINE + x), last = first + (unsigned)columns - 1;
    command(RASET, (uint8_t[]){first >> 8, first & 255, last >> 8, last & 255}, 4);
    command(RAMWR, NULL, 0);
}

void panel_send(int columns)
{
    spi_transaction_t *t = &transfers[next];
    *t = (spi_transaction_t){
        .length = (size_t)columns * PANEL_ROWS * 16,
        .tx_buffer = buffers[next],
    };
    ESP_ERROR_CHECK(spi_device_queue_trans(writer, t, portMAX_DELAY));
    in_flight++;
    next = (next + 1) % BUFFERS;
}

void panel_read(uint8_t code, int skip, uint8_t *out, size_t n)
{
    static DMA_ATTR __attribute__((aligned(4))) uint8_t raw[68];
    panel_wait();
    transmit(reader, 0, &code, 1);
    gpio_set_level(PIN_PANEL_DATA_COMMAND, 1);
    spi_transaction_t t = {.rxlength = (n + 1) * 8, .rx_buffer = raw};
    ESP_ERROR_CHECK(spi_device_polling_transmit(reader, &t));
    /* An answer ends when the panel is deselected. */
    gpio_set_level(PIN_PANEL_SELECT, 1);
    gpio_set_level(PIN_PANEL_SELECT, 0);
    for (size_t i = 0; i < n; i++)
        out[i] = (uint8_t)(raw[i] << skip | raw[i + 1] >> (8 - skip));
}

int panel_line(void)
{
    /* The answer is the line from when the panel was last asked, so it is asked twice. */
    uint8_t line[2];
    for (int i = 0; i < 2; i++)
        panel_read(GSCAN, 1, line, sizeof line);
    return line[0] << 8 | line[1];
}

static void connect(void)
{
    const gpio_config_t outputs = {
        .pin_bit_mask = 1ull << PIN_PANEL_RESET | 1ull << PIN_PANEL_DATA_COMMAND |
                        1ull << PIN_PANEL_SELECT,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&outputs));
    gpio_set_level(PIN_PANEL_SELECT, 1);

    const spi_bus_config_t bus = {
        .mosi_io_num = PIN_PANEL_DATA,
        .miso_io_num = -1,
        .sclk_io_num = PIN_PANEL_CLOCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = sizeof buffers[0],
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

    /* Nothing else is on this bus, so the panel stays selected. */
    spi_device_interface_config_t device = {
        .clock_speed_hz = WRITE_HZ,
        .spics_io_num = -1,
        .queue_size = BUFFERS,
        .flags = SPI_DEVICE_3WIRE | SPI_DEVICE_HALFDUPLEX,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &device, &writer));
    device.clock_speed_hz = READ_HZ;
    device.queue_size = 1;
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &device, &reader));

    const esp_timer_create_args_t timer = {.callback = ring, .name = "panel"};
    ESP_ERROR_CHECK(esp_timer_create(&timer, &alarm));
    rang = xSemaphoreCreateBinary();
}

void panel_start(void)
{
    connect();

    gpio_set_level(PIN_PANEL_RESET, 0);
    vTaskDelay(pdMS_TO_TICKS(2));
    gpio_set_level(PIN_PANEL_RESET, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_PANEL_SELECT, 0);

    for (const uint8_t *p = setup; p < setup + sizeof setup; p += 2 + p[1])
        command(p[0], p + 2, p[1]);
    unsigned last_row = FIRST_ROW + PANEL_ROWS - 1;
    command(CASET, (uint8_t[]){0, FIRST_ROW, last_row >> 8, last_row & 255}, 4);

    /* The memory holds noise after power-on, and it takes 120 ms to wake up anyway. */
    command(SLPOUT, NULL, 0);
    panel_window(0, PANEL_W);
    for (int x = 0; x < PANEL_W; x += PANEL_GROUP) {
        memset(panel_buffer(), 0, sizeof buffers[0]);
        panel_send(PANEL_GROUP);
    }
    panel_wait();
    vTaskDelay(pdMS_TO_TICKS(120));
    command(DISPON, NULL, 0);
}

void panel_backlight(uint8_t level)
{
    /* The backlight hangs on a load switch that is too slow for a high frequency and shows nothing
     * below a few percent. */
    enum { BITS = 9, LOWEST = 32 };
    static bool ready;
    if (!ready) {
        const ledc_timer_config_t timer = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .duty_resolution = BITS,
            .freq_hz = 256,
            .clk_cfg = LEDC_AUTO_CLK,
        };
        const ledc_channel_config_t channel = {
            .gpio_num = PIN_BACKLIGHT,
            .speed_mode = LEDC_LOW_SPEED_MODE,
        };
        ESP_ERROR_CHECK(ledc_timer_config(&timer));
        ESP_ERROR_CHECK(ledc_channel_config(&channel));
        ready = true;
    }
    uint32_t duty = level ? LOWEST + (level * ((1u << BITS) - LOWEST) + 127) / 255 : 0;
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
}
