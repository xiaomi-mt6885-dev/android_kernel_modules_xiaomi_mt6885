// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne DRV8846, based on the 4.14 ti-drv8846 ABI and board routing. */
#include <linux/compat.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
#include "j10-pwm.h"
#include "travel.h"

static_assert(sizeof(struct motor64) == 40);
static_assert(sizeof(struct motor32) == 28);

static bool arm_motion;
module_param(arm_motion, bool, 0400);
MODULE_PARM_DESC(arm_motion, "Allow binding only for an attended travel test");

struct motor {
	struct kref ref;
	struct mutex lock;
	struct miscdevice misc;
	struct pwm_device *pwm;
	struct gpio_desc *sleep, *power, *dir;
	struct delayed_work next;
	wait_queue_head_t wait;
	struct motion move;
	ktime_t deadline;
	enum motor_state state;
	int fault;
	bool open, done, suspended, removed;
};

static void free_motor(struct kref *ref)
{
	kfree(container_of(ref, struct motor, ref));
}

static void stop_locked(struct motor *m, int err)
{
	int ret;

	if (m->state == STOP)
		return;
	gpiod_set_value_cansleep(m->sleep, 0);
	gpiod_set_value_cansleep(m->power, 0);
	ret = j10_pwm_burst(m->pwm, false, 0);
	m->fault = err ?: ret;
	m->state = STOP;
	m->done = true;
	wake_up_interruptible(&m->wait);
}

static int start_phase(struct motor *m, unsigned int ms, bool fast)
{
	int ret = j10_pwm_burst(m->pwm, fast, pulses(ms, fast));

	if (ret)
		return ret;
	/* PWM hardware bounds travel even if this work runs late. */
	if (!queue_delayed_work(system_highpri_wq, &m->next,
				msecs_to_jiffies(ms) + 1))
		return -EBUSY;
	return 0;
}

static void next_phase(struct work_struct *work)
{
	struct motor *m = container_of(to_delayed_work(work), struct motor, next);
	int ret = 0;

	mutex_lock(&m->lock);
	if (m->state == SPEEDUP) {
		ret = j10_pwm_burst(m->pwm, false, 0);
		if (!ret) {
			m->state = SLOWDOWN;
			m->deadline = ktime_add_ms(ktime_get(), m->move.slow_ms);
			ret = start_phase(m, m->move.slow_ms, false);
		}
		if (!ret)
			goto out;
	}
	stop_locked(m, ret);
out:
	mutex_unlock(&m->lock);
}

static int start_locked(struct motor *m, const struct motion *move, bool two_stage)
{
	unsigned int ms;
	int ret = plan(move, two_stage);

	if (ret)
		return ret;
	if (m->suspended || m->state != STOP)
		return -EBUSY;
	m->done = false;
	m->fault = 0;
	m->move = *move;
	m->state = two_stage ? SPEEDUP : STILL;
	gpiod_set_value_cansleep(m->dir, !move->up);
	gpiod_set_value_cansleep(m->power, 1);
	usleep_range(1000, 1500);
	gpiod_set_value_cansleep(m->sleep, 1);
	usleep_range(1000, 1500);
	ms = move->fast_ms + (two_stage ? move->slow_ms : 0);
	m->deadline = ktime_add_ms(ktime_get(), ms);
	ret = start_phase(m, move->fast_ms, true);
	if (ret)
		stop_locked(m, ret);
	return ret;
}

static long motor_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct motor *m = file->private_data;
	void __user *ptr = (void __user *)arg;
	struct motor64 a = {};
	struct motor32 b = {};
	struct motion move;
	bool set = false;
	s64 left;
	int ret = 0;

	switch (cmd) {
	case SET_AUTO(motor64):
	case SET_AUTO(motor32):
	case SET_MANUAL(motor64):
	case SET_MANUAL(motor32):
		if (copy_from_user(&move, ptr, sizeof(move)))
			return -EFAULT;
		set = true;
		break;
	case GET_STATE(motor64):
	case GET_STATE(motor32):
	case GET_TIME(motor64):
	case GET_TIME(motor32):
		break;
	default:
		return -ENOTTY;
	}
	mutex_lock(&m->lock);
	if (m->removed) {
		ret = -ENODEV;
	} else if (set) {
		ret = start_locked(m, &move, _IOC_NR(cmd) == 104);
	} else {
		left = m->state == STOP ? 0 :
			max_t(s64, 0, ktime_ms_delta(m->deadline, ktime_get()));
		a.move = b.move = m->move;
		a.state = b.state = m->state;
		a.left_ms = b.left_ms = left;
	}
	mutex_unlock(&m->lock);
	if (ret || set)
		return ret;
	if (_IOC_SIZE(cmd) == sizeof(b))
		return copy_to_user(ptr, &b, sizeof(b)) ? -EFAULT : 0;
	return copy_to_user(ptr, &a, sizeof(a)) ? -EFAULT : 0;
}

static __poll_t motor_poll(struct file *file, poll_table *wait)
{
	struct motor *m = file->private_data;
	__poll_t flags = 0;

	poll_wait(file, &m->wait, wait);
	mutex_lock(&m->lock);
	if (m->removed)
		flags = EPOLLERR | EPOLLHUP;
	else if (m->done) {
		m->done = false;
		flags = m->fault ? EPOLLERR : EPOLLIN | EPOLLRDNORM;
	}
	mutex_unlock(&m->lock);
	return flags;
}

