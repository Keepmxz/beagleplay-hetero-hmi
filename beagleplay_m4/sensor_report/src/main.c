/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * BeaglePlay M4F sensor report project.
 *
 * - Keeps the OpenAMP/RPMsg infrastructure from hello_world so Linux can
 *   talk to the M4 core over rpmsg-tty.
 * - Adds periodic polling + reporting for 4 I2C sensors on main_i2c1
 *   (Grove connector): BME280(0x76), SHT3XD(0x44), OPT3001(0x45),
 *   HDC1080(0x40, no upstream Zephyr driver -> reported as n/a).
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/sys/printk.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/sensor.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>

#include <zephyr/drivers/ipm.h>

#include <openamp/open_amp.h>
#include <metal/sys.h>
#include <metal/io.h>
#include <resource_table.h>
#include <addr_translation.h>

#if !DT_HAS_CHOSEN(zephyr_ipc_shm)
#error "Sample requires definition of shared memory for rpmsg"
#endif

#if CONFIG_IPM_MAX_DATA_SIZE > 0
#define IPM_SEND(dev, w, id, d, s) ipm_send(dev, w, id, d, s)
#else
#define IPM_SEND(dev, w, id, d, s) ipm_send(dev, w, id, NULL, 0)
#endif

#define SHM_NODE       DT_CHOSEN(zephyr_ipc_shm)
#define SHM_START_ADDR DT_REG_ADDR(SHM_NODE)
#define SHM_SIZE       DT_REG_SIZE(SHM_NODE)

#define APP_TASK_STACK_SIZE 1536

#define SENSOR_REPORT_PERIOD_MS 2000
#define SENSOR_TASK_STACK_SIZE  1536
#define SENSOR_REPORT_BUFF_LEN  384

K_THREAD_STACK_DEFINE(thread_mng_stack, APP_TASK_STACK_SIZE);
K_THREAD_STACK_DEFINE(thread_tty_stack, APP_TASK_STACK_SIZE);
K_THREAD_STACK_DEFINE(thread_sensor_stack, SENSOR_TASK_STACK_SIZE);

static struct k_thread thread_mng_data;
static struct k_thread thread_tty_data;
static struct k_thread thread_sensor_data;

static const struct device *const ipm_handle =
	DEVICE_DT_GET(DT_CHOSEN(zephyr_ipc));

static metal_phys_addr_t shm_physmap = SHM_START_ADDR;
static metal_phys_addr_t rsc_tab_physmap;

static struct metal_io_region shm_io_data;
static struct metal_io_region rsc_io_data;
static struct metal_io_region *shm_io = &shm_io_data;
static struct metal_io_region *rsc_io = &rsc_io_data;

static struct rpmsg_virtio_device rvdev;
static void *rsc_table;
static struct rpmsg_device *rpdev;

static struct rpmsg_endpoint tty_ept;
static char rx_tty_buf[64];
struct rpmsg_rcv_msg {
	void *data;
	size_t len;
};
static struct rpmsg_rcv_msg tty_msg = {.data = rx_tty_buf};

static char report_buf[SENSOR_REPORT_BUFF_LEN];
static size_t report_len;
static bool tty_ept_ready;
static bool rpmsg_bound;
static K_SEM_DEFINE(data_sem, 0, 1);
static K_SEM_DEFINE(data_tty_sem, 0, 1);

/* ------------------------------------------------------------------------- */
/* I2C sensor devices                                                        */
/* ------------------------------------------------------------------------- */

static const struct device *const bme280_dev =
	DEVICE_DT_GET_OR_NULL(DT_NODELABEL(bme280));
static const struct device *const sht3xd_dev =
	DEVICE_DT_GET_OR_NULL(DT_NODELABEL(sht3xd));
static const struct device *const opt3001_dev =
	DEVICE_DT_GET_OR_NULL(DT_NODELABEL(opt3001));

