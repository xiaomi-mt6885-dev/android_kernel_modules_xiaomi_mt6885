// SPDX-License-Identifier: GPL-2.0-only
#ifndef J10_GAUGE_READ_H
#define J10_GAUGE_READ_H

/* Read-only MT6359P values in J10 GM30 units. IDs follow battery_cezanne. */
enum j10_gauge_cmd {
	J10_CAR = 16,
	J10_PLUGOUT = 23,
	J10_SHUTDOWN_TIME = 27,
	J10_PLUGOUT_TIME = 28,
	J10_FG_INITIALIZED = 29,
	J10_ZCV = 36,
	J10_IAVG_VALID = 70,
	J10_RTC_UI_SOC = 71,
	J10_CON0_SOC = 73,
	J10_NVRAM_FAIL = 75,
	J10_RTC_INVALID = 80,
};

int j10_gauge_read(unsigned int cmd, int *out);
#endif
