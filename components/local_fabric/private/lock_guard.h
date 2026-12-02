/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace fabric {
class lock_guard final {
public:
    explicit lock_guard(SemaphoreHandle_t mutex)
        : mutex_(mutex)
    {
        xSemaphoreTake(mutex_, portMAX_DELAY);
    }
    ~lock_guard() { xSemaphoreGive(mutex_); }

    lock_guard(const lock_guard &) = delete;
    lock_guard &operator=(const lock_guard &) = delete;

private:
    SemaphoreHandle_t mutex_;
};
} // namespace fabric
