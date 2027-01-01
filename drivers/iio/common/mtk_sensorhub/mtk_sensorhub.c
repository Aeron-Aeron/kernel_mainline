// SPDX-License-Identifier: GPL-2.0
/*
 * Sensors behind the SCP of MediaTek SoCs
 *
 * The motion, light and proximity sensors of many MediaTek phones are wired to
 * the SCP, a small RISC-V core with its own firmware. The boot loader puts the
 * firmware in place, Linux only has to start it. Commands and events go through
 * two hardware mailboxes, the samples through a ring buffer in reserved memory.
 */

#include <linux/bits.h>
#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/iio/buffer.h>
#include <linux/iio/iio.h>
#include <linux/iio/kfifo_buf.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/string_choices.h>
#include <linux/timekeeping.h>
#include <linux/workqueue.h>

#include <clocksource/arm_arch_timer.h>

/* Core registers */
#define SCP_RSTN_CLR			0x00
#define SCP_WDT_IRQ			0x30
#define SCP_DRAM_ADDR			0x44
#define SCP_DRAM_SIZE			0x48
#define SCP_CUR_FREQ			0x50
#define SCP_MON_PC			0x80

/* Configuration registers */
#define SCP_TO_SPM			0x94

/* Infracfg registers to keep the SCP awake */
#define INFRA_IRQ_SET			0xb14
#define INFRA_IRQ_CLR			0xb18
#define INFRA_IRQ_KEY			0xa0
#define INFRA_AWAKE_LOCK		BIT(0)
#define INFRA_AWAKE_UNLOCK		BIT(1)

/* Mailboxes: 256 bytes of data, then the interrupt registers */
#define MBOX_SET			0x100
#define MBOX_CLR			0x10c

/* Mailbox 1: state of the firmware */
#define MBOX1_ERROR_IRQ			BIT(10)
#define MBOX1_ERROR_DATA		0x50
#define MBOX1_ERROR_SIZE		40
#define MBOX1_READY_IRQ			BIT(15)
#define MBOX1_READY_DATA		0x78

/* Mailbox 2: messages in both directions */
#define MBOX2_SEND_IRQ			BIT(0)
#define MBOX2_SEND_DATA			0x00
#define MBOX2_SEND_WORDS		34
#define MBOX2_RECV_IRQ			BIT(17)
#define MBOX2_RECV_DATA			0x88
#define MBOX2_RECV_WORDS		30
#define MBOX2_HEADER_WORDS		2

enum hub_msg_id {
	HUB_MSG_PACKET = 1,
	HUB_MSG_PACKET_DONE,
	HUB_MSG_SENSOR,
	HUB_MSG_START,
};

/* HUB_MSG_SENSOR */
#define HUB_SENSOR_MSG_WORDS		12

enum hub_action {
	HUB_SET_CONFIG = 4,
	HUB_SET_CUST,
	HUB_NOTIFY,
	HUB_SET_TIMESTAMP = 8,
};

enum hub_event {
	HUB_EVENT_INIT_DONE,
	HUB_EVENT_FIFO_FULL,
	HUB_EVENT_DATA = 4,
};

#define HUB_CUST_GET_INFO		12

struct hub_sensor_msg {
	u8 id;
	u8 action;
	u8 event;		/* error code in answers */
	u8 reserved;
	union {
		__le32 words[HUB_SENSOR_MSG_WORDS - 1];
		struct {
			__le32 buffer;
			__le32 buffer_size;
			__le32 pad;
			__le64 time;
			__le64 counter;
		} __packed config;
		struct {
			__le32 pad;
			__le32 write_pos;
		} data;
		struct {
			__le32 action;
			char name[16];
		} info;
	};
};
static_assert(sizeof(struct hub_sensor_msg) == HUB_SENSOR_MSG_WORDS * 4);

/* HUB_MSG_PACKET */
#define HUB_PACKET_SYNC			0x31
#define HUB_PACKET_ACK			0
#define HUB_PACKET_NACK			1
#define HUB_PACKET_BUSY			2
#define HUB_PACKET_WRITE		0x1091
#define HUB_PACKET_TRIES		10

