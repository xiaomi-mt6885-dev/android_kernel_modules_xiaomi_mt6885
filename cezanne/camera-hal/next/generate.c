// SPDX-License-Identifier: GPL-2.0-only
/* Run 4.14 C-PHY metadata cases at build time, never in the module. */
#define main original_metadata
#include "metadata.c"
#undef main
#define pr_info(...)
#include "stock-pd.h"

ABI(SENSOR_VC_INFO_STRUCT, 60);
ABI(SET_PD_BLOCK_INFO_T, 460);

static void stock(unsigned int feature, uint64_t *feature_data, uint32_t *feature_para_len)
{
	struct SET_PD_BLOCK_INFO_T *PDAFinfo;
	struct SENSOR_VC_INFO_STRUCT *pvcinfo;
	uint32_t *feature_data_32 = (void *)feature_data;
	uint32_t *feature_return_para_32 = feature_data_32;

	switch (feature) {
#include "stock-cases.h"
	default:
		assert(0);
	}
}

static unsigned int query(unsigned int feature, int mode)
{
	uint32_t len = 16, value = ~0U;
	uint64_t slots[2] = { mode, (uintptr_t)&value };

	stock(feature, slots, &len);
	assert(len == 16 && value != ~0U);
	return value;
}

int main(void)
{
	struct SET_PD_BLOCK_INFO_T empty_pd = {};
	struct SENSOR_VC_INFO_STRUCT empty_vc = {};

	assert(SENSOR_FEATURE_GET_VC_INFO == 3082 && SENSOR_FEATURE_GET_PDAF_INFO == 3086);
	assert(SENSOR_FEATURE_GET_SENSOR_PDAF_CAPACITY == 3089);
	assert(SENSOR_FEATURE_GET_OFFSET_TO_START_OF_EXPOSURE == 3128);
	assert(SENSOR_FEATURE_GET_BINNING_TYPE == 3131);
	assert(SENSOR_FEATURE_GET_FRAME_CTRL_INFO_BY_SCENARIO == 3137);
	assert(SENSOR_FEATURE_GET_AWB_REQ_BY_SCENARIO == 3138);
	assert(!DPHY_2LANE && imgsensor_info.sensor_id == 0x682);
	assert(imgsensor_pd_info_binning.i4BlockNumX == 574);
	assert(imgsensor_pd_info_binning.i4BlockNumY == 215);
	assert(SENSOR_VC_INFO[0].VC0_SIZEH == 4000 && SENSOR_VC_INFO[0].VC0_SIZEV == 3000);
	bytes("j10_pd", &imgsensor_pd_info_binning, sizeof(empty_pd));
	bytes("j10_vc", &SENSOR_VC_INFO[0], sizeof(empty_vc));
	puts("static const struct j10_extra_mode j10_extra_modes[] = {");
	for (unsigned int i = 0; i < 9; ++i) {
		struct SET_PD_BLOCK_INFO_T pd = {};
		struct SENSOR_VC_INFO_STRUCT vc = {};
		uint64_t data[3] = { i, (uintptr_t)&pd, 0 };
		uint32_t len = 16;
		unsigned int cap = query(SENSOR_FEATURE_GET_SENSOR_PDAF_CAPACITY, i);
		unsigned int awb = query(SENSOR_FEATURE_GET_AWB_REQ_BY_SCENARIO, i);
		unsigned int delay = query(SENSOR_FEATURE_GET_OFFSET_TO_START_OF_EXPOSURE, i);

		assert(cap == (i <= 5 && i != 3) && awb == (i == 7) && delay == 6435000);
		stock(SENSOR_FEATURE_GET_PDAF_INFO, data, &len);
		assert(!memcmp(&pd, cap ? &imgsensor_pd_info_binning : &empty_pd, sizeof(pd)));
		data[1] = (uintptr_t)&vc;
		stock(SENSOR_FEATURE_GET_VC_INFO, data, &len);
		assert(!memcmp(&vc, cap ? &SENSOR_VC_INFO[0] : &empty_vc, sizeof(vc)));
		uint64_t bin[2] = { 0, i };
		stock(SENSOR_FEATURE_GET_BINNING_TYPE, bin, &len);
		assert(len == 4 && bin[0] == ((i == 3 || i == 6) ? 2 : 1));
		len = sizeof(data);
		stock(SENSOR_FEATURE_GET_FRAME_CTRL_INFO_BY_SCENARIO, data, &len);
		assert(len == 24 && data[1] == 1 && data[2] == 48);
		printf(" { %u, %u, %u, %u, %u, %u },\n", cap, awb, delay,
		       (unsigned int)bin[0], (unsigned int)data[1], (unsigned int)data[2]);
	}
	puts("};");
	return ferror(stdout);
}
