// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne MT6360 TCPC observer. Never bind or configure the controller. */
#include <linux/bitfield.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/usb/tcpci.h>

#define J10_TCPC_PATH "/i2c5@11F00000/usb_type_c@4e"
#define J10_MT6360_VID 0x29cf
#define J10_MT6360_PID 0x6360

/* Same mode registers in both MT6360 drivers. MT_ST1[5] is used
 * for VBUS by 6.12. The 4.14 driver only checks the TCPCI status.
 */
#define MT6360_REG_MODE_CTRL2 0x8f
#define MT6360_REG_MODE_CTRL3 0x90
#define MT6360_REG_MT_ST1 0x9b
#define MT6360_SHIPPING_OFF BIT(5)
#define MT6360_PD_BG_EN BIT(7)
#define MT6360_LPWR_EN BIT(3)
#define MT6360_PD_IREF_EN BIT(2)
#define MT6360_VBUS_DET_EN BIT(1)
#define MT6360_BMCIO_OSC_EN BIT(0)
#define MT6360_ST_VBUS_VALID BIT(5)
#define MT6360_ST_VBUS_SAFE0V BIT(1)
#define J10_ACTIVE (MT6360_PD_BG_EN | MT6360_PD_IREF_EN | MT6360_VBUS_DET_EN | MT6360_BMCIO_OSC_EN)

struct j10_cc {
	int role, cc, power, mode2, mode3, st1;
};

static int j10_read_status(struct i2c_client *client, struct j10_cc *s)
{
	s->role = i2c_smbus_read_byte_data(client, TCPC_ROLE_CTRL);
	if (s->role < 0)
		return s->role;
	s->cc = i2c_smbus_read_byte_data(client, TCPC_CC_STATUS);
	if (s->cc < 0)
		return s->cc;
	s->power = i2c_smbus_read_byte_data(client, TCPC_POWER_STATUS);
	if (s->power < 0)
		return s->power;
	s->mode2 = i2c_smbus_read_byte_data(client, MT6360_REG_MODE_CTRL2);
	if (s->mode2 < 0)
		return s->mode2;
	s->mode3 = i2c_smbus_read_byte_data(client, MT6360_REG_MODE_CTRL3);
	if (s->mode3 < 0)
		return s->mode3;
	s->st1 = i2c_smbus_read_byte_data(client, MT6360_REG_MT_ST1);
	return s->st1 < 0 ? s->st1 : 0;
}

static int j10_sample(struct i2c_client *client, struct j10_cc *s)
{
	struct j10_cc second;
	int ret;

	if (client->adapter->nr != 5 || client->addr != 0x4e ||
	    (client->flags & (I2C_CLIENT_TEN | I2C_CLIENT_PEC | I2C_CLIENT_SCCB)))
		return -ENODEV;
	if (!i2c_check_functionality(client->adapter,
				    I2C_FUNC_SMBUS_READ_BYTE_DATA | I2C_FUNC_SMBUS_READ_WORD_DATA))
		return -EOPNOTSUPP;

	ret = i2c_smbus_read_word_data(client, TCPC_VENDOR_ID);
	if (ret != J10_MT6360_VID)
		return ret < 0 ? ret : -ENODEV;
	ret = i2c_smbus_read_word_data(client, TCPC_PRODUCT_ID);
	if (ret != J10_MT6360_PID)
		return ret < 0 ? ret : -ENODEV;

	ret = j10_read_status(client, s);
	if (ret)
		return ret;
	ret = j10_read_status(client, &second);
	if (ret)
		return ret;
	if (s->role != second.role || s->cc != second.cc || s->power != second.power ||
	    s->mode2 != second.mode2 || s->mode3 != second.mode3 || s->st1 != second.st1)
		return -EAGAIN;
	return 0;
}

/* Only decode the remote Rp on an unambiguous, powered sink connection.
 * This is independent of BC1.2 detection and conveys no negotiated PD limit.
 */
