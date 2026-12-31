/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SCP_SHARE_H
#define J10_SCP_SHARE_H

static inline int j10_scp_share(struct reserved_mem **out)
{
	struct device_node *np;
	struct reserved_mem *rmem;

	/* The J10 DT requests a dynamic no-map reservation. A module is too
	 * late for RESERVEDMEM_OF_DECLARE, and the DT has no fixed reg.
	 */
	np = of_find_node_by_path("/reserved-memory/reserve-memory-scp_share");
	if (!np)
		return -ENODEV;
	if (!of_device_is_available(np) ||
	    !of_device_is_compatible(np, "mediatek,reserve-memory-scp_share") ||
	    !of_property_read_bool(np, "no-map") ||
	    of_property_read_bool(np, "reusable")) {
		of_node_put(np);
		return -EINVAL;
	}
	rmem = of_reserved_mem_lookup(np);
	of_node_put(np);
	if (!rmem)
		return -ENODEV;

	/* J10 alloc-ranges plus the exclusive end of the SCP remap window. */
	if (rmem->size != 3 * SZ_1M || !IS_ALIGNED(rmem->base, SZ_16M) ||
	    rmem->base < 0x50000000 || rmem->base > 0x90000000 - rmem->size)
		return -ERANGE;

	*out = rmem;
	return 0;
}
#endif
