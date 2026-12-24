/* The one switch of a product with Wi-Fi. S3_WIFI_ON 1 turns on everything
 * that only works together:
 *
 *   S3_WIFI            the manager, the services on it and their screens' state
 *   S3_WIFI_SHOWN      the rows of the shell, so that Wi-Fi can be switched off
 *   S3_WIFI_TX         sending in radio.c
 *   WIFI_MAC_TRANSMIT  the transmit driver, mac_tx.c
 *   PHY_TRANSMIT       the transmit set-up of the PHY, txpower.c
 *   WIFI_TX_PRODUCT    the limits of the product, and runs that it renews
 *
 * Off, an image holds no transmit code and the radio stays off.
 * sources.sh takes the value from the line below, or from S3_WIFI_ON in its
 * environment, and includes this file before every file of the services. It
 * must not say less than the switch: a part alone is an error there. Host
 * tests turn on single parts and do not include this file. */
#pragma once
#ifndef S3_WIFI_ON
#define S3_WIFI_ON 0
#endif

/* 2 when nobody has named the part. */
#ifdef S3_WIFI_TX
#define ON_RADIO S3_WIFI_TX
#else
#define ON_RADIO 2
#endif
#ifdef WIFI_MAC_TRANSMIT
#define ON_MAC WIFI_MAC_TRANSMIT
#else
#define ON_MAC 2
#endif
#ifdef PHY_TRANSMIT
#define ON_PHY PHY_TRANSMIT
#else
#define ON_PHY 2
#endif
#ifdef WIFI_TX_PRODUCT
#define ON_LIMITS WIFI_TX_PRODUCT
#else
#define ON_LIMITS 2
#endif

#if S3_WIFI_ON
#if !ON_RADIO || !ON_MAC || !ON_PHY || !ON_LIMITS
#error "S3_WIFI_ON needs S3_WIFI_TX, WIFI_MAC_TRANSMIT, PHY_TRANSMIT and WIFI_TX_PRODUCT: do not turn one off"
#endif
#undef S3_WIFI
#undef S3_WIFI_SHOWN
#undef S3_WIFI_TX
#undef WIFI_MAC_TRANSMIT
#undef PHY_TRANSMIT
#undef WIFI_TX_PRODUCT
#define S3_WIFI 1
#define S3_WIFI_SHOWN 1
#define S3_WIFI_TX 1
#define WIFI_MAC_TRANSMIT 1
#define PHY_TRANSMIT 1
#define WIFI_TX_PRODUCT 1
#elif defined S3_VENDOR_ON && S3_VENDOR_ON
/* Espressif's driver sends, and none of the parts of ours is here. The rows
 * are the same (vendor/on.h). */
#if ON_RADIO != 2 || ON_MAC != 2 || ON_PHY != 2 || ON_LIMITS != 2
#error "S3_VENDOR_ON takes no part of our own radio"
#endif
#undef S3_WIFI_SHOWN
#define S3_WIFI_SHOWN 1
#elif defined __XTENSA__
#if ON_RADIO == 1 || ON_MAC == 1 || ON_PHY == 1 || ON_LIMITS == 1 || defined S3_WIFI_SHOWN
#error "only a part of Wi-Fi is on: build with S3_WIFI_ON=1 instead"
#endif
#endif

#undef ON_RADIO
#undef ON_MAC
#undef ON_PHY
#undef ON_LIMITS
