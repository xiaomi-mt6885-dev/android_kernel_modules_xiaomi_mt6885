// SPDX-License-Identifier: GPL-2.0-only
#include "../gm30-restore.h"

int main(void)
{
	const char *stage;
	int ret = gm30_restore(&stage);

	fprintf(stderr, "GM30 restore stage=%s rc=%d\n", stage, ret);
	return ret ? 1 : 0;
}