struct hub_packet {
	u8 sync;
	__le32 seq;
	__le32 reason;
	u8 len;
	u8 data[];
} __packed;

#define HUB_CONFIG_EVENT		0x300

enum hub_config_cmd {
	HUB_CONFIG_DISABLE,
	HUB_CONFIG_ENABLE,
	HUB_CONFIG_DATA = 3,
};

struct hub_config {
	__le32 event;
	__le64 latency;
	__le32 rate;		/* in 1/1024 Hz */
	u8 type;
	u8 cmd;
	__le16 flags;
} __packed;

/* HUB_CONFIG_DATA of the light sensor */
struct hub_light_config {
	struct hub_config config;
	__le32 offset;
	__le32 scale;		/* in 1/1000 */
	__le32 reserved[4];
} __packed;

/* Sample ring buffer */
struct hub_fifo {
	__le32 read_pos;
	__le32 write_pos;
	__le32 size;
	__le32 reserved;
	u8 data[];
};

struct hub_sample {
	u8 id;
	u8 action;
	u8 reserved[2];
	__le64 time;
	__le32 values[8];
} __packed;
static_assert(sizeof(struct hub_sample) == 44);

/* The start of the shared memory belongs to the voice wake-up */
#define HUB_FIFO_OFFSET			0x4e300
#define HUB_FIFO_SIZE			0x100000

struct hub_sensor_info {
	u8 type;
	const char *name;
	const struct iio_chan_spec *channels;
	int num_channels;
	int scale[2];
};

struct hub_sensor {
	struct mtk_hub *hub;
	const struct hub_sensor_info *info;
	struct mutex lock;
	struct completion sample;
	struct delayed_work idle;
	bool enabled;
	bool streaming;
	u32 rate;
	u32 calibscale;
	s32 values[3];
	struct {
		s32 values[3];
		aligned_s64 time;
	} scan;
};

#define HUB_MAX_ID			32

struct mtk_hub {
	struct device *dev;
	void __iomem *cfg;
	void __iomem *core;
	void __iomem *mbox1;
	void __iomem *mbox2;
	struct regmap *infracfg;
	struct clk *clk;
	phys_addr_t mem_phys;
	resource_size_t mem_size;
	struct hub_fifo __iomem *fifo;
	struct work_struct start_work;

	struct mutex send_lock;		/* the outgoing mailbox */
	struct mutex request_lock;	/* one question at a time */
	struct completion init_done;
	struct completion answered;
	struct completion packet_done;
	struct hub_sensor_msg answer;
	u8 packet[MBOX2_RECV_WORDS * 4];
	unsigned int packet_len;
	u32 seq;

	struct iio_dev *sensors[HUB_MAX_ID];
};

static int hub_awake(struct mtk_hub *hub, u32 bit)
{
	u32 val;
	int ret;

	regmap_write(hub->infracfg, INFRA_IRQ_SET, INFRA_IRQ_KEY | bit);
	ret = regmap_read_poll_timeout(hub->infracfg, INFRA_IRQ_SET, val,
				       !(val & bit), 10, 10000);
	regmap_write(hub->infracfg, INFRA_IRQ_CLR, INFRA_IRQ_KEY | bit);

	return ret;
}

static int hub_send(struct mtk_hub *hub, enum hub_msg_id id, const void *data,
		    unsigned int len)
{
	u32 msg[MBOX2_SEND_WORDS] = { id, len };
	u32 val;
	int ret;

	if (len > sizeof(msg) - MBOX2_HEADER_WORDS * 4)
		return -EMSGSIZE;

	memcpy(&msg[MBOX2_HEADER_WORDS], data, len);

	guard(mutex)(&hub->send_lock);

	ret = hub_awake(hub, INFRA_AWAKE_LOCK);
	if (ret) {
		dev_err_ratelimited(hub->dev, "the SCP does not wake up\n");
		return ret;
	}

	ret = readl_poll_timeout(hub->mbox2 + MBOX_SET, val,
				 !(val & MBOX2_SEND_IRQ), 50, 50000);
	if (!ret) {
		__iowrite32_copy(hub->mbox2 + MBOX2_SEND_DATA, msg,
				 MBOX2_HEADER_WORDS + DIV_ROUND_UP(len, 4));
		writel(MBOX2_SEND_IRQ, hub->mbox2 + MBOX_SET);
	}

	hub_awake(hub, INFRA_AWAKE_UNLOCK);

	return ret;
}

