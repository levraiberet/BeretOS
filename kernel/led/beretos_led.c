// SPDX-License-Identifier: GPL-2.0
// LED of Intel NUC6 and NUC7 kits with a ring, through the WMI method of their firmware.
// /sys/bus/wmi/drivers/beretos_led/<guid>/{ring,button} : "brightness blink colour", read and written as numbers.
// brightness 0-100 ; blink 1: 1 Hz, 2: 0.25 Hz, 3: fade 1 Hz, 4: steady, 5: 0.5 Hz, 6: fade 0.25 Hz, 7: fade 0.5 Hz
// ring 0 off, 1 cyan, 2 pink, 3 yellow, 4 blue, 5 red, 6 green, 7 white ; button 0 off, 1 blue, 2 amber
#include <linux/acpi.h>
#include <linux/module.h>
#include <linux/wmi.h>

enum { GET = 1, SET = 2, BUTTON = 1, RING = 2 };

static int call(struct device *dev, u32 method, const u8 in[4], u8 out[4])
{
	struct acpi_buffer i = { 4, (void *)in }, o = { ACPI_ALLOCATE_BUFFER, NULL };
	union acpi_object *r;
	int e = -EIO;

	if (ACPI_FAILURE(wmidev_evaluate_method(to_wmi_device(dev), 0, method, &i, &o)))
		return -EIO;
	r = o.pointer;
	if (r && r->type == ACPI_TYPE_BUFFER && r->buffer.length >= 4) {
		memcpy(out, r->buffer.pointer, 4);
		e = out[0] == 0xe2 ? -EPERM : out[0] ? -EIO : 0; // e2 : software control is disabled in the BIOS setup
	}
	kfree(r);
	return e;
}

static ssize_t show(struct device *dev, u8 led, char *buf)
{
	u8 in[4] = { led }, out[4];
	int e = call(dev, GET, in, out);

	return e ?: sysfs_emit(buf, "%u %u %u\n", out[1], out[2], out[3]);
}

static ssize_t store(struct device *dev, u8 led, u8 colours, const char *buf, size_t n)
{
	u8 in[4] = { led }, out[4];
	int e;

	if (sscanf(buf, "%hhu %hhu %hhu", &in[1], &in[2], &in[3]) != 3 || in[1] > 100 || !in[2] || in[2] > 7 || in[3] > colours)
		return -EINVAL;
	e = call(dev, SET, in, out);
	if (!e && (out[1] || out[2]))
		e = -EIO;
	return e ?: n;
}

static ssize_t ring_show(struct device *d, struct device_attribute *a, char *b) { return show(d, RING, b); }
static ssize_t ring_store(struct device *d, struct device_attribute *a, const char *b, size_t n) { return store(d, RING, 7, b, n); }
static DEVICE_ATTR_RW(ring);
static ssize_t button_show(struct device *d, struct device_attribute *a, char *b) { return show(d, BUTTON, b); }
static ssize_t button_store(struct device *d, struct device_attribute *a, const char *b, size_t n) { return store(d, BUTTON, 3, b, n); }
static DEVICE_ATTR_RW(button);
static struct attribute *beretos_led_attrs[] = { &dev_attr_ring.attr, &dev_attr_button.attr, NULL };
ATTRIBUTE_GROUPS(beretos_led);

static int probe(struct wmi_device *w, const void *context) { return 0; }

static const struct wmi_device_id ids[] = { { "8C5DA44C-CDC3-46B3-8619-4E26D34390B7", NULL }, {} };
MODULE_DEVICE_TABLE(wmi, ids);

static struct wmi_driver led_driver = {
	.driver = { .name = "beretos_led", .dev_groups = beretos_led_groups },
	.id_table = ids,
	.probe = probe,
	.no_singleton = true,
};
module_wmi_driver(led_driver);
MODULE_DESCRIPTION("Ring and button LED of Intel NUC6 and NUC7");
MODULE_LICENSE("GPL");
