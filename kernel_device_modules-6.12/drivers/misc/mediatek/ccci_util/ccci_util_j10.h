// SPDX-License-Identifier: GPL-2.0
#ifndef CCCI_UTIL_J10_H
#define CCCI_UTIL_J10_H

#include <linux/of_address.h>

/* LK creates numbered mblock nodes for these reservations on MT6885. */
static inline bool j10_md_reserved(const char *name, u64 addr, u32 size)
{
	struct device_node *parent, *node;
	struct resource res;
	bool found = false;

	if (!addr || !size || !IS_ALIGNED(addr, PAGE_SIZE))
		return false;
	parent = of_find_node_by_path("/reserved-memory");
	if (!parent)
		return false;
	for_each_available_child_of_node(parent, node) {
		if (!strstr(node->name, name) ||
		    !of_property_read_bool(node, "no-map") ||
		    of_property_read_bool(node, "reusable") ||
		    of_address_to_resource(node, 0, &res))
			continue;
		if (res.start == addr && resource_size(&res) == size) {
			found = true;
			of_node_put(node);
			break;
		}
	}
	of_node_put(parent);
	return found;
}
#endif