static int hub_request(struct mtk_hub *hub, struct hub_sensor_msg *msg)
{
	u8 action = msg->action;
	int ret;

	guard(mutex)(&hub->request_lock);

	reinit_completion(&hub->answered);
	ret = hub_send(hub, HUB_MSG_SENSOR, msg, sizeof(*msg));
	if (ret)
		return ret;

	if (!wait_for_completion_timeout(&hub->answered, msecs_to_jiffies(500)))
		return -ETIMEDOUT;

	*msg = hub->answer;
	if (msg->action != action)
		return -EPROTO;

	return msg->event ? -EIO : 0;
}

static u32 hub_crc(const u8 *data, unsigned int len)
{
	u32 crc = ~0;
	unsigned int i, bit;

	/* CRC-32 without reflection, fed with little endian words */
	for (i = 0; i < len; i += 4) {
		u32 word = 0;

		memcpy(&word, data + i, min(len - i, 4));
		crc ^= word;
		for (bit = 0; bit < 32; bit++)
			crc = (crc << 1) ^ (crc & BIT(31) ? 0x04c11db7 : 0);
	}

	return crc;
}

static int hub_wait_packet(struct mtk_hub *hub, u32 seq, u32 *reason)
{
	struct hub_packet *packet = (void *)hub->packet;
	u32 len, crc;
	int ret;

	if (!wait_for_completion_timeout(&hub->packet_done,
					 msecs_to_jiffies(200)))
		return -ETIMEDOUT;

	len = hub->packet_len;
	if (len < sizeof(*packet) + sizeof(crc) ||
	    len != sizeof(*packet) + packet->len + sizeof(crc)) {
		ret = -EPROTO;
	} else {
		memcpy(&crc, &packet->data[packet->len], sizeof(crc));
		if (crc != hub_crc(hub->packet, len - sizeof(crc)) ||
		    le32_to_cpu(packet->seq) != seq)
			ret = -EPROTO;
		else
			ret = 0;
	}

	*reason = le32_to_cpu(packet->reason);

	/* The firmware only sends the next packet after this */
	hub_send(hub, HUB_MSG_PACKET_DONE, &len, sizeof(len));

	return ret;
}

static int hub_write_packet(struct mtk_hub *hub, const void *data, u8 len)
{
	u8 buf[MBOX2_SEND_WORDS * 4] = { };
	struct hub_packet *packet = (void *)buf;
	unsigned int size = sizeof(*packet) + len;
	u32 crc, reason;
	int ret = 0, i;

	guard(mutex)(&hub->request_lock);

	packet->sync = HUB_PACKET_SYNC;
	packet->seq = cpu_to_le32(++hub->seq);
	packet->reason = cpu_to_le32(HUB_PACKET_WRITE);
	packet->len = len;
	memcpy(packet->data, data, len);
	crc = hub_crc(buf, size);
	memcpy(buf + size, &crc, sizeof(crc));

	for (i = 0; i < HUB_PACKET_TRIES; i++) {
		if (i)
			msleep(20);

		reinit_completion(&hub->packet_done);
		ret = hub_send(hub, HUB_MSG_PACKET, buf, size + sizeof(crc));
		if (ret)
			continue;

		/* The answer may come with or without an acknowledgment first */
		ret = hub_wait_packet(hub, hub->seq, &reason);
		if (!ret && reason == HUB_PACKET_ACK)
			ret = hub_wait_packet(hub, hub->seq, &reason);
		if (ret)
			continue;

		if (reason != HUB_PACKET_NACK && reason != HUB_PACKET_BUSY)
			break;
		ret = -EBUSY;
	}

	return ret;
}