/* HDC1080: upstream Zephyr has no driver, read it directly over I2C. */
#define HDC1080_I2C_NODE  DT_NODELABEL(hdc1080)
#define HDC1080_ADDR      0x40
#define HDC1080_REG_TEMP  0x00
#define HDC1080_REG_HUM   0x01
#define HDC1080_REG_CFG   0x02

static const struct i2c_dt_spec hdc1080_spec = {
	.bus = DEVICE_DT_GET(DT_PARENT(HDC1080_I2C_NODE)),
	.addr = HDC1080_ADDR,
};

static int hdc1080_read(uint8_t reg, uint8_t *buf, size_t len)
{
	int rc;

	/* Write the register pointer (triggers a conversion), wait for the
	 * 14-bit conversion to finish, then read the result back.
	 */
	rc = i2c_write_dt(&hdc1080_spec, &reg, 1);
	if (rc < 0) {
		return rc;
	}
	k_sleep(K_MSEC(20));
	return i2c_read_dt(&hdc1080_spec, buf, len);
}

static void report_appendf(const char *fmt, ...)
{
	va_list args;
	int n;

	va_start(args, fmt);
	n = vsnprintf(report_buf + report_len, sizeof(report_buf) - report_len,
		      fmt, args);
	va_end(args);

	if (n > 0) {
		report_len += (size_t)n;
		if (report_len >= sizeof(report_buf)) {
			report_len = sizeof(report_buf) - 1;
		}
	}
}

static void hdc1080_report(void)
{
	uint8_t buf[2];
	float temp, hum;

	/* Temperature: 14-bit, 2 bytes */
	if (hdc1080_read(HDC1080_REG_TEMP, buf, 2) < 0) {
		report_appendf("SENSOR hdc1080(0x40): temp read failed\n");
		return;
	}
	temp = (float)(((uint16_t)buf[0] << 8) | buf[1]) * 165.0f / 65536.0f - 40.0f;

	/* Humidity: 14-bit, 2 bytes */
	if (hdc1080_read(HDC1080_REG_HUM, buf, 2) < 0) {
		report_appendf("SENSOR hdc1080(0x40): hum read failed\n");
		return;
	}
	hum = (float)(((uint16_t)buf[0] << 8) | buf[1]) * 100.0f / 65536.0f;

	report_appendf("SENSOR hdc1080(0x40): temp=%.2f C hum=%.2f %%RH\n", temp, hum);
}

static void sensor_report_once(void)
{
	struct sensor_value v;
	int rc;

	report_len = 0;

	if (bme280_dev != NULL && device_is_ready(bme280_dev)) {
		rc = sensor_sample_fetch(bme280_dev);
		if (rc == 0) {
			sensor_channel_get(bme280_dev, SENSOR_CHAN_AMBIENT_TEMP, &v);
			report_appendf("SENSOR bmp280(0x76): temp=%.2f C",
				       sensor_value_to_double(&v));
			sensor_channel_get(bme280_dev, SENSOR_CHAN_PRESS, &v);
			report_appendf(" press=%.2f kPa\n", sensor_value_to_double(&v));
		} else {
			report_appendf("SENSOR bmp280(0x76): fetch err %d\n", rc);
		}
	} else {
		report_appendf("SENSOR bmp280(0x76): device not ready\n");
	}

	if (sht3xd_dev != NULL && device_is_ready(sht3xd_dev)) {
		rc = sensor_sample_fetch(sht3xd_dev);
		if (rc == 0) {
			sensor_channel_get(sht3xd_dev, SENSOR_CHAN_AMBIENT_TEMP, &v);
			report_appendf("SENSOR sht30(0x44): temp=%.2f C",
				       sensor_value_to_double(&v));
			sensor_channel_get(sht3xd_dev, SENSOR_CHAN_HUMIDITY, &v);
			report_appendf(" hum=%.2f %%RH\n", sensor_value_to_double(&v));
		} else {
			report_appendf("SENSOR sht30(0x44): fetch err %d\n", rc);
		}
	} else {
		report_appendf("SENSOR sht30(0x44): device not ready\n");
	}

	if (opt3001_dev != NULL && device_is_ready(opt3001_dev)) {
		rc = sensor_sample_fetch(opt3001_dev);
		if (rc == 0) {
			sensor_channel_get(opt3001_dev, SENSOR_CHAN_LIGHT, &v);
			report_appendf("SENSOR opt3001(0x45): light=%.2f lux\n",
				       sensor_value_to_double(&v));
		} else {
			report_appendf("SENSOR opt3001(0x45): fetch err %d\n", rc);
		}
	} else {
		report_appendf("SENSOR opt3001(0x45): device not ready\n");
	}

	hdc1080_report();

	if (report_len > 0) {
		bool bound = tty_ept_ready && (tty_ept.dest_addr != RPMSG_ADDR_ANY);

		printk("%s", report_buf);

		if (bound != rpmsg_bound) {
			rpmsg_bound = bound;
			printk("M4: rpmsg-tty %s (dest=0x%x)\n",
			       bound ? "bound" : "unbound", tty_ept.dest_addr);
		}

		if (bound) {
			rc = rpmsg_send(&tty_ept, report_buf, report_len);
			if (rc != 0) {
				printk("M4: rpmsg_send failed: %d\n", rc);
			}
		}
	}
}

