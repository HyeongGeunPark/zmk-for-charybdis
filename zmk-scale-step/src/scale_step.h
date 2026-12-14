/*
 * Copyright (c) 2026 HyeongGeun Park
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <zephyr/device.h>
#include <zephyr/types.h>

/**
 * Moves a zmk,input-processor-scale-step device along its list of ratios.
 *
 * @param dev   The processor.
 * @param delta Steps to move: positive towards the end of the list, negative
 *              towards the start. The result stops at either end.
 *
 * @return The index of the ratio now in effect.
 */
int zmk_input_processor_scale_step_adjust(const struct device *dev, int32_t delta);
