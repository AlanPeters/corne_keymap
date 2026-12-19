/*
 * Copyright (c) 2026 Alan Peters
 * SPDX-License-Identifier: MIT
 *
 * Global split behavior (&cat_next) + WPM excitement controller + "cat" HYPER Easter egg.
 *
 * Protocol via binding->param1:
 *   param1 == 0    -> Manual step to next portrait (triggered by &cat_next in keymap)
 *   param1 == 1..5 -> Set exact excitement mood level (param1 - 1 => 0..4:
 *                     0=Sleep, 1=Chill, 2=Alert, 3=Zoomies, 4=HYPER)
 */

#define DT_DRV_COMPAT zmk_behavior_cat_next

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <drivers/behavior.h>
#include <zephyr/logging/log.h>

#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/wpm_state_changed.h>
#include <zmk/wpm.h>
#include <dt-bindings/zmk/hid_usage.h>
#include <dt-bindings/zmk/hid_usage_pages.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

typedef void (*zmk_cat_event_cb_t)(uint32_t param1);
static zmk_cat_event_cb_t registered_cat_cb = NULL;

void zmk_cat_next_register_cb(zmk_cat_event_cb_t cb) {
    registered_cat_cb = cb;
}

#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT)

#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static int64_t manual_override_until_ms = 0;
#endif

static int on_keymap_binding_pressed(struct zmk_behavior_binding *binding,
                                     struct zmk_behavior_binding_event event) {
#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    /* If user manually tapped &cat_next (param1 == 0), pause WPM auto-override for 10s */
    if (binding->param1 == 0) {
        manual_override_until_ms = k_uptime_get() + 10000;
    }
#endif
    if (registered_cat_cb != NULL) {
        registered_cat_cb(binding->param1);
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
 * Central-only WPM excitement engine + "cat" HYPER sugar-rush Easter egg.
 * Broadcasts exact mood (param1 = mood + 1) globally over BLE ONLY when mood changes!
 */
#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)

static uint8_t current_wpm_mood = 0;
static int8_t last_broadcast_mood = -1;
static bool hyper_boost_active = false;
static uint8_t pending_broadcast_mood = 0;

static void cat_broadcast_mood_work_cb(struct k_work *work) {
    uint8_t mood = pending_broadcast_mood;
    if ((int8_t)mood == last_broadcast_mood) {
        return;
    }
    last_broadcast_mood = (int8_t)mood;

    struct zmk_behavior_binding binding = {
        .behavior_dev = DEVICE_DT_NAME(DT_DRV_INST(0)),
        .param1 = (uint32_t)(mood + 1),
        .param2 = 0,
    };
    struct zmk_behavior_binding_event event = {
        .layer = 0,
        .position = 0,
        .timestamp = k_uptime_get(),
    };
    zmk_behavior_invoke_binding(&binding, event, true);
}

K_WORK_DEFINE(cat_broadcast_mood_work, cat_broadcast_mood_work_cb);

static void schedule_mood_broadcast(uint8_t mood) {
    if ((int8_t)mood != last_broadcast_mood) {
        pending_broadcast_mood = mood;
        k_work_submit(&cat_broadcast_mood_work);
    }
}

/* Compute mood 0..4 from WPM with 4-WPM downward hysteresis to prevent flickering */
static uint8_t wpm_to_mood(uint8_t wpm, uint8_t prev) {
    if (wpm == 0) {
        return 0;
    }
    if (wpm >= 75 || (prev >= 4 && wpm >= 70)) {
        return 4;
    }
    if (wpm >= 50 || (prev >= 3 && wpm >= 45)) {
        return 3;
    }
    if (wpm >= 25 || (prev >= 2 && wpm >= 21)) {
        return 2;
    }
    return 1;
}

#if IS_ENABLED(CONFIG_ZMK_WPM)
static int cat_wpm_listener_cb(const zmk_event_t *eh) {
    const struct zmk_wpm_state_changed *ev = as_zmk_wpm_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    current_wpm_mood = wpm_to_mood(ev->state, current_wpm_mood);

    if (!hyper_boost_active && k_uptime_get() >= manual_override_until_ms) {
        schedule_mood_broadcast(current_wpm_mood);
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(cat_wpm_mood, cat_wpm_listener_cb);
ZMK_SUBSCRIPTION(cat_wpm_mood, zmk_wpm_state_changed);
#endif /* IS_ENABLED(CONFIG_ZMK_WPM) */

/* "cat" Easter egg: jump BOTH cats to HYPER (mood 4) for 2.5 seconds, then return to WPM mood */
static uint8_t cat_seq_state = 0;

static void cat_hyper_end_work_cb(struct k_work *work) {
    hyper_boost_active = false;
    last_broadcast_mood = -1; /* Force sync back to current WPM mood */
    schedule_mood_broadcast(current_wpm_mood);
}

K_WORK_DELAYABLE_DEFINE(cat_hyper_end_work, cat_hyper_end_work_cb);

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
            hyper_boost_active = true;
            manual_override_until_ms = 0;
            last_broadcast_mood = -1; /* Always fire HYPER immediately */
            schedule_mood_broadcast(4);
            k_work_reschedule(&cat_hyper_end_work, K_MSEC(2500));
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
