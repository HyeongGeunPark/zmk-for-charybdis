/*
 * Copyright (c) 2026 HyeongGeun Park
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_behavior_scale_step

#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zephyr/logging/log.h>
#include <zmk/behavior.h>

#include "scale_step.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

struct behavior_scale_step_config {
    const struct device *processor;
};

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)

static const struct behavior_parameter_value_metadata param_values[] = {
    {
        .display_name = "Faster",
        .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE,
        .value = 1,
    },
    {
        .display_name = "Slower",
        .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE,
        /* Parameters are unsigned; this is how (-1) in the keymap arrives. */
        .value = (uint32_t)-1,
    },
};

static const struct behavior_parameter_metadata_set param_metadata_set[] = {{
    .param1_values = param_values,
    .param1_values_len = ARRAY_SIZE(param_values),
}};

static const struct behavior_parameter_metadata metadata = {
    .sets_len = ARRAY_SIZE(param_metadata_set),
    .sets = param_metadata_set,
};

#endif // IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)

static int on_keymap_binding_pressed(struct zmk_behavior_binding *binding,
                                     struct zmk_behavior_binding_event event) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    const struct behavior_scale_step_config *cfg = dev->config;

    if (cfg->processor == NULL) {
        return ZMK_BEHAVIOR_OPAQUE;
    }

    /* param1 is unsigned, so (-1) arrives as 0xFFFFFFFF; read it as signed. */
    zmk_input_processor_scale_step_adjust(cfg->processor, (int32_t)binding->param1);

    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_keymap_binding_released(struct zmk_behavior_binding *binding,
                                      struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

/* Locality is left at its default, the central, which is where the input
   listener and so the processor live. Nothing is sent to the halves. */
static const struct behavior_driver_api behavior_scale_step_driver_api = {
    .binding_pressed = on_keymap_binding_pressed,
    .binding_released = on_keymap_binding_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata = &metadata,
#endif // IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
};

/* Same init priority as the processor this points at; see the note there. */
#define SCALE_STEP_INST(n)                                                                         \
    static const struct behavior_scale_step_config behavior_scale_step_config_##n = {              \
        .processor = COND_CODE_1(DT_INST_NODE_HAS_PROP(n, processor),                              \
                                 (DEVICE_DT_GET(DT_INST_PHANDLE(n, processor))), (NULL)),          \
    };                                                                                             \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, &behavior_scale_step_config_##n, POST_KERNEL,     \
                            CONFIG_INPUT_INIT_PRIORITY, &behavior_scale_step_driver_api);

DT_INST_FOREACH_STATUS_OKAY(SCALE_STEP_INST)