static void sensor_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	int rc;

	printk("M4: sensor thread start\n");

	/* Diagnostic: I2C controller init status */
	{
		const struct device *i2c_mcu = DEVICE_DT_GET(DT_NODELABEL(i2c0));

		printk("DIAG i2c0 ready=%d\n", device_is_ready(i2c_mcu));

		if (device_is_ready(i2c_mcu)) {
			/* Probe each sensor address with a raw 1-byte read */
			static const struct i2c_dt_spec probe_list[] = {
				{ .bus = DEVICE_DT_GET(DT_NODELABEL(i2c0)), .addr = 0x76 },
				{ .bus = DEVICE_DT_GET(DT_NODELABEL(i2c0)), .addr = 0x44 },
				{ .bus = DEVICE_DT_GET(DT_NODELABEL(i2c0)), .addr = 0x45 },
				{ .bus = DEVICE_DT_GET(DT_NODELABEL(i2c0)), .addr = 0x40 },
			};
			uint8_t dummy;

			for (int i = 0; i < ARRAY_SIZE(probe_list); i++) {
				rc = i2c_read_dt(&probe_list[i], &dummy, 1);
				printk("DIAG probe 0x%02x -> rc=%d\n",
				       probe_list[i].addr, rc);
			}

			/* Raw register reads to diagnose failing sensors */
			static const struct i2c_dt_spec sp_opt = {
				.bus = DEVICE_DT_GET(DT_NODELABEL(i2c0)), .addr = 0x45
			};
			static const struct i2c_dt_spec sp_sht = {
				.bus = DEVICE_DT_GET(DT_NODELABEL(i2c0)), .addr = 0x44
			};
			static const struct i2c_dt_spec sp_hdc = {
				.bus = DEVICE_DT_GET(DT_NODELABEL(i2c0)), .addr = 0x40
			};
			uint8_t txb[2];
			uint8_t rxb[8];

			printk("DIAG ready: bme280=%d sht3xd=%d opt3001=%d\n",
			       bme280_dev && device_is_ready(bme280_dev),
			       sht3xd_dev && device_is_ready(sht3xd_dev),
			       opt3001_dev && device_is_ready(opt3001_dev));

			txb[0] = 0x00;
			memset(rxb, 0, sizeof(rxb));
			rc = i2c_write_read_dt(&sp_opt, txb, 1, rxb, 2);
			printk("DIAG opt3001 reg00 rc=%d val=0x%02x%02x\n",
			       rc, rxb[0], rxb[1]);
			txb[0] = 0x01;
			memset(rxb, 0, sizeof(rxb));
			rc = i2c_write_read_dt(&sp_opt, txb, 1, rxb, 2);
			printk("DIAG opt3001 reg01 rc=%d val=0x%02x%02x\n",
			       rc, rxb[0], rxb[1]);

			txb[0] = 0xF3;
			txb[1] = 0x2D;
			memset(rxb, 0, sizeof(rxb));
			rc = i2c_write_read_dt(&sp_sht, txb, 2, rxb, 3);
			printk("DIAG sht3x status rc=%d val=%02x%02x crc=%02x\n",
			       rc, rxb[0], rxb[1], rxb[2]);
			txb[0] = 0x24;
			txb[1] = 0x00;
			rc = i2c_write_dt(&sp_sht, txb, 2);
			k_sleep(K_MSEC(20));
			memset(rxb, 0, sizeof(rxb));
			int rc2 = i2c_read_dt(&sp_sht, rxb, 6);
			printk("DIAG sht3x oneshot wr=%d rd=%d raw=%02x%02x %02x %02x%02x %02x\n",
			       rc, rc2, rxb[0], rxb[1], rxb[2], rxb[3], rxb[4], rxb[5]);
		}
	}

	while (1) {
		sensor_report_once();
		k_sleep(K_MSEC(SENSOR_REPORT_PERIOD_MS));
	}
}

