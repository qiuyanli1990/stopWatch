#pragma once

#include <stdint.h>
#include <stddef.h>

#include "esp_err.h"

esp_err_t stream_messages_init(void);
void stream_messages_clear(void);
/* Copies the callback buffer; parsing runs on a separate bounded worker. */
void stream_messages_receive(const void *data, size_t length);
/* Session diagnostics contain counters only, never conversation text. */
void stream_messages_log_stats(void);
