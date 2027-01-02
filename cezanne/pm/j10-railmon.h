/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_RAILMON_H
#define J10_RAILMON_H

/* Read only the active DA selector. MT6315 can otherwise return a
 * programmed voltage for a converter which is already switched off.
 */
struct j10_sense {
	const char *name;
	u32 enable, mask, status, selector;
	bool sram;
};

static const struct j10_sense j10_inputs[] = {
	{ "vproc1", 0x1440, 1, 0x149d, 0x1499, false },
	{ "vsram_proc1", 0x1e88, 1, 0x1e8c, 0x1e90, true },
	{ "vproc2", 0x1440, 4, 0x159d, 0x1599, false },
	{ "vsram_proc2", 0x1ea8, 1, 0x1eac, 0x1eb0, true },
};

struct j10_reader {
	void *priv;
	int (*read)(void *priv, u32 reg, u32 *val);
};

static inline int j10_rail_active(const struct j10_reader *io, const struct j10_sense *rail)
{
	u32 val;
	int ret;

	ret = io->read(io->priv, rail->enable, &val);
	if (ret)
		return ret;
	if (!(val & rail->mask))
		return -ENODATA;
	ret = io->read(io->priv, rail->status, &val);
	if (ret)
		return ret;
	return val & 1 ? 0 : -ENODATA;
}

static inline int j10_rail_sample(const struct j10_reader *io, unsigned int n,
				  struct j10_rail *out)
{
	const struct j10_sense *rail;
	u32 val, uv;
	int ret;

	*out = (struct j10_rail){};
	if (n >= ARRAY_SIZE(j10_inputs))
		return -EINVAL;
	rail = &j10_inputs[n];
	ret = j10_rail_active(io, rail);
	if (ret)
		return ret;
	ret = io->read(io->priv, rail->selector, &val);
	if (ret)
		return ret;
	ret = j10_rail_active(io, rail);
	if (ret)
		return ret;
	if (rail->sram) {
		if (val > 0xffff || ((val >> 8) & 127) > 111)
			return -ERANGE;
		uv = 500000 + ((val >> 8) & 127) * 6250;
	} else {
		if (!val || val >= 0xbf)
			return -ERANGE;
		uv = val * 6250;
	}
	*out = (struct j10_rail){ .enabled = 1, .on = 1, .uv = uv };
	return 0;
}

#endif
