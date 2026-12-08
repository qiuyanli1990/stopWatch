#pragma once
#include <stdarg.h>
typedef int (*vprintf_like_t)(const char *, va_list);
vprintf_like_t esp_log_set_vprintf(vprintf_like_t callback);
void host_log(const char *tag, const char *format, ...);
#define ESP_LOGI host_log
#define ESP_LOGE host_log