/* ------------------------------------------------------------------------- */
/* OpenAMP / RPMsg (same as hello_world)                                      */
/* ------------------------------------------------------------------------- */

static void platform_ipm_callback(const struct device *dev, void *context,
				  uint32_t id, volatile void *data)
{
	k_sem_give(&data_sem);
}

static int rpmsg_recv_tty_callback(struct rpmsg_endpoint *ept, void *data,
				   size_t len, uint32_t src, void *priv)
{
	struct rpmsg_rcv_msg *msg = priv;

	rpmsg_hold_rx_buffer(ept, data);
	msg->data = data;
	msg->len = len;
	k_sem_give(&data_tty_sem);
	return RPMSG_SUCCESS;
}

static void receive_message(void)
{
	if (k_sem_take(&data_sem, K_FOREVER) == 0) {
		rproc_virtio_notified(rvdev.vdev, VRING1_ID);
	}
}

static void new_service_cb(struct rpmsg_device *rdev, const char *name,
			   uint32_t src)
{
	printk("M4: ns cb name=%s src=0x%x\n", name, src);
}

int mailbox_notify(void *priv, uint32_t id)
{
	ARG_UNUSED(priv);
	IPM_SEND(ipm_handle, 0, id, &id, 4);
	return 0;
}

static int platform_init(void)
{
	int rsc_size;
	struct metal_init_params metal_params = METAL_INIT_DEFAULTS;
	int status;

	status = metal_init(&metal_params);
	if (status) {
		printk("M4: metal_init failed: %d\n", status);
		return -1;
	}

	metal_io_init(shm_io, (void *)SHM_START_ADDR, &shm_physmap,
		      SHM_SIZE, -1, 0, addr_translation_get_ops(shm_physmap));

	rsc_table_get(&rsc_table, &rsc_size);
	rsc_tab_physmap = (uintptr_t)rsc_table;
	metal_io_init(rsc_io, rsc_table, &rsc_tab_physmap, rsc_size, -1, 0, NULL);

	if (!device_is_ready(ipm_handle)) {
		printk("M4: IPM device not ready\n");
		return -1;
	}

	ipm_register_callback(ipm_handle, platform_ipm_callback, NULL);
	status = ipm_set_enabled(ipm_handle, 1);
	if (status) {
		printk("M4: ipm_set_enabled failed: %d\n", status);
		return -1;
	}

	return 0;
}

static struct rpmsg_device *platform_create_rpmsg_vdev(void)
{
	struct fw_rsc_vdev_vring *vring_rsc;
	struct virtio_device *vdev;
	int ret;

