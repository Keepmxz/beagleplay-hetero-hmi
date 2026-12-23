/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * M4F -> A53 RPMsg (native OpenAMP, based on openamp_rsc_table sample).
 * Debug output uses printk() -> RAM console -> Linux trace0.
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/sys/printk.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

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

#define APP_TASK_STACK_SIZE 1024
#define HELLO_PERIOD_MS     1000
#define HELLO_BUFF_LEN      64

K_THREAD_STACK_DEFINE(thread_mng_stack, APP_TASK_STACK_SIZE);
K_THREAD_STACK_DEFINE(thread_tty_stack, APP_TASK_STACK_SIZE);
K_THREAD_STACK_DEFINE(thread_hello_stack, APP_TASK_STACK_SIZE);

static struct k_thread thread_mng_data;
static struct k_thread thread_tty_data;
static struct k_thread thread_hello_data;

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

static char hello_tx_buf[HELLO_BUFF_LEN];

static K_SEM_DEFINE(data_sem, 0, 1);
static K_SEM_DEFINE(data_tty_sem, 0, 1);
static K_SEM_DEFINE(tty_ready_sem, 0, 1);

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
	k_sem_give(&tty_ready_sem);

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

static void hello_thread(void *a, void *b, void *c)
{
	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	int count = 0;
	int ret;

	k_sem_take(&tty_ready_sem, K_FOREVER);
	/* Local ept exists; wait until Linux announces its endpoint address
	 * for "rpmsg-tty" (NS message) so dest_addr becomes valid.
	 */
	while (tty_ept.dest_addr == RPMSG_ADDR_ANY) {
		k_sleep(K_MSEC(50));
	}

	printk("M4: endpoint bound addr=0x%x dest=0x%x, start hello\n",
	       tty_ept.addr, tty_ept.dest_addr);

	while (1) {
		snprintf(hello_tx_buf, sizeof(hello_tx_buf),
			 "Hello from M4! count=%d\n", count++);
		ret = rpmsg_send(&tty_ept, hello_tx_buf, strlen(hello_tx_buf));
		if (ret) {
			printk("M4: rpmsg_send failed: %d\n", ret);
		} else {
			printk("M4: sent: %s", hello_tx_buf);
		}
		k_sleep(K_MSEC(HELLO_PERIOD_MS));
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
	printk("M4: main start (rpmsg hello)\n");

	k_thread_create(&thread_mng_data, thread_mng_stack, APP_TASK_STACK_SIZE,
			rpmsg_mng_thread, NULL, NULL, NULL,
			K_PRIO_COOP(8), 0, K_NO_WAIT);
	k_thread_create(&thread_tty_data, thread_tty_stack, APP_TASK_STACK_SIZE,
			tty_thread, NULL, NULL, NULL,
			K_PRIO_COOP(7), 0, K_NO_WAIT);
	k_thread_create(&thread_hello_data, thread_hello_stack, APP_TASK_STACK_SIZE,
			hello_thread, NULL, NULL, NULL,
			K_PRIO_COOP(6), 0, K_NO_WAIT);
	return 0;
}
