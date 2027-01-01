// SPDX-License-Identifier: GPL-2.0-only
/* Replay the patched ACK codec functions with an in-memory register map. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define BIT(n) (1U << (n))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define SNDRV_PCM_STREAM_PLAYBACK 0
#define CS35L41_EXT_BOOST_NO_VSPK_SWITCH 3
#define dev_err(...) ((void)0)
typedef uint8_t u8;

struct cs35l41_hw_cfg { int valid, bst_type, dout_hiz; };
struct cs35l41_private {
	struct cs35l41_hw_cfg hw_cfg;
	unsigned int *regmap;
	bool invert;
	bool *dev;
};
struct snd_soc_dai { struct cs35l41_private *component; };
struct snd_pcm_hw_params { int width, physical_width, rate; };
struct snd_pcm_substream { int stream; };
#define snd_soc_component_get_drvdata(c) (c)
#define params_rate(p) ((p)->rate)
#define params_width(p) ((p)->width)
#define params_physical_width(p) ((p)->physical_width)
#define cs35l41_init_boost(...) 0

static unsigned int regs[0x6001];
static int fault, writes;
static bool j10;

static bool of_machine_is_compatible(const char *name)
{
	assert(!strcmp(name, "xiaomi,cezanne"));
	return j10;
}

static bool device_property_read_bool(const bool *dev, const char *name)
{
	assert(!strcmp(name, "cirrus,invert-pcm"));
	return *dev;
}

static int regmap_update_bits(unsigned int *map, unsigned int pos,
			      unsigned int mask, unsigned int val)
{
	assert(map == regs && pos < ARRAY_SIZE(regs));
	writes++;
	if (fault)
		return fault;
	map[pos] = (map[pos] & ~mask) | (val & mask);
	return 0;
}

static int regmap_set_bits(unsigned int *map, unsigned int pos, unsigned int mask)
{
	return regmap_update_bits(map, pos, mask, mask);
}

#include "amp.inc"

static void test_polarity(struct cs35l41_private *amp, bool invert)
{
	bool apply = j10 && invert;

	amp->invert = invert;
	regs[0x6000] = 0x8123;
	writes = 0;
	assert(!cs35l41_set_pdata(amp));
	assert(writes == apply);
	assert(regs[0x6000] == (apply ? 0xc123 : 0x8123));

	regs[0x6000] = 0x8123;
	fault = -EIO;
	assert(cs35l41_set_pdata(amp) == (apply ? -EIO : 0));
	assert(regs[0x6000] == 0x8123);
	fault = 0;
}

static void test_width(struct snd_soc_dai *dai, int dir, int width)
{
	struct snd_pcm_hw_params p = { width, width == 16 ? 16 : 32, 48000 };
	struct snd_pcm_substream sub = { dir };
	unsigned int slot = j10 ? p.physical_width : width;
	unsigned int wl = j10 && width > 24 ? 24 : width;

	regs[0x4808] = 0x76545678;
	regs[0x4830] = 0xf800;
	regs[0x4840] = 0xf800;
	writes = 0;
	assert(!cs35l41_pcm_hw_params(&sub, &p, dai));
	assert(writes == 3);
	assert(regs[0x4808] == (dir ? (0x76005678u | (slot << 16)) :
				      (0x00545678u | (slot << 24))));
	assert(regs[0x4830] == (0xf800u | (dir ? wl : 0)));
	assert(regs[0x4840] == (0xf800u | (dir ? 0 : wl)));
}

int main(void)
{
	struct cs35l41_private amp = {
		.hw_cfg = { .valid = 1, .dout_hiz = -1 },
		.regmap = regs,
		.dev = &amp.invert,
	};
	struct snd_soc_dai dai = { &amp };

	for (int board = 0; board <= 1; board++) {
		j10 = board;
		test_polarity(&amp, false);
		test_polarity(&amp, true);
		for (int dir = 0; dir <= 1; dir++)
			for (int width = 16; width <= 32; width += 8)
				test_width(&dai, dir, width);
	}
	puts("PASS 20 CS35L41 cases covering slot width, word length, polarity and errors");
	return 0;
}
