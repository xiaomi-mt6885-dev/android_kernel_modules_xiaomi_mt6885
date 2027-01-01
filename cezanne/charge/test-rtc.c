// SPDX-License-Identifier: GPL-2.0-only
/* Replay stock MT6359P RTC readings against the production UI handlers. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
struct mtk_gauge {
	struct { bool rtc_invalid, is_bat_plugout; u8 gspare3_reg; } hw_status;
};
struct mtk_gauge_sysfs_field_info;
static bool j10 = true;
static u8 saved;
static int writes;

#define bm_debug(gm, ...) do { if (0) printf(__VA_ARGS__); } while (0)
#define bm_err bm_debug

static bool of_machine_is_compatible(const char *name)
{
	return j10 && !strcmp(name, "xiaomi,cezanne");
}

static u8 get_rtc_spare_fg_value(struct mtk_gauge *gauge)
{
	return saved;
}

static void set_rtc_spare_fg_value(struct mtk_gauge *gauge, u8 val)
{
	saved = val;
	writes++;
}

#include "rtc.inc"

int main(void)
{
	struct mtk_gauge g = {};
	int ui;

	saved = 0x9b;
	assert(!rtc_ui_soc_get(&g, NULL, &ui) && ui == 27);
	assert(rtc_ui_soc_set(&g, NULL, ui) == 1 && !writes);
	assert(rtc_ui_soc_set(&g, NULL, 28) == 1 && saved == 0x9c && writes == 1);
	for (int flags = 0; flags < 4; flags++) {
		g.hw_status.rtc_invalid = flags & 1;
		g.hw_status.is_bat_plugout = flags & 2;
		for (int raw = 0; raw <= 255; raw++) {
			bool valid = !flags && raw >= 128 && raw <= 228;

			g.hw_status.gspare3_reg = raw;
			for (int con0 = 0; con0 < 128; con0++) {
				int internal = con0, boot_ui = 0;

				assert(j10_boot_soc(&g, &boot_ui, &internal) == valid);
				assert(boot_ui == (valid ? raw - 128 : 0));
				assert(internal == (valid && (!con0 || con0 > 100) ? boot_ui : con0));
			}
			saved = raw;
			assert(!rtc_ui_soc_get(&g, NULL, &ui));
			assert(ui == (valid ? raw - 128 : 0));
			for (int v = -1; v <= 101; v++) {
				saved = raw;
				writes = 0;
				int ret = rtc_ui_soc_set(&g, NULL, v);

				if (v < 0 || v > 100)
					assert(ret == -ERANGE && !writes && saved == raw);
				else if (!valid)
					assert(ret == -ENODATA && !writes && saved == raw);
				else
					assert(ret == 1 && saved == v + 128 && writes == (v != ui));
			}
		}
	}
	j10 = false;
	saved = 42;
	assert(!rtc_ui_soc_get(&g, NULL, &ui) && ui == 42);
	assert(rtc_ui_soc_set(&g, NULL, 27) == 1 && saved == 27);
	puts("PASS J10 RTC validity, pack continuity, 256 RTC x 128 CON0 values, write limits and non-J10");
}
