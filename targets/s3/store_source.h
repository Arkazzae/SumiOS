#pragma once

/* The Portal CSP and the on-device Store must agree with the web bundle.
 * This only selects the app source. Firmware updates keep their own URL. */
#ifndef SVC_STORE_SOURCE
#ifdef S3_STORE_DEV
#define SVC_STORE_SOURCE "https://raw.githubusercontent.com/Arkazzae/SumiOS/dev/"
#else
#define SVC_STORE_SOURCE "https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/"
#endif
#endif
