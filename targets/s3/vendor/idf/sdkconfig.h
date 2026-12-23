/* For the few ESP-IDF files that vendor/fetch.py brings, not for our code. */
#pragma once
#define CONFIG_IDF_TARGET_ESP32S3 1
#define CONFIG_SOC_WIFI_SUPPORTED 1
#define CONFIG_ESP_PHY_MAX_TX_POWER 20  /* dBm, ESP-IDF's default */