static int hub_sensor_set(struct hub_sensor *sensor, bool enable)
{
	struct hub_config config = {
		.event = cpu_to_le32(HUB_CONFIG_EVENT),
		.rate = cpu_to_le32(sensor->rate * 1024),
		.type = sensor->info->type,
		.cmd = enable ? HUB_CONFIG_ENABLE : HUB_CONFIG_DISABLE,
	};
	int ret;

	lockdep_assert_held(&sensor->lock);

	if (enable && !sensor->enabled)
		reinit_completion(&sensor->sample);

	ret = hub_write_packet(sensor->hub, &config, sizeof(config));
	if (ret) {
		dev_err(sensor->hub->dev, "%s: could not turn it %s: %d\n",
			sensor->info->name, str_on_off(enable), ret);
		return ret;
	}
	sensor->enabled = enable;

	return 0;
}

/* Without a scale the firmware reports darkness all the time */
static int hub_light_set_scale(struct hub_sensor *sensor, u32 scale)
{
	struct hub_light_config light = {
		.config.event = cpu_to_le32(HUB_CONFIG_EVENT),
		.config.type = sensor->info->type,
		.config.cmd = HUB_CONFIG_DATA,
		.scale = cpu_to_le32(scale),
	};
	int ret;

	ret = hub_write_packet(sensor->hub, &light, sizeof(light));
	if (!ret)
		sensor->calibscale = scale;

	return ret;
}

static void hub_sensor_idle(struct work_struct *work)
{
	struct hub_sensor *sensor = container_of(to_delayed_work(work),
						 struct hub_sensor, idle);

	guard(mutex)(&sensor->lock);

	if (sensor->enabled && !sensor->streaming)
		hub_sensor_set(sensor, false);
}

static int hub_read_raw(struct iio_dev *indio_dev,
			const struct iio_chan_spec *chan, int *val, int *val2,
			long mask)
{
	struct hub_sensor *sensor = iio_priv(indio_dev);
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		scoped_guard(mutex, &sensor->lock) {
			/* Stay on for a while, the next read is likely near */
			if (!sensor->streaming)
				mod_delayed_work(system_dfl_wq, &sensor->idle,
						 msecs_to_jiffies(3000));
			if (!sensor->enabled) {
				ret = hub_sensor_set(sensor, true);
				if (ret)
					return ret;
			}
		}
		if (!wait_for_completion_timeout(&sensor->sample,
						 msecs_to_jiffies(1000)))
			return -ETIMEDOUT;
		*val = READ_ONCE(sensor->values[chan->scan_index]);
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SCALE:
		*val = sensor->info->scale[0];
		*val2 = sensor->info->scale[1];
		return IIO_VAL_FRACTIONAL;
	case IIO_CHAN_INFO_CALIBSCALE:
		*val = sensor->calibscale;
		*val2 = 1000;
		return IIO_VAL_FRACTIONAL;
	case IIO_CHAN_INFO_SAMP_FREQ:
		*val = sensor->rate;
		return IIO_VAL_INT;
	default:
		return -EINVAL;
	}
}

static int hub_write_raw(struct iio_dev *indio_dev,
			 const struct iio_chan_spec *chan, int val, int val2,
			 long mask)
{
	struct hub_sensor *sensor = iio_priv(indio_dev);

	guard(mutex)(&sensor->lock);

	switch (mask) {
	case IIO_CHAN_INFO_CALIBSCALE:
		if (val < 0 || val > 100 || val2 < 0 || (!val && val2 < 1000))
			return -EINVAL;
		return hub_light_set_scale(sensor, val * 1000 + val2 / 1000);
	case IIO_CHAN_INFO_SAMP_FREQ:
		if (val < 1 || val > 400)
			return -EINVAL;
		sensor->rate = val;
		return sensor->enabled ? hub_sensor_set(sensor, true) : 0;
	default:
		return -EINVAL;
	}
}

static const struct iio_info hub_iio_info = {
	.read_raw = hub_read_raw,
	.write_raw = hub_write_raw,
};

