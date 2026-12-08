#pragma once

typedef void (*button_cb_t)(void *, void *);
typedef enum { BUTTON_PRESS_DOWN, BUTTON_SINGLE_CLICK } button_event_t;

enum { BSP_BUTTON_A = 0, BSP_BUTTON_B, BSP_BUTTON_NUM };

esp_err_t bsp_iot_button_create(button_handle_t buttons[], int *count, int size);

esp_err_t iot_button_register_cb(button_handle_t handle, button_event_t event,
                                 void *args, button_cb_t callback, void *user_data);
esp_err_t iot_button_delete(button_handle_t button);
