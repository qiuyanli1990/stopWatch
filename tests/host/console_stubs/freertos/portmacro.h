#pragma once
typedef unsigned portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
void host_enter_critical(portMUX_TYPE *lock);
void host_exit_critical(portMUX_TYPE *lock);
#define portENTER_CRITICAL host_enter_critical
#define portEXIT_CRITICAL host_exit_critical
