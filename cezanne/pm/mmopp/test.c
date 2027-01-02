// SPDX-License-Identifier: GPL-2.0-only
#include "mock.h"
#include "j10-mmopp.c"

static u32 ref_ddr[22], ref_vcore[22], ref_uv[4];
struct mm_freq {
	struct { unsigned long freq_step; } step_config[4];
};
#include "reference.h"

static void check_tables(void)
{
	struct j10_mm_tables t = {};
	int stock = fdt_path_offset(live, "/mmdvfs_pmqos");
	struct j10_mm_limits limits = {};
	struct j10_mmopp_plan p;
	int runs = 0;

	for (int i = 0; i < 8; ++i) {
		reference(i);
		j10_mm_bin(&t, i | 0xfffffff8);
		assert(!memcmp(t.uv, ref_uv, sizeof(ref_uv)));
	}
	for (int i = 0; i < 22; ++i) {
		assert(ref_ddr[i] == j10_corners[i].ddr);
		assert(ref_vcore[i] == j10_corners[i].vcore);
	}
	for (int d = 0; d < 10; ++d)
		limits.cap[d] = INT_MAX;
	for (int d = 0; d < 10; ++d) {
		struct mm_freq m;

		for (int s = 0; s < 4; ++s) {
			char key[48];
			int len;
			snprintf(key, sizeof(key), "%s_step%d", domains[d], s);
			const fdt32_t *row = fdt_getprop(live, stock, key, &len);
			assert(row && len == 16);
			m.step_config[s].freq_step = fdt32_to_cpu(row[0]);
			assert(tables.khz[d][s] == m.step_config[s].freq_step * 1000);
			assert(tables.source[d][s] == j10_top[fdt32_to_cpu(row[3])]);
			u32 tmp[4];
			for (int j = 0; j < 4; ++j)
				tmp[j] = fdt32_to_cpu(row[j]);
			for (int j = 0; j < 4; ++j) {
				u32 prev = tmp[j];
				tmp[j] = UINT_MAX;
				assert(j10_mm_row(&t, d, s, tmp) == -EINVAL);
				tmp[j] = prev;
			}
		}
		for (int mhz = 1; mhz <= m.step_config[0].freq_step; ++mhz) {
			int s = stock_step(&m, mhz);
			limits.floor[d] = mhz * 1000;
			for (int ddr = 0; ddr <= 7; ++ddr) {
				int c = 21;
				while (ref_vcore[c] > s || ref_ddr[c] > ddr)
					--c;
				assert(!j10_mm_solve(&tables, &limits, ddr, &p));
				assert(p.mm_requested && p.ddr_requested == (ddr < 7));
				assert(p.step == s && p.dvfsrc_opp == c);
				assert(p.vcore_opp == ref_vcore[c] && p.ddr_opp == ref_ddr[c]);
				assert(p.vcore_uv == tables.uv[p.vcore_opp]);
				++runs;
			}
		}
		limits.floor[d] = tables.khz[d][0] + 1;
		assert(j10_mm_solve(&tables, &limits, 7, &p) == -ERANGE && !p.vcore_uv);
		limits.floor[d] = 0;
	}
	printf("PASS 40 stock MM OPPs, 8 VCORE codes, 22 DVFSRC pairs, %d frequency/DDR cases\n", runs);
}

static void check_qos(void)
{
	struct j10_mmopp_plan p;
	assert(!j10_mmopp_device(10));
	assert(!j10_mmopp_device(UINT_MAX));
	assert(j10_mmopp_resolve(8, &p) == -EINVAL && !p.vcore_uv);
	for (int a = 0; a < 10; ++a) {
		struct device *dev = j10_mmopp_device(a);
		for (int b = 0; b < 10; ++b) {
			struct device *other = j10_mmopp_device(b);
			for (int i = 0; i < 4; ++i) {
				dev->qos[0] = tables.khz[a][i];
				for (int j = 0; j < 4; ++j) {
					other->qos[1] = tables.khz[b][j];
					if (i >= j) {
						assert(!j10_mmopp_resolve(7, &p));
						assert(p.step == i && p.khz[b] == tables.khz[b][i]);
					} else {
						assert(j10_mmopp_resolve(7, &p) == -ERANGE && !p.vcore_uv);
					}
				}
				other->qos[1] = INT_MAX;
			}
			dev->qos[0] = 0;
		}
		++dev->opp[3].opp.u_volt;
		assert(j10_mmopp_resolve(7, &p) == -ESTALE && !p.vcore_uv);
		--dev->opp[3].opp.u_volt;
		--dev->count;
		assert(j10_mmopp_resolve(7, &p) == -ERANGE && !p.vcore_uv);
		++dev->count;
	}
	unstable = 40;
	assert(j10_mmopp_resolve(7, &p) == -EAGAIN && !p.vcore_uv);
	printf("PASS 1600 QoS domain pairs with floors and caps, stale/missing OPPs and unstable limits\n");
}

static void clean(void)
{
	assert(!opps && !refs && !pending && !registered);
	for (int d = 0; d < 10; ++d)
		assert(!j10_mmopp_device(d));
}

int main(int argc, char **argv)
{
	assert(argc == 3);
	load_dtb(argv[1], dt);
	load_dtb(argv[2], live);
	no_tag = true;
	assert(j10_mm_init() == -EINVAL);
	clean();
	no_tag = false;
	assert(!j10_mm_init());
	assert(registered == 10 && opps == 40 && !pending && !refs);
	int points = calls;
	printf("PASS live LK bin, nominal VCORE %u/%u/%u/%u\n",
	       tables.uv[0], tables.uv[1], tables.uv[2], tables.uv[3]);
	check_tables();
	check_qos();
	j10_mm_remove();
	clean();
	for (fail = 1; fail <= points; ++fail) {
		calls = 0;
		assert(j10_mm_init() < 0);
		clean();
	}
	printf("PASS cleanup after each of %d endpoint, OPP and QoS failures\n", points);
	return 0;
}
