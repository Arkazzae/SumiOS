/* How strong the closed driver may send, in dBm at the antenna's connection.
 * This is the only place: the PHY's table (idf/sdkconfig.h), the country and
 * the library's own limit (station.c) all take it from here.
 *
 * Europe allows 20 dBm in this band with the antenna's gain in it (EN 300 328).
 * The gain of the board's antenna is not published, so 3 dB are left for it.
 * The library knows steps and takes 16.5 dBm for this one. */
#pragma once
#define VENDOR_DBM 17
