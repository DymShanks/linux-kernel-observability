// SPDX-License-Identifier: GPL-2.0-only
/* Synthetic platform device measuring timer callback to worker dispatch. */
#include <linux/hrtimer.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/workqueue.h>

#define NAME "lko-dispatch"
#define PERIOD_NS (10 * NSEC_PER_MSEC)

struct dispatch {
	struct hrtimer timer;
	struct work_struct work;
	spinlock_t lock;
	bool pending;
	u64 start, samples, missed, last_ns, max_ns;
};

static void dispatch_work(struct work_struct *work)
{
	struct dispatch *d = container_of(work, struct dispatch, work);
	u64 now = ktime_get_ns();
	unsigned long flags;

	spin_lock_irqsave(&d->lock, flags);
	d->last_ns = now - d->start;
	d->max_ns = max(d->max_ns, d->last_ns);
	d->samples++;
	d->pending = false;
	spin_unlock_irqrestore(&d->lock, flags);
}

static enum hrtimer_restart tick(struct hrtimer *timer)
{
	struct dispatch *d = container_of(timer, struct dispatch, timer);
	u64 now = ktime_get_ns();
	u64 periods = hrtimer_forward_now(timer, ns_to_ktime(PERIOD_NS));
	unsigned long flags;

	spin_lock_irqsave(&d->lock, flags);
	if (periods > 1)
		d->missed += periods - 1;
	if (d->pending) {
		d->missed++;
	} else {
		/* Keep the first timestamp until its worker has consumed it. */
		d->start = now;
		d->pending = true;
		schedule_work(&d->work);
	}
	spin_unlock_irqrestore(&d->lock, flags);
	return HRTIMER_RESTART;
}

#define DISPATCH_ATTR(field) \
static ssize_t field##_show(struct device *dev, struct device_attribute *attr, char *buf) \
{ \
	struct dispatch *d = dev_get_drvdata(dev); \
	unsigned long flags; \
	u64 value; \
	spin_lock_irqsave(&d->lock, flags); \
	value = d->field; \
	spin_unlock_irqrestore(&d->lock, flags); \
	return sysfs_emit(buf, "%llu\n", value); \
} \
static DEVICE_ATTR_RO(field)

DISPATCH_ATTR(samples);
DISPATCH_ATTR(missed);
DISPATCH_ATTR(last_ns);
DISPATCH_ATTR(max_ns);

static struct attribute *dispatch_attrs[] = {
	&dev_attr_samples.attr, &dev_attr_missed.attr,
	&dev_attr_last_ns.attr, &dev_attr_max_ns.attr, NULL
};
ATTRIBUTE_GROUPS(dispatch);

static int dispatch_probe(struct platform_device *pdev)
{
	struct dispatch *d;

	d = devm_kzalloc(&pdev->dev, sizeof(*d), GFP_KERNEL);
	if (!d)
		return -ENOMEM;
	platform_set_drvdata(pdev, d);
	spin_lock_init(&d->lock);
	INIT_WORK(&d->work, dispatch_work);
	hrtimer_init(&d->timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	d->timer.function = tick;
	hrtimer_start(&d->timer, ns_to_ktime(PERIOD_NS), HRTIMER_MODE_REL);
	return 0;
}

static void dispatch_remove(struct platform_device *pdev)
{
	struct dispatch *d = platform_get_drvdata(pdev);

	hrtimer_cancel(&d->timer);
	cancel_work_sync(&d->work);
}

static struct platform_driver dispatch_driver = {
	.probe = dispatch_probe,
	.remove = dispatch_remove,
	.driver = {
		.name = NAME,
		.dev_groups = dispatch_groups,
	},
};

static struct platform_device *test_device;

static int __init dispatch_init(void)
{
	int ret = platform_driver_register(&dispatch_driver);

	if (ret)
		return ret;
	test_device = platform_device_register_simple(NAME, PLATFORM_DEVID_NONE, NULL, 0);
	if (IS_ERR(test_device)) {
		platform_driver_unregister(&dispatch_driver);
		return PTR_ERR(test_device);
	}
	return 0;
}

static void __exit dispatch_exit(void)
{
	platform_device_unregister(test_device);
	platform_driver_unregister(&dispatch_driver);
}
module_init(dispatch_init);
module_exit(dispatch_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Synthetic timer to workqueue dispatch latency probe");
