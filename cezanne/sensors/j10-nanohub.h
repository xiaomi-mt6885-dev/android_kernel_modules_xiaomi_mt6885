/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_NANOHUB_H
#define J10_NANOHUB_H

#include "j10-scp-core.h"

/* Same lifetime as the core. Supply pmic, trims, priv and fault.
 * The bridge owns the push and chre callbacks. Queue stop on fault.
 */
int j10_nanohub_start(struct platform_device *pdev, const struct j10_scp_client *owner);
int j10_nanohub_sleep(struct platform_device *pdev, bool suspend);
void j10_nanohub_stop(struct platform_device *pdev);
#endif
