// SPDX-License-Identifier: GPL-2.0-only
/* Run the module's actual checks against stock and ported flattened trees. */
#include <assert.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <libfdt.h>
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
typedef uint32_t u32;
typedef fdt32_t __be32;
#define be32_to_cpup(p) fdt32_to_cpu(*(p))
static void *dt;
static int refs;
struct device_node { int off; uint32_t phandle; };
static struct device_node *of_find_node_by_path(const char *path)
{
	int off = fdt_path_offset(dt, path);
	struct device_node *n;

	if (off < 0)
		return NULL;
	n = malloc(sizeof(*n));
	assert(n);
	n->off = off;
	n->phandle = fdt_get_phandle(dt, off);
	refs++;
	return n;
}

static void of_node_put(struct device_node *np)
{
	if (np) {
		refs--;
		free(np);
	}
}

static bool of_device_is_compatible(const struct device_node *np, const char *compat)
{
	return !fdt_node_check_compatible(dt, np->off, compat);
}

static const void *of_get_property(const struct device_node *np, const char *key, int *len)
{
	return fdt_getprop(dt, np->off, key, len);
}

static bool of_device_is_available(const struct device_node *np)
{
	const char *s = of_get_property(np, "status", NULL);

	return !s || !strcmp(s, "okay") || !strcmp(s, "ok");
}
#include "resources.h"

static void check(const char *name, bool stock)
{
	FILE *fp = fopen(name, "rb");
	unsigned int bad = 0;
	long len;
	void *orig;
	const char *paths[] = { "/vdec@16000000", "/venc@17000000" };
	const char *keys[] = { "compatible", "reg", "iommus", "interrupts", "clocks",
			       "clock-names", "mediatek,larb", "mediatek,vcu" };
	const char *sources[] = { "/vcu@16000000", "/m4u@1411a000", "/smi_larb4@1602e000",
				  "/smi_larb7@17010000", "/vdec_gcon@1602f000",
				  "/vdec_soc_gcon@1600f000", "/venc_gcon@17000000",
				  "/venc_c1_gcon@17800000" };

	assert(fp && !fseek(fp, 0, SEEK_END));
	len = ftell(fp);
	assert(len > 0 && len < 10000000);
	rewind(fp);
	orig = malloc(len);
	dt = malloc(len + 4096);
	assert(orig && dt && fread(orig, 1, len, fp) == (size_t)len);
	fclose(fp);
	assert(!fdt_open_into(orig, dt, len + 4096));
	assert(board_dt() == !stock && codec_dt(false) && codec_dt(true) && !refs);
	for (unsigned int enc = 0; enc < 2; enc++) {
		for (unsigned int i = 0; i < ARRAY_SIZE(keys); i++) {
			int off, n;
			unsigned char *prop;

			assert(!fdt_open_into(orig, dt, len + 4096));
			off = fdt_path_offset(dt, paths[enc]);
			prop = fdt_getprop_w(dt, off, keys[i], &n);
			assert(prop && n > 0);
			for (int k = 0; k < n; k += 4) {
				prop[k] ^= 1;
				assert(!codec_dt(enc) && !refs);
				prop[k] ^= 1;
				bad++;
			}
			assert(!fdt_delprop(dt, off, keys[i]));
			assert(!codec_dt(enc) && !refs);
			bad++;
		}
	}
	for (unsigned int i = 0; i < ARRAY_SIZE(sources); i++) {
		assert(!fdt_open_into(orig, dt, len + 4096));
		int off = fdt_path_offset(dt, sources[i]);
		assert(off > 0 && !fdt_setprop_string(dt, off, "status", "disabled"));
		assert((!codec_dt(false) || !codec_dt(true)) && !refs);
		bad++;
	}
	assert(!fdt_open_into(orig, dt, len + 4096));
	assert(!fdt_setprop_u32(dt, 0, "#size-cells", 1));
	assert(!board_dt() && !refs);
	printf("PASS %s VDEC/VENC resources, %u rejected DT mutations, root guard\n",
	       stock ? "4.14" : "J10", bad);
	free(orig);
	free(dt);
}

int main(int argc, char **argv)
{
	assert(argc == 3);
	check(argv[1], true);
	check(argv[2], false);
}