static int motor_open(struct inode *inode, struct file *file)
{
	struct motor *m = container_of(file->private_data, struct motor, misc);
	int ret = 0;

	mutex_lock(&m->lock);
	if (m->open) {
		ret = -EBUSY;
	} else {
		kref_get(&m->ref);
		m->open = true;
		m->done = false;
		file->private_data = m;
	}
	mutex_unlock(&m->lock);
	return ret;
}

static int motor_release(struct inode *inode, struct file *file)
{
	struct motor *m = file->private_data;

	mutex_lock(&m->lock);
	stop_locked(m, -ECANCELED);
	mutex_unlock(&m->lock);
	cancel_delayed_work_sync(&m->next);
	mutex_lock(&m->lock);
	m->open = false;
	mutex_unlock(&m->lock);
	kref_put(&m->ref, free_motor);
	return 0;
}

static const struct file_operations motor_ops = {
	.owner = THIS_MODULE,
	.open = motor_open,
	.release = motor_release,
	.poll = motor_poll,
	.unlocked_ioctl = motor_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static int motor_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct gpio_desc *mode;
	struct motor *m;
	int ret;

	m = kzalloc(sizeof(*m), GFP_KERNEL);
	if (!m)
		return -ENOMEM;
	kref_init(&m->ref);
	mutex_init(&m->lock);
	init_waitqueue_head(&m->wait);
	INIT_DELAYED_WORK(&m->next, next_phase);
	m->state = STOP;
	m->pwm = devm_pwm_get(dev, NULL);
	if (IS_ERR(m->pwm)) {
		ret = PTR_ERR(m->pwm);
		goto free;
	}
	m->sleep = devm_gpiod_get(dev, "sleep", GPIOD_OUT_LOW);
	if (IS_ERR(m->sleep)) {
		ret = PTR_ERR(m->sleep);
		goto free;
	}
	m->power = devm_gpiod_get(dev, "pwren", GPIOD_OUT_LOW);
	if (IS_ERR(m->power)) {
		ret = PTR_ERR(m->power);
		goto free;
	}
	m->dir = devm_gpiod_get(dev, "dir", GPIOD_OUT_LOW);
	if (IS_ERR(m->dir)) {
		ret = PTR_ERR(m->dir);
		goto free;
	}
	mode = devm_gpiod_get(dev, "mode0", GPIOD_OUT_LOW);
	if (IS_ERR(mode)) {
		ret = PTR_ERR(mode);
		goto free;
	}
	mode = devm_gpiod_get(dev, "mode1", GPIOD_OUT_HIGH);
	if (IS_ERR(mode)) {
		ret = PTR_ERR(mode);
		goto free;
	}
	m->misc = (struct miscdevice) {
		.minor = MISC_DYNAMIC_MINOR,
		.name = "ti-drv8846",
		.fops = &motor_ops,
		.mode = 0600,
		.parent = dev,
	};
	ret = misc_register(&m->misc);
	if (ret)
		goto free;
	platform_set_drvdata(pdev, m);
	return 0;
free:
	kref_put(&m->ref, free_motor);
	return ret;
}

static int motor_suspend(struct device *dev)
{
	struct motor *m = dev_get_drvdata(dev);

	mutex_lock(&m->lock);
	m->suspended = true;
	stop_locked(m, -ECANCELED);
	mutex_unlock(&m->lock);
	cancel_delayed_work_sync(&m->next);
	return 0;
}

static int motor_resume(struct device *dev)
{
	struct motor *m = dev_get_drvdata(dev);

	mutex_lock(&m->lock);
	m->suspended = false;
	mutex_unlock(&m->lock);
	return 0;
}

static void motor_shutdown(struct platform_device *pdev)
{
	motor_suspend(&pdev->dev);
}

static void motor_remove(struct platform_device *pdev)
{
	struct motor *m = platform_get_drvdata(pdev);

	misc_deregister(&m->misc);
	mutex_lock(&m->lock);
	m->removed = true;
	stop_locked(m, -ENODEV);
	wake_up_interruptible(&m->wait);
	mutex_unlock(&m->lock);
	cancel_delayed_work_sync(&m->next);
	kref_put(&m->ref, free_motor);
}

static DEFINE_SIMPLE_DEV_PM_OPS(motor_pm, motor_suspend, motor_resume);
static const struct of_device_id motor_ids[] = {
	{ .compatible = "xiaomi,cezanne-drv8846" },
	{}
};

static struct platform_driver motor_driver = {
	.probe = motor_probe,
	.remove = motor_remove,
	.shutdown = motor_shutdown,
	.driver = {
		.name = "j10-drv8846",
		.of_match_table = motor_ids,
		.pm = pm_sleep_ptr(&motor_pm),
	},
};

/* Even pinctrl's default state must be left alone until explicitly armed. */
static int __init motor_init(void)
{
	if (!arm_motion || !of_device_is_compatible(of_root, "xiaomi,cezanne") ||
	    !of_device_is_compatible(of_root, "mediatek,mt6885"))
		return -ENODEV;
	return platform_driver_register(&motor_driver);
}
module_init(motor_init);

static void __exit motor_exit(void)
{
	platform_driver_unregister(&motor_driver);
}
module_exit(motor_exit);

MODULE_DESCRIPTION("Cezanne finite-burst DRV8846 stepper controller");
MODULE_LICENSE("GPL");
