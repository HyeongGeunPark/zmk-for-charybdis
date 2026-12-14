/*
 * Copyright (c) 2026 HyeongGeun Park
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_input_processor_scale_step

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
#include <drivers/input_processor.h>

#include <zephyr/logging/log.h>

#include "scale_step.h"

/* The header comes from zmk-behavior-sensor-attr-cycle, which is only there
   to include when some instance points at one of its behaviors. */
#define SCALE_STEP_FOLLOWS_CPI DT_ANY_INST_HAS_PROP_STATUS_OKAY(cpi_behavior)

#if SCALE_STEP_FOLLOWS_CPI
#include <behavior_sensor_attr_cycle.h>
#endif

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

struct scale_step_config {
    uint8_t type;
    uint8_t steps_len;
    /* steps_len pairs: multiplier, divisor. */
    const uint16_t *scales;
    size_t codes_len;
    const uint16_t *codes;
    /* NULL when the ratios apply to raw counts whatever the CPI. */
    const struct device *cpi_behavior;
    uint16_t cpi_reference;
};

struct scale_step_data {
    /* Written from the keymap's work queue, read from the input thread. */
    atomic_t step;
};

int zmk_input_processor_scale_step_adjust(const struct device *dev, int32_t delta) {
    const struct scale_step_config *cfg = dev->config;
    struct scale_step_data *data = dev->data;

    /* Widened first: delta comes from a keymap parameter and may be anything. */
    const int64_t wanted = (int64_t)atomic_get(&data->step) + delta;
    const int step = (int)CLAMP(wanted, 0, cfg->steps_len - 1);

    atomic_set(&data->step, step);

    LOG_DBG("%s: step %d, scale %d/%d", dev->name, step, cfg->scales[2 * step],
            cfg->scales[2 * step + 1]);

    return step;
}