static int hub_buffer_enable(struct iio_dev *indio_dev)
{
	struct hub_sensor *sensor = iio_priv(indio_dev);
	int ret;

	guard(mutex)(&sensor->lock);

	ret = hub_sensor_set(sensor, true);
	if (!ret)
		sensor->streaming = true;

	return ret;
}

static int hub_buffer_disable(struct iio_dev *indio_dev)
{
	struct hub_sensor *sensor = iio_priv(indio_dev);

	guard(mutex)(&sensor->lock);

	sensor->streaming = false;

	return hub_sensor_set(sensor, false);
}

static const struct iio_buffer_setup_ops hub_buffer_ops = {
	.postenable = hub_buffer_enable,
	.predisable = hub_buffer_disable,
};

#define HUB_CHANNEL(_type, _index, _info)				\
	.type = _type,							\
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) | (_info),		\
	.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),		\
	.info_mask_shared_by_all = BIT(IIO_CHAN_INFO_SAMP_FREQ),	\
	.scan_index = _index,						\
	.scan_type = {							\
		.sign = 's',						\
		.realbits = 32,						\
		.storagebits = 32,					\
	}

#define HUB_AXIS(_type, _axis)						\
	{								\
		.modified = 1,						\
		.channel2 = IIO_MOD_##_axis,				\
		HUB_CHANNEL(_type, IIO_MOD_##_axis - IIO_MOD_X, 0),	\
	}

#define HUB_AXES(_type)							\
	{								\
		HUB_AXIS(_type, X),					\
		HUB_AXIS(_type, Y),					\
		HUB_AXIS(_type, Z),					\
		IIO_CHAN_SOFT_TIMESTAMP(3),				\
	}

#define HUB_SINGLE(_type, _info)					\
	{								\
		{ HUB_CHANNEL(_type, 0, _info) },			\
		IIO_CHAN_SOFT_TIMESTAMP(1),				\
	}

static const struct iio_chan_spec hub_accel_channels[] = HUB_AXES(IIO_ACCEL);
static const struct iio_chan_spec hub_gyro_channels[] = HUB_AXES(IIO_ANGL_VEL);
static const struct iio_chan_spec hub_magn_channels[] = HUB_AXES(IIO_MAGN);
static const struct iio_chan_spec hub_light_channels[] =
	HUB_SINGLE(IIO_LIGHT, BIT(IIO_CHAN_INFO_CALIBSCALE));
static const struct iio_chan_spec hub_prox_channels[] =
	HUB_SINGLE(IIO_PROXIMITY, 0);

#define HUB_SENSOR(_type, _name, _channels, _scale, _scale2)		\
	{								\
		.type = _type,						\
		.name = _name,						\
		.channels = _channels,					\
		.num_channels = ARRAY_SIZE(_channels),			\
		.scale = { _scale, _scale2 },				\
	}

#define HUB_TYPE_LIGHT			5
#define HUB_TYPE_PROXIMITY		8

static const struct hub_sensor_info hub_sensors[] = {
	HUB_SENSOR(1, "accel", hub_accel_channels, 1, 1000),
	HUB_SENSOR(2, "magn", hub_magn_channels, 1, 10000),
	HUB_SENSOR(4, "gyro", hub_gyro_channels, 1, 1000000),
	HUB_SENSOR(HUB_TYPE_LIGHT, "light", hub_light_channels, 1, 1),
	HUB_SENSOR(HUB_TYPE_PROXIMITY, "proximity", hub_prox_channels, 1, 1),
};

static void hub_report(struct mtk_hub *hub, const struct hub_sample *sample,
		       s64 time)
{
	struct iio_dev *indio_dev;
	struct hub_sensor *sensor;
	int i;

	if (sample->id >= HUB_MAX_ID || sample->action)
		return;

	indio_dev = READ_ONCE(hub->sensors[sample->id]);
	if (!indio_dev)
		return;

	sensor = iio_priv(indio_dev);
	for (i = 0; i < ARRAY_SIZE(sensor->values); i++)
		WRITE_ONCE(sensor->values[i], le32_to_cpu(sample->values[i]));

	complete_all(&sensor->sample);

	if (sensor->streaming) {
		memcpy(sensor->scan.values, sensor->values,
		       sizeof(sensor->values));
		iio_push_to_buffers_with_ts(indio_dev, &sensor->scan,
					    sizeof(sensor->scan), time);
	}
}

static void hub_read_fifo(struct mtk_hub *hub, u32 write_pos)
{
	struct hub_fifo __iomem *fifo = hub->fifo;
	u32 size = readl(&fifo->size), pos = readl(&fifo->read_pos);
	s64 time = ktime_get_boottime_ns();
	struct hub_sample sample;

	if (write_pos > size || pos > size || write_pos % sizeof(sample) ||
	    pos % sizeof(sample)) {
		dev_err_ratelimited(hub->dev, "bad position in the buffer: %u %u\n",
				    pos, write_pos);
		writel(0, &fifo->read_pos);
		return;
	}

	while (pos != write_pos) {
		if (pos == size) {
			pos = 0;
			continue;
		}
		memcpy_fromio(&sample, fifo->data + pos, sizeof(sample));
		hub_report(hub, &sample, time);
		pos += sizeof(sample);
	}

	writel(pos, &fifo->read_pos);
}

static void hub_sensor_message(struct mtk_hub *hub, const void *data)
{
	const struct hub_sensor_msg *msg = data;

	if (msg->action != HUB_NOTIFY) {
		hub->answer = *msg;
		complete(&hub->answered);
		return;
	}

	switch (msg->event) {
	case HUB_EVENT_INIT_DONE:
		complete(&hub->init_done);
		break;
	case HUB_EVENT_FIFO_FULL:
	case HUB_EVENT_DATA:
		hub_read_fifo(hub, le32_to_cpu(msg->data.write_pos));
		break;
	}
}

static irqreturn_t hub_message_irq(int irq, void *data)
{
	struct mtk_hub *hub = data;
	u32 msg[MBOX2_RECV_WORDS];
	u32 status = readl(hub->mbox2 + MBOX_CLR);

	if (!(status & MBOX2_RECV_IRQ)) {
		writel(status, hub->mbox2 + MBOX_CLR);
		return status ? IRQ_HANDLED : IRQ_NONE;
	}

	__ioread32_copy(msg, hub->mbox2 + MBOX2_RECV_DATA, ARRAY_SIZE(msg));
	writel(status, hub->mbox2 + MBOX_CLR);
	writel(0xff, hub->cfg + SCP_TO_SPM);

	switch (msg[0]) {
	case HUB_MSG_PACKET:
		hub->packet_len = min(msg[1], sizeof(msg) - MBOX2_HEADER_WORDS * 4);
		memcpy(hub->packet, &msg[MBOX2_HEADER_WORDS], hub->packet_len);
		complete(&hub->packet_done);
		break;
	case HUB_MSG_SENSOR:
		hub_sensor_message(hub, &msg[MBOX2_HEADER_WORDS]);
		break;
	default:
		dev_dbg(hub->dev, "unknown message %u\n", msg[0]);
	}

	return IRQ_HANDLED;
}

static irqreturn_t hub_state_irq(int irq, void *data)
{
	struct mtk_hub *hub = data;
	u32 status = readl(hub->mbox1 + MBOX_CLR);

	if (status & MBOX1_ERROR_IRQ) {
		u32 error[MBOX1_ERROR_SIZE / 4 + 1] = { };

		__ioread32_copy(error, hub->mbox1 + MBOX1_ERROR_DATA,
				MBOX1_ERROR_SIZE / 4);
		dev_warn(hub->dev, "firmware reports error %u, sensor %u: %s\n",
			 error[0], error[1], (char *)&error[2]);
	}

	if (status & MBOX1_READY_IRQ)
		queue_work(system_dfl_wq, &hub->start_work);

	writel(status, hub->mbox1 + MBOX_CLR);
	writel(0xff, hub->cfg + SCP_TO_SPM);

	return status ? IRQ_HANDLED : IRQ_NONE;
}

static irqreturn_t hub_crash_irq(int irq, void *data)
{
	struct mtk_hub *hub = data;

	dev_err(hub->dev, "the firmware crashed at %#x\n",
		readl(hub->core + SCP_MON_PC));
	disable_irq_nosync(irq);

	return IRQ_HANDLED;
}

static int hub_set_buffer(struct mtk_hub *hub)
{
	struct hub_sensor_msg msg = {
		.action = HUB_SET_CONFIG,
		.config.buffer = cpu_to_le32(hub->mem_phys + HUB_FIFO_OFFSET),
	};
	u32 size = HUB_FIFO_SIZE - sizeof(*hub->fifo);

	writel(0, &hub->fifo->read_pos);
	writel(0, &hub->fifo->write_pos);
	writel(rounddown(size, sizeof(struct hub_sample)), &hub->fifo->size);

	return hub_request(hub, &msg);
}

static int hub_set_time(struct mtk_hub *hub)
{
	struct hub_sensor_msg msg = {
		.action = HUB_SET_TIMESTAMP,
		.config.time = cpu_to_le64(ktime_get_boottime_ns()),
		.config.counter = cpu_to_le64(__arch_counter_get_cntvct()),
	};

	return hub_request(hub, &msg);
}

static int hub_add_sensor(struct mtk_hub *hub, const struct hub_sensor_info *info)
{
	struct hub_sensor_msg msg = {
		.id = info->type - 1,
		.action = HUB_SET_CUST,
		.info.action = cpu_to_le32(HUB_CUST_GET_INFO),
	};
	struct iio_dev *indio_dev;
	struct hub_sensor *sensor;
	int ret;

	/* The firmware knows many sensors, but the board only has some */
	ret = hub_request(hub, &msg);
	if (ret)
		return ret == -EIO ? 0 : ret;

	indio_dev = devm_iio_device_alloc(hub->dev, sizeof(*sensor));
	if (!indio_dev)
		return -ENOMEM;

	sensor = iio_priv(indio_dev);
	sensor->hub = hub;
	sensor->info = info;
	sensor->rate = 50;
	mutex_init(&sensor->lock);
	init_completion(&sensor->sample);
	INIT_DELAYED_WORK(&sensor->idle, hub_sensor_idle);

	indio_dev->name = info->name;
	indio_dev->info = &hub_iio_info;
	indio_dev->channels = info->channels;
	indio_dev->num_channels = info->num_channels;
	indio_dev->modes = INDIO_DIRECT_MODE;

	if (info->type == HUB_TYPE_LIGHT) {
		ret = hub_light_set_scale(sensor, 1000);
		if (ret)
			return ret;
	}

	ret = devm_iio_kfifo_buffer_setup(hub->dev, indio_dev, &hub_buffer_ops);
	if (ret)
		return ret;

	WRITE_ONCE(hub->sensors[info->type - 1], indio_dev);

	dev_info(hub->dev, "%s: %.16s\n", info->name, msg.info.name);

	return devm_iio_device_register(hub->dev, indio_dev);
}

static void hub_start(struct work_struct *work)
{
	struct mtk_hub *hub = container_of(work, struct mtk_hub, start_work);
	u32 zero = 0;
	int ret, i;

	ret = hub_send(hub, HUB_MSG_START, &zero, sizeof(zero));
	if (ret)
		goto err;

	if (!wait_for_completion_timeout(&hub->init_done,
					 msecs_to_jiffies(10000))) {
		ret = -ETIMEDOUT;
		goto err;
	}

	ret = hub_set_buffer(hub);
	if (ret)
		goto err;

	ret = hub_set_time(hub);
	if (ret)
		goto err;

	for (i = 0; i < ARRAY_SIZE(hub_sensors); i++) {
		ret = hub_add_sensor(hub, &hub_sensors[i]);
		if (ret)
			dev_err(hub->dev, "%s: %d\n", hub_sensors[i].name, ret);
	}

	return;

err:
	dev_err(hub->dev, "the sensors do not start: %d\n", ret);
}

static int hub_request_irq(struct platform_device *pdev, const char *name,
			   irq_handler_t handler)
{
	int irq = platform_get_irq_byname(pdev, name);

	if (irq < 0)
		return irq;

	return devm_request_threaded_irq(&pdev->dev, irq, NULL, handler,
					 IRQF_ONESHOT, name,
					 platform_get_drvdata(pdev));
}

static int mtk_hub_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mtk_hub *hub;
	struct resource res;
	void __iomem *sram;
	int ret;

	hub = devm_kzalloc(dev, sizeof(*hub), GFP_KERNEL);
	if (!hub)
		return -ENOMEM;

	hub->dev = dev;
	platform_set_drvdata(pdev, hub);
	mutex_init(&hub->send_lock);
	mutex_init(&hub->request_lock);
	init_completion(&hub->init_done);
	init_completion(&hub->answered);
	init_completion(&hub->packet_done);
	INIT_WORK(&hub->start_work, hub_start);

	sram = devm_platform_ioremap_resource_byname(pdev, "sram");
	if (IS_ERR(sram))
		return PTR_ERR(sram);

	hub->cfg = devm_platform_ioremap_resource_byname(pdev, "cfg");
	if (IS_ERR(hub->cfg))
		return PTR_ERR(hub->cfg);

	hub->core = devm_platform_ioremap_resource_byname(pdev, "core");
	if (IS_ERR(hub->core))
		return PTR_ERR(hub->core);

	hub->mbox1 = devm_platform_ioremap_resource_byname(pdev, "mbox1");
	if (IS_ERR(hub->mbox1))
		return PTR_ERR(hub->mbox1);

	hub->mbox2 = devm_platform_ioremap_resource_byname(pdev, "mbox2");
	if (IS_ERR(hub->mbox2))
		return PTR_ERR(hub->mbox2);

	hub->infracfg = syscon_regmap_lookup_by_phandle(dev->of_node,
							"mediatek,infracfg");
	if (IS_ERR(hub->infracfg))
		return dev_err_probe(dev, PTR_ERR(hub->infracfg), "no infracfg\n");

	ret = of_reserved_mem_region_to_resource(dev->of_node, 0, &res);
	if (ret)
		return dev_err_probe(dev, ret, "no shared memory\n");

	hub->mem_phys = res.start;
	hub->mem_size = resource_size(&res);
	if (hub->mem_size < HUB_FIFO_OFFSET + HUB_FIFO_SIZE)
		return dev_err_probe(dev, -EINVAL, "shared memory too small\n");

	hub->fifo = devm_ioremap_wc(dev, hub->mem_phys + HUB_FIFO_OFFSET,
				    HUB_FIFO_SIZE);
	if (!hub->fifo)
		return -ENOMEM;

	hub->clk = devm_clk_get_enabled(dev, NULL);
	if (IS_ERR(hub->clk))
		return dev_err_probe(dev, PTR_ERR(hub->clk), "no clock\n");

	/* The firmware starts with its interrupt vectors */
	if (!readl(sram))
		return dev_err_probe(dev, -ENODEV,
				     "the boot loader did not load the firmware\n");

	ret = hub_request_irq(pdev, "mbox1", hub_state_irq);
	if (ret)
		return ret;

	ret = hub_request_irq(pdev, "mbox2", hub_message_irq);
	if (ret)
		return ret;

	ret = hub_request_irq(pdev, "wdt", hub_crash_irq);
	if (ret)
		return ret;

	writel(hub->mem_phys, hub->core + SCP_DRAM_ADDR);
	writel(hub->mem_size, hub->core + SCP_DRAM_SIZE);
	writel(1, hub->core + SCP_RSTN_CLR);

	return 0;
}

static const struct of_device_id mtk_hub_of_match[] = {
	{ .compatible = "mediatek,mt6877-sensorhub" },
	{ }
};
MODULE_DEVICE_TABLE(of, mtk_hub_of_match);

static struct platform_driver mtk_hub_driver = {
	.probe = mtk_hub_probe,
	.driver = {
		.name = "mtk-sensorhub",
		.of_match_table = mtk_hub_of_match,
		/* The firmware can only be started once */
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(mtk_hub_driver);

MODULE_DESCRIPTION("MediaTek SCP sensor hub driver");
MODULE_LICENSE("GPL");
