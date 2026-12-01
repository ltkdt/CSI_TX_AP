/*
 * tx_gen - start/stop the paced generator.
 */
#pragma once

#include "esp_err.h"

/*
 * Start the generator task and its tick timer. Call after tx_ap_start(), so
 * the AP is already up and the radio policy is applied.
 */
esp_err_t tx_gen_start(void);

/* Stop the tick timer and close the socket. Reserved for the runtime console. */
esp_err_t tx_gen_stop(void);