	vdev = rproc_virtio_create_vdev(VIRTIO_DEV_DEVICE, VDEV_ID,
					rsc_table_to_vdev(rsc_table),
					rsc_io, NULL, mailbox_notify, NULL);
	if (!vdev) {
		printk("M4: failed to create vdev\n");
		return NULL;
	}

	rproc_virtio_wait_remote_ready(vdev);
	printk("M4: remote ready\n");

	vring_rsc = rsc_table_get_vring0(rsc_table);
	ret = rproc_virtio_init_vring(vdev, 0, vring_rsc->notifyid,
				      (void *)vring_rsc->da, rsc_io,
				      vring_rsc->num, vring_rsc->align);
	if (ret) {
		printk("M4: failed to init vring 0: %d\n", ret);
		return NULL;
	}

	vring_rsc = rsc_table_get_vring1(rsc_table);
	ret = rproc_virtio_init_vring(vdev, 1, vring_rsc->notifyid,
				      (void *)vring_rsc->da, rsc_io,
				      vring_rsc->num, vring_rsc->align);
	if (ret) {
		printk("M4: failed to init vring 1: %d\n", ret);
		return NULL;
	}

	ret = rpmsg_init_vdev(&rvdev, vdev, new_service_cb, shm_io, NULL);
	if (ret) {
		printk("M4: rpmsg_init_vdev failed: %d\n", ret);
		return NULL;
	}

	return rpmsg_virtio_get_rpmsg_device(&rvdev);
}

static void tty_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	int ret;

	k_sem_take(&data_tty_sem, K_FOREVER);
	printk("M4: tty thread start\n");

	tty_ept.priv = &tty_msg;
	ret = rpmsg_create_ept(&tty_ept, rpdev, "rpmsg-tty",
			       RPMSG_ADDR_ANY, RPMSG_ADDR_ANY,
			       rpmsg_recv_tty_callback, NULL);
	if (ret) {
		printk("M4: create rpmsg-tty failed: %d\n", ret);
		return;
	}
	printk("M4: rpmsg-tty created addr=0x%x\n", tty_ept.addr);
	tty_ept_ready = true;

	while (1) {
		k_sem_take(&data_tty_sem, K_FOREVER);
		if (tty_msg.len) {
			printk("M4: recv: %.*s\n", (int)tty_msg.len,
			       (char *)tty_msg.data);
			rpmsg_release_rx_buffer(&tty_ept, tty_msg.data);
		}
		tty_msg.len = 0;
		tty_msg.data = NULL;
	}
}

static void rpmsg_mng_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	int ret;

	printk("M4: rpmsg mng thread start\n");
	ret = platform_init();
	if (ret) {
		printk("M4: platform_init failed\n");
		return;
	}

	rpdev = platform_create_rpmsg_vdev();
	if (!rpdev) {
		printk("M4: create rpmsg vdev failed\n");
		return;
	}
	printk("M4: rpmsg vdev ready\n");

	k_sem_give(&data_tty_sem);

	while (1) {
		receive_message();
	}
}

int main(void)
{
	printk("M4: main start (sensor report) FW v5 [i2c_omap fix + rpmsg sensor]\n");

	k_thread_create(&thread_mng_data, thread_mng_stack, APP_TASK_STACK_SIZE,
			rpmsg_mng_thread, NULL, NULL, NULL,
			K_PRIO_COOP(8), 0, K_NO_WAIT);
	k_thread_create(&thread_tty_data, thread_tty_stack, APP_TASK_STACK_SIZE,
			tty_thread, NULL, NULL, NULL,
			K_PRIO_COOP(7), 0, K_NO_WAIT);
	k_thread_create(&thread_sensor_data, thread_sensor_stack, SENSOR_TASK_STACK_SIZE,
			sensor_thread, NULL, NULL, NULL,
			K_PRIO_COOP(5), 0, K_NO_WAIT);
	return 0;
}
