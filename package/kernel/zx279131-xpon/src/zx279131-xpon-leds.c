// SPDX-License-Identifier: GPL-2.0-only

#include <linux/device.h>
#include <linux/leds.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/slab.h>

#include "zx279131-xpon-private.h"

#define ZX_XPON_LED_FAST_BLINK_MS	200
#define ZX_XPON_LED_SLOW_BLINK_MS	500

enum zx_xpon_led_state {
	ZX_XPON_LED_UNKNOWN = -1,
	ZX_XPON_LED_OFF,
	ZX_XPON_LED_FAST_BLINK,
	ZX_XPON_LED_SLOW_BLINK,
	ZX_XPON_LED_ON,
};

struct zx_xpon_leds {
	struct device *dev;
	struct led_trigger *registration;
	struct led_trigger *los;
	struct led_trigger *online;
	struct mutex lock;
	char registration_name[IFNAMSIZ + sizeof("-registration")];
	char los_name[IFNAMSIZ + sizeof("-los")];
	char online_name[IFNAMSIZ + sizeof("-online")];
	enum zx_xpon_led_state registration_state;
	enum zx_xpon_led_state los_state;
	enum zx_xpon_led_state online_state;
};

static void zx_xpon_led_apply(struct led_trigger *trigger,
			      enum zx_xpon_led_state state)
{
	if (!trigger)
		return;

	switch (state) {
	case ZX_XPON_LED_FAST_BLINK:
		led_trigger_blink(trigger, ZX_XPON_LED_FAST_BLINK_MS,
				  ZX_XPON_LED_FAST_BLINK_MS);
		break;
	case ZX_XPON_LED_SLOW_BLINK:
		led_trigger_blink(trigger, ZX_XPON_LED_SLOW_BLINK_MS,
				  ZX_XPON_LED_SLOW_BLINK_MS);
		break;
	case ZX_XPON_LED_ON:
		/* Stop any active software blink timer and hold LED steady on. */
		led_trigger_blink(trigger, 1, 0);
		break;
	case ZX_XPON_LED_OFF:
	default:
		led_trigger_event(trigger, LED_OFF);
		break;
	}
}

struct zx_xpon_leds *zx_xpon_leds_create(struct device *dev,
					 const char *pon_name)
{
	struct zx_xpon_leds *leds;

	if (!IS_ENABLED(CONFIG_LEDS_TRIGGERS))
		return NULL;

	leds = kzalloc(sizeof(*leds), GFP_KERNEL);
	if (!leds)
		return NULL;

	leds->dev = dev;
	mutex_init(&leds->lock);
	leds->registration_state = ZX_XPON_LED_UNKNOWN;
	leds->los_state = ZX_XPON_LED_UNKNOWN;
	leds->online_state = ZX_XPON_LED_UNKNOWN;
	snprintf(leds->registration_name, sizeof(leds->registration_name),
		 "%s-registration", pon_name);
	snprintf(leds->los_name, sizeof(leds->los_name), "%s-los", pon_name);
	snprintf(leds->online_name, sizeof(leds->online_name), "%s-online",
		 pon_name);

	led_trigger_register_simple(leds->registration_name,
				    &leds->registration);
	led_trigger_register_simple(leds->los_name, &leds->los);
	led_trigger_register_simple(leds->online_name, &leds->online);

	if (!leds->registration && !leds->los && !leds->online) {
		mutex_destroy(&leds->lock);
		kfree(leds);
		return NULL;
	}

	dev_info(dev, "PON LED triggers registered: %s, %s, %s\n",
		 leds->registration_name, leds->los_name, leds->online_name);
	return leds;
}

void zx_xpon_leds_destroy(void *data)
{
	struct zx_xpon_leds *leds = data;

	if (!leds)
		return;

	led_trigger_unregister_simple(leds->online);
	led_trigger_unregister_simple(leds->los);
	led_trigger_unregister_simple(leds->registration);
	mutex_destroy(&leds->lock);
	kfree(leds);
}

void zx_xpon_leds_update(struct zx_xpon *xpon)
{
	struct zx_xpon_leds *leds = xpon->leds;
	enum zx_xpon_led_state registration, los, online;
	bool line_running, optical_signal;

	if (!leds)
		return;

	line_running = READ_ONCE(xpon->lifecycle) != ZX_XPON_STOPPED;
	optical_signal = READ_ONCE(xpon->optical_signal);
	los = line_running && !optical_signal ? ZX_XPON_LED_SLOW_BLINK :
						ZX_XPON_LED_OFF;
	online = line_running && optical_signal &&
		 READ_ONCE(xpon->service_ready) ?
			 ZX_XPON_LED_ON :
			 ZX_XPON_LED_OFF;

	if (!line_running || !optical_signal) {
		registration = ZX_XPON_LED_OFF;
	} else if (READ_ONCE(xpon->active_mode_valid) &&
		   zx_xpon_mode_is_epon(READ_ONCE(xpon->active_mode))) {
		registration = READ_ONCE(xpon->epon.mpcp_state) ==
					       ZX_EPON_MPCP_REGISTERED ?
				       ZX_XPON_LED_ON :
				       ZX_XPON_LED_FAST_BLINK;
	} else {
		switch (READ_ONCE(xpon->onu_state)) {
		case ZX_XGPON_O5:
			registration = ZX_XPON_LED_ON;
			break;
		case ZX_XGPON_O4:
			registration = ZX_XPON_LED_SLOW_BLINK;
			break;
		case ZX_XGPON_O1:
		case ZX_XGPON_O2_3:
		default:
			registration = ZX_XPON_LED_FAST_BLINK;
			break;
		}
	}

	mutex_lock(&leds->lock);
	if (leds->los_state != los) {
		leds->los_state = los;
		zx_xpon_led_apply(leds->los, los);
	}
	if (leds->registration_state != registration) {
		leds->registration_state = registration;
		zx_xpon_led_apply(leds->registration, registration);
	}
	if (leds->online_state != online) {
		leds->online_state = online;
		zx_xpon_led_apply(leds->online, online);
	}
	mutex_unlock(&leds->lock);
}
