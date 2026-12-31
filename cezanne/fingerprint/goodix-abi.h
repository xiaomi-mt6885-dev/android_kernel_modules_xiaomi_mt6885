/* SPDX-License-Identifier: GPL-2.0-only */
/* Control subset of J10 goodix/gf_spi_tee.h. No raw transfer or key injection. */
#ifndef J10_GOODIX_ABI_H
#define J10_GOODIX_ABI_H

#define GF_IOC_MAGIC		'g'
#define GF_IOC_INIT		_IOR(GF_IOC_MAGIC, 0, u8)
#define GF_IOC_EXIT		_IO(GF_IOC_MAGIC, 1)
#define GF_IOC_RESET		_IO(GF_IOC_MAGIC, 2)
#define GF_IOC_ENABLE_IRQ	_IO(GF_IOC_MAGIC, 3)
#define GF_IOC_DISABLE_IRQ	_IO(GF_IOC_MAGIC, 4)
#define GF_IOC_ENABLE_SPI_CLK	_IOW(GF_IOC_MAGIC, 5, u32)
#define GF_IOC_DISABLE_SPI_CLK	_IO(GF_IOC_MAGIC, 6)
#define GF_IOC_ENABLE_POWER	_IO(GF_IOC_MAGIC, 7)
#define GF_IOC_DISABLE_POWER	_IO(GF_IOC_MAGIC, 8)
#define GF_IOC_GET_FW_INFO	_IOR(GF_IOC_MAGIC, 11, u8)
#define GF_IOC_CHIP_INFO	_IOW(GF_IOC_MAGIC, 13, struct gf_ioc_chip_info)

struct gf_ioc_chip_info {
	u8 vendor_id;
	u8 mode;
	u8 operation;
	u8 reserved[5];
};

/* The J10 4.14 driver returns 29 in INIT despite the DT netlink-event of 30. */
#define GF_NETLINK_ROUTE	29
#define GF_NETLINK_IRQ		1
#define GF_NETLINK_SCREEN_OFF	2
#define GF_NETLINK_SCREEN_ON	3
#define GF_MSG_SIZE		16
#endif
