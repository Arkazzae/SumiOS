#include "board/card.h"

#include "board/pins.h"
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "esp_heap_caps.h"

enum {
    HOST = SPI3_HOST, /* The panel has the other one. */
    CLOCK_KHZ = 20000,
    COMMAND_MS = 1000, /* Instead of up to 5 s, so that a card pulled out is noticed soon. */
    SECTOR = 512,
};

bool card_start(sdmmc_card_t *card)
{
    const spi_bus_config_t bus = {
        .mosi_io_num = PIN_CARD_OUT,
        .miso_io_num = PIN_CARD_IN,
        .sclk_io_num = PIN_CARD_CLOCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = SECTOR + 8,
        .isr_cpu_id = ESP_INTR_CPU_AFFINITY_0, /* Storage belongs to core 0, whoever asks. */
    };
    sdspi_device_config_t device = SDSPI_DEVICE_CONFIG_DEFAULT();
    device.host_id = HOST;
    device.gpio_cs = PIN_CARD_SELECT;
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = -1;
    host.max_freq_khz = CLOCK_KHZ;
    host.command_timeout_ms = COMMAND_MS;

    card->host = host;
    if (spi_bus_initialize(HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK)
        return false;
    /* An empty slot then reads as all ones, which is no answer, instead of noise. */
    gpio_pullup_en(PIN_CARD_IN);
    /* For app buffers that DMA cannot use as they are. Without it the driver allocates per read. */
    host.dma_aligned_buffer = heap_caps_malloc(SECTOR, MALLOC_CAP_DMA);
    if (host.dma_aligned_buffer && sdspi_host_init_device(&device, &host.slot) == ESP_OK &&
        sdmmc_card_init(&host, card) == ESP_OK)
        return true;
    card->host = host;
    card_stop(card);
    return false;
}

void card_stop(sdmmc_card_t *card)
{
    /* Freed first: the driver switches it to an input on removal and reports a pin still
       reserved as a conflict. The pull-up keeps the card deselected. */
    gpio_reset_pin(PIN_CARD_SELECT);
    if (card->host.slot >= 0)
        sdspi_host_remove_device(card->host.slot);
    card->host.slot = -1;
    gpio_pullup_en(PIN_CARD_SELECT);
    heap_caps_free(card->host.dma_aligned_buffer);
    card->host.dma_aligned_buffer = NULL;
    spi_bus_free(HOST);
}