static const char *j10_rp(const struct j10_cc *s, int cc1, int cc2)
{
	static const char * const rp[] = { "unknown", "default", "1.5A", "3A" };
	int term;

	if (!(s->mode2 & MT6360_SHIPPING_OFF) || (s->mode3 & MT6360_LPWR_EN) ||
	    (s->mode3 & J10_ACTIVE) != J10_ACTIVE || (s->st1 & MT6360_ST_VBUS_SAFE0V))
		return "unknown";
	if (s->power & (TCPC_POWER_STATUS_UNINIT | TCPC_POWER_STATUS_SOURCING_VBUS |
			TCPC_POWER_STATUS_DBG_ACC_CON) ||
	    !(s->power & TCPC_POWER_STATUS_VBUS_PRES) ||
	    (s->cc & TCPC_CC_STATUS_TOGGLING) || !!cc1 == !!cc2)
		return "unknown";
	if (s->role & TCPC_ROLE_CTRL_DRP) {
		if (!(s->cc & TCPC_CC_STATUS_TERM))
			return "unknown";
	} else {
		term = cc1 ? FIELD_GET(TCPC_ROLE_CTRL_CC1, s->role) :
			     FIELD_GET(TCPC_ROLE_CTRL_CC2, s->role);
		if (term != TCPC_ROLE_CTRL_CC_RD)
			return "unknown";
	}
	return rp[cc1 ?: cc2];
}

static int j10_status(char *buf, const struct kernel_param *kp)
{
	struct device_node *node;
	struct i2c_client *client;
	struct j10_cc s;
	int cc1, cc2, ret = -ENODEV;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	node = of_find_node_by_path(J10_TCPC_PATH);
	if (!node)
		return -ENODEV;
	if (!of_device_is_available(node) || !of_device_is_compatible(node, "mediatek,usb_type_c"))
		goto put_node;
	client = of_find_i2c_device_by_node(node);
	if (!client)
		goto put_node;
	ret = -EBUSY;
	if (device_trylock(&client->dev)) {
		if (!device_is_registered(&client->dev) || client->dev.of_node != node)
			ret = -ENODEV;
		else if (!client->dev.driver)
			ret = j10_sample(client, &s);
		device_unlock(&client->dev);
	}
	put_device(&client->dev);
put_node:
	of_node_put(node);
	if (ret)
		return ret;

	cc1 = FIELD_GET(TCPC_CC_STATUS_CC1, s.cc);
	cc2 = FIELD_GET(TCPC_CC_STATUS_CC2, s.cc);
	return sysfs_emit(buf,
		"role=0x%02x cc=0x%02x power=0x%02x cc1=%d cc2=%d toggling=%d "
		"vbus_det=%d vbus=%d mode2=0x%02x mode3=0x%02x st1=0x%02x "
		"lpwr=%d analog_det=%d st1_valid=%d safe0v=%d rp=%s\n",
		s.role, s.cc, s.power, cc1, cc2, !!(s.cc & TCPC_CC_STATUS_TOGGLING),
		!!(s.power & TCPC_POWER_STATUS_VBUS_DET), !!(s.power & TCPC_POWER_STATUS_VBUS_PRES),
		s.mode2, s.mode3, s.st1, !!(s.mode3 & MT6360_LPWR_EN), !!(s.mode3 & MT6360_VBUS_DET_EN),
		!!(s.st1 & MT6360_ST_VBUS_VALID), !!(s.st1 & MT6360_ST_VBUS_SAFE0V),
		j10_rp(&s, cc1, cc2));
}

static const struct kernel_param_ops j10_ops = {
	.get = j10_status,
};
module_param_cb(status, &j10_ops, NULL, 0444);
MODULE_PARM_DESC(status, "Read live J10 MT6360 Type-C pins, role and power status");

static int __init j10_init(void)
{
	return of_machine_is_compatible("xiaomi,cezanne") ? 0 : -ENODEV;
}
module_init(j10_init);

static void __exit j10_exit(void) {}
module_exit(j10_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Read-only Cezanne MT6360 Type-C observer");
