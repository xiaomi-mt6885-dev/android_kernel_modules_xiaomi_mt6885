// SPDX-License-Identifier: GPL-2.0-only
/* Compile the stock Cezanne constants with their original host ABI.
 * No register programming, EEPROM accesses or kernel hooks are included.
 */
#include <assert.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;

#include "kd_camera_typedef.h"
#include "kd_imgsensor.h"
#include "kd_imgsensor_define.h"
#include "kd_imgsensor_errcode.h"
#include "imx682sunnymipiraw_Sensor.h"
#define pr_debug(...)
#include "stock-mode.h"

#define ABI(type, bytes) _Static_assert(sizeof(struct type) == bytes, #type)
ABI(ACDK_SENSOR_INFO_STRUCT, 296);
ABI(ACDK_SENSOR_RESOLUTION_INFO_STRUCT, 108);
ABI(SENSOR_WINSIZE_INFO_STRUCT, 32);
ABI(ACDK_SENSOR_FEATURECONTROL_STRUCT, 24);
ABI(IMAGESENSOR_GETINFO_STRUCT, 24);
ABI(IMGSENSOR_SENSOR_LIST, 48);

static void bytes(const char *name, const void *data, size_t size)
{
	const unsigned char *p = data;

	printf("static const unsigned char %s[%zu] = {", name, size);
	for (size_t i = 0; i < size; ++i) {
		if (!(i % 12))
			printf("\n\t");
		printf("0x%02x,", p[i]);
	}
	puts("\n};");
}

int main(void)
{
	struct ACDK_SENSOR_INFO_STRUCT info;
	struct ACDK_SENSOR_CONFIG_STRUCT config = {};
	struct ACDK_SENSOR_RESOLUTION_INFO_STRUCT res;
	struct imgsensor_info_struct *s = &imgsensor_info;
	const struct imgsensor_mode_struct *modes[] = {
		&s->pre, &s->cap, &s->normal_video, &s->hs_video, &s->slim_video,
		&s->custom1, &s->custom2, &s->custom3, &s->custom4,
	};
	unsigned char *p = (unsigned char *)&info;

	assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__);
	assert(MSDK_SCENARIO_ID_MAX == 20 && MSDK_SCENARIO_ID_CUSTOM4 == 8);
	assert(SENSOR_FEATURE_SET_DRIVER == 3107 && SENSOR_FEATURE_GET_CROP_INFO == 3081);
	assert(SENSOR_FEATURE_GET_DEFAULT_FRAME_RATE_BY_SCENARIO == 3059);
	assert(SENSOR_FEATURE_GET_MIPI_PIXEL_RATE == 3111);
	assert(SENSOR_FEATURE_GET_PIXEL_CLOCK_FREQ_BY_SCENARIO == 3129);
	assert(SENSOR_FEATURE_GET_PERIOD_BY_SCENARIO == 3130);
	assert(SENSOR_FEATURE_GET_GAIN_RANGE_BY_SCENARIO == 3133);
	assert(SENSOR_FEATURE_GET_BASE_GAIN_ISO_AND_STEP == 3134);
	assert(SENSOR_FEATURE_GET_MIN_SHUTTER_BY_SCENARIO == 3135);
	assert(s->sensor_id == 0x0682 && s->sensor_mode_num == 9);
	assert(!strcmp(SENSOR_DRVNAME_IMX682SUNNY_MIPI_RAW, "imx682sunny_mipi_raw"));
	memset(&info, 0, sizeof(info));
	memset(&res, 0, sizeof(res));
	/* Follow adopt_CAMERA_HW_GetInfo2 in the stock v1_1/imgsensor.c. */
	for (int i = 0; i < MSDK_SCENARIO_ID_MAX; ++i) {
		size_t pos = offsetof(struct ACDK_SENSOR_INFO_STRUCT, SensorGrabStartX_PRV);

		assert(!get_info(i, &info, &config));
		memcpy(p + pos + i * 4, &info.SensorGrabStartX, 2);
		memcpy(p + pos + i * 4 + 2, &info.SensorGrabStartY, 2);
		if (i < MSDK_SCENARIO_ID_CUSTOM1) {
			p[offsetof(struct ACDK_SENSOR_INFO_STRUCT,
				   MIPIDataLowPwr2HSSettleDelayM0) + i] =
				info.MIPIDataLowPwr2HighSpeedSettleDelayCount;
			p[offsetof(struct ACDK_SENSOR_INFO_STRUCT,
				   IMGSENSOR_DPCM_TYPE_PRE) + i] = info.DPCM_INFO;
		}
	}
	assert(!get_resolution(&res));
	assert(info.SensorModeNum == 9 && info.SensorClockFreq == 24);
	assert(info.SensorMIPILaneNumber == SENSOR_MIPI_3_LANE && info.MIPIsensorType == MIPI_CPHY);
	assert(res.SensorPreviewWidth == 4624 && res.SensorPreviewHeight == 3472);
	assert(res.SensorCustom4Width == 9248 && res.SensorCustom4Height == 6944);
	puts("/* SPDX-License-Identifier: GPL-2.0-only */");
	bytes("j10_info", &info, sizeof(info));
	bytes("j10_resolution", &res, sizeof(res));
	printf("#define J10_CLOCK_OFFSET %zu\n", offsetof(struct ACDK_SENSOR_INFO_STRUCT,
							  SensorClockFreq));
	printf("#define J10_MODES_OFFSET %zu\n", offsetof(struct ACDK_SENSOR_INFO_STRUCT,
							  SensorModeNum));
	assert(s->min_gain && s->max_gain >= s->min_gain && s->gain_step);
	assert(s->min_gain_iso && s->min_shutter);
	printf("static const struct j10_exposure j10_ae = { %u, %u, %u, %u, %u, %u, %u };\n",
	       s->min_gain, s->max_gain, s->min_gain_iso, s->gain_step, s->gain_type,
	       s->min_shutter, J10_STOCK_EXP_STEP);
	puts("static const struct j10_mode j10_modes[] = {");
	for (int i = 0; i < 9; ++i) {
		const struct imgsensor_mode_struct *m = modes[i];
		const unsigned char *crop = (const unsigned char *)&imgsensor_winsize_info[i];

		assert(m->linelength <= UINT16_MAX && m->framelength <= UINT16_MAX);
		assert(m->framelength && m->linelength && m->pclk && m->mipi_pixel_rate);
		printf("\t{ %u, %u, %u, %u, {", m->pclk, m->framelength << 16 | m->linelength,
		       m->mipi_pixel_rate, m->max_framerate);
		for (int j = 0; j < 32; ++j)
			printf("%u,", crop[j]);
		puts("} },");
	}
	puts("};");
	return ferror(stdout);
}
