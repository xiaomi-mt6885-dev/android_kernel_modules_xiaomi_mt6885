/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SCP_CORE_H
#define J10_SCP_CORE_H

#include <linux/types.h>

struct platform_device;
struct device;

/* The owner must pin the PMIC, own this unit's ULPOSC2, provide
 * non-sleeping notification callbacks, and stop before releasing the device.
 * Never stop synchronously from a callback. Queue the fault for teardown.
 * The auto owner starts after calibration. No warm restart or runtime DVFS.
 */
struct j10_scp_client {
	struct device *pmic;
	bool prepare_sshub; /* J10 regulator consumer, disabled unless requested */
	u8 trims[3]; /* measured 196, 280, 360 MHz */
	/* Or zero all trims and supply both callbacks. Claim must
	 * serialize TOP ABIST and ULPOSC2 against every other user.
	 */
	int (*claim_meter)(void *priv);
	void (*release_meter)(void *priv);
	void *priv;
	void (*push)(void *priv, u32 wp, u64 timestamp, u64 counter);
	void (*chre)(void *priv, const u8 *data, unsigned int bytes);
	void (*fault)(void *priv, int error);
};

/* Verify the full power and oscillator path without touching mailbox
 * contents, attaching the hub or releasing reset. Must pass before using
 * prepare_sshub for a cold start in this boot.
 */
int j10_scp_core_calibrate(struct platform_device *pdev, const struct j10_scp_client *client,
			   u8 trims[3]);
int j10_scp_core_start(struct platform_device *pdev, const struct j10_scp_client *client);
int j10_scp_core_sleep(struct platform_device *pdev, bool suspend);
void j10_scp_core_stop(struct platform_device *pdev);
#endif