#if SCALE_STEP_FOLLOWS_CPI
static int32_t scale_step_gcd(int32_t a, int32_t b) {
    while (b != 0) {
        const int32_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}
#endif

static int scale_step_handle_event(const struct device *dev, struct input_event *event,
                                   uint32_t param1, uint32_t param2,
                                   struct zmk_input_processor_state *state) {
    const struct scale_step_config *cfg = dev->config;
    struct scale_step_data *data = dev->data;

    if (event->type != cfg->type) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    bool wanted = false;
    for (size_t i = 0; i < cfg->codes_len; i++) {
        if (cfg->codes[i] == event->code) {
            wanted = true;
            break;
        }
    }
    if (!wanted) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    /* Read the step once, so a key press landing in the middle cannot pair
       one ratio's multiplier with another's divisor. */
    const int step = (int)atomic_get(&data->step);
    int32_t mul = cfg->scales[2 * step];
    int32_t div = cfg->scales[2 * step + 1];

#if SCALE_STEP_FOLLOWS_CPI
    /* The sensor reports counts in proportion to its CPI, so the same roll
       of the ball gives cpi / cpi_reference times the counts it would at the
       reference. Scaling by the inverse takes that back out, and the ratios
       then mean the same at every CPI.

       The CPI is the behavior's record on this part of the keyboard, not a
       reading from the sensor. See the note on the node that sets this up
       for when the two can differ. */
    if (cfg->cpi_behavior != NULL) {
        const int32_t cpi = zmk_behavior_sensor_attr_cycle_value(cfg->cpi_behavior);

        /* Bounded like the scales and the reference are at build time, so
           that both products below stay inside int32. A value outside the
           range is not a CPI, and the ratio is then used as written. */
        if (IN_RANGE(cpi, 1, INT16_MAX)) {
            mul *= cfg->cpi_reference;
            div *= cpi;

            const int32_t common = scale_step_gcd(mul, div);
            mul /= common;
            div /= common;
        }
    }
#endif

    int16_t *remainder = state ? state->remainder : NULL;

    /* The listener keeps the remainder in an int16. A divisor too large for
       that, which no sensible configuration reaches, scales without one. */
    if (div > INT16_MAX) {
        remainder = NULL;
    }

    /* What the division drops is carried into the next event, or slow motion
       would round to nothing and never scroll. A remainder left over from the
       ratio in effect before a step or CPI change is in that ratio's units;
       it is worth less than one count either way, so it is simply carried
       on. */
    int64_t value = (int64_t)event->value * mul;
    if (remainder) {
        value += *remainder;
    }

    const int64_t scaled = value / div;

    if (remainder) {
        *remainder = (int16_t)(value - scaled * div);
    }

    event->value = (int32_t)CLAMP(scaled, INT32_MIN, INT32_MAX);

    return ZMK_INPUT_PROC_CONTINUE;
}

static const struct zmk_input_processor_driver_api scale_step_driver_api = {
    .handle_event = scale_step_handle_event,
};

/* A zero divisor would fault and a zero multiplier would stop the scroll
   dead; the upper bound keeps the remainder inside the listener's int16. */
#define SCALE_STEP_CHECK_ELEM(node_id, prop, idx)                                                  \
    BUILD_ASSERT(IN_RANGE(DT_PROP_BY_IDX(node_id, prop, idx), 1, INT16_MAX),                       \
                 "scale-step: every number in scales must be between 1 and 32767");

/* The device needs no init function, but it still takes a place in the init
   order, and Zephyr fails the build when a device comes before one it points
   at in the devicetree. The CPI behavior sits at CONFIG_INPUT_INIT_PRIORITY,
   so this does too; at equal priority the order follows the devicetree. */
#define SCALE_STEP_INST(n)                                                                         \
    BUILD_ASSERT(DT_INST_PROP_LEN(n, scales) % 2 == 0,                                             \
                 "scale-step: scales must be multiplier and divisor pairs");                       \
    BUILD_ASSERT(DT_INST_PROP_LEN(n, scales) / 2 <= UINT8_MAX,                                     \
                 "scale-step: too many scales");                                                   \
    BUILD_ASSERT(DT_INST_PROP(n, initial_step) < DT_INST_PROP_LEN(n, scales) / 2,                  \
                 "scale-step: initial-step is past the end of scales");                            \
    BUILD_ASSERT(!DT_INST_NODE_HAS_PROP(n, cpi_behavior) ||                                        \
                     IN_RANGE(DT_INST_PROP_OR(n, cpi_reference, 0), 1, INT16_MAX),                 \
                 "scale-step: cpi-behavior needs a cpi-reference between 1 and 32767");            \
    DT_INST_FOREACH_PROP_ELEM(n, scales, SCALE_STEP_CHECK_ELEM)                                    \
    static const uint16_t scale_step_scales_##n[] = DT_INST_PROP(n, scales);                       \
    static const uint16_t scale_step_codes_##n[] = DT_INST_PROP(n, codes);                         \
    static const struct scale_step_config scale_step_config_##n = {                                \
        .type = DT_INST_PROP(n, type),                                                             \
        .steps_len = DT_INST_PROP_LEN(n, scales) / 2,                                              \
        .scales = scale_step_scales_##n,                                                           \
        .codes_len = DT_INST_PROP_LEN(n, codes),                                                   \
        .codes = scale_step_codes_##n,                                                             \
        .cpi_behavior = COND_CODE_1(DT_INST_NODE_HAS_PROP(n, cpi_behavior),                        \
                                    (DEVICE_DT_GET(DT_INST_PHANDLE(n, cpi_behavior))), (NULL)),    \
        .cpi_reference = DT_INST_PROP_OR(n, cpi_reference, 0),                                     \
    };                                                                                             \
    static struct scale_step_data scale_step_data_##n = {                                          \
        .step = ATOMIC_INIT(DT_INST_PROP(n, initial_step)),                                        \
    };                                                                                             \
    DEVICE_DT_INST_DEFINE(n, NULL, NULL, &scale_step_data_##n, &scale_step_config_##n,             \
                          POST_KERNEL, CONFIG_INPUT_INIT_PRIORITY, &scale_step_driver_api);

DT_INST_FOREACH_STATUS_OKAY(SCALE_STEP_INST)
