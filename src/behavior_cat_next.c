/*
 * Copyright (c) 2026 Alan Peters
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_behavior_cat_next

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <drivers/behavior.h>
#include <zephyr/logging/log.h>

#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <dt-bindings/zmk/hid_usage.h>
#include <dt-bindings/zmk/hid_usage_pages.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

typedef void (*zmk_cat_next_cb_t)(void);
static zmk_cat_next_cb_t registered_cat_next_cb = NULL;

void zmk_cat_next_register_cb(zmk_cat_next_cb_t cb) {
    registered_cat_next_cb = cb;
}

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

static int on_keymap_binding_pressed(struct zmk_behavior_binding *binding,
                                     struct zmk_behavior_binding_event event) {
    if (registered_cat_next_cb != NULL) {
        registered_cat_next_cb();
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_keymap_binding_released(struct zmk_behavior_binding *binding,
                                      struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_cat_next_driver_api = {
    .binding_pressed = on_keymap_binding_pressed,
    .binding_released = on_keymap_binding_released,
    .locality = BEHAVIOR_LOCALITY_GLOBAL,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define CAT_NEXT_INST(n)                                                                           \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_cat_next_driver_api);

DT_INST_FOREACH_STATUS_OKAY(CAT_NEXT_INST)

/*
 * Easter egg: typing "cat" (C -> A -> T, ignoring Shift/modifiers) on the
 * central half automatically invokes &cat_next globally to cycle both screens!
 */
#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)

static uint8_t cat_seq_state = 0;

static void cat_easter_egg_work_cb(struct k_work *work) {
    struct zmk_behavior_binding binding = {
        .behavior_dev = DEVICE_DT_NAME(DT_DRV_INST(0)),
        .param1 = 0,
        .param2 = 0,
    };
    struct zmk_behavior_binding_event event = {
        .layer = 0,
        .position = 0,
        .timestamp = k_uptime_get(),
    };
    zmk_behavior_invoke_binding(&binding, event, true);
}

K_WORK_DEFINE(cat_easter_egg_work, cat_easter_egg_work_cb);

static int cat_easter_egg_listener_cb(const zmk_event_t *eh) {
    const struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev == NULL || !ev->state) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (ev->usage_page != HID_USAGE_KEY) {
        cat_seq_state = 0;
        return ZMK_EV_EVENT_BUBBLE;
    }

    /* Ignore pure modifier presses (e.g. Shift for "Cat" or "CAT") */
    if (ev->keycode >= HID_USAGE_KEY_KEYBOARD_LEFTCONTROL &&
        ev->keycode <= HID_USAGE_KEY_KEYBOARD_RIGHT_GUI) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    switch (ev->keycode) {
    case HID_USAGE_KEY_KEYBOARD_C:
        cat_seq_state = 1;
        break;
    case HID_USAGE_KEY_KEYBOARD_A:
        cat_seq_state = (cat_seq_state == 1) ? 2 : 0;
        break;
    case HID_USAGE_KEY_KEYBOARD_T:
        if (cat_seq_state == 2) {
            cat_seq_state = 0;
            k_work_submit(&cat_easter_egg_work);
        } else {
            cat_seq_state = 0;
        }
        break;
    default:
        cat_seq_state = 0;
        break;
    }

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(cat_easter_egg, cat_easter_egg_listener_cb);
ZMK_SUBSCRIPTION(cat_easter_egg, zmk_keycode_state_changed);

#endif /* !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL) */

#endif /* DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT) */
