#pragma once

#include <stdbool.h>

#include "bot_station.h"

int rtsa_session_start(const bot_station_conversation_t *conversation);
void rtsa_session_stop(void);
bool rtsa_session_is_connected(void);
/* Called by the low-priority session task, never from an RTC callback. */
void rtsa_log_audio_stats(void);

