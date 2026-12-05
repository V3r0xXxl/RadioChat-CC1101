// ESP-IDF 4.4 driver/gpio.h: only the symbols the firmware uses (gpio_num_t is an enum there; an int-based enum is enough here).
#pragma once
typedef enum { GPIO_NUM_NC = -1 } gpio_num_t;
int gpio_get_level(gpio_num_t gpio_num);
