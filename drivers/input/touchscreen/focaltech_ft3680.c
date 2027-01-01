// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * FocalTech FT3680 SPI touchscreen driver
 *
 * The SPI framing and touch report layout are based on FocalTech's FT3680
 * Android driver. Firmware update and vendor-specific debug features are
 * intentionally not included here.
 */

#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/iio/iio.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/input/touchscreen.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/pm.h>
#include <linux/pm_wakeup.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/spi/spi.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>

#include <drm/drm_panel.h>

#define FT3680_MAX_TOUCHES		10
#define FT3680_POINT_LEN		6
#define FT3680_TOUCH_DATA_LEN		(FT3680_MAX_TOUCHES * FT3680_POINT_LEN + 2)

#define FT3680_SPI_RETRIES		3
#define FT3680_SPI_DUMMY_LEN		3
#define FT3680_SPI_HEADER_LEN		4
#define FT3680_SPI_CRC_LEN		2
#define FT3680_SPI_READ			(BIT(7) | BIT(5))
#define FT3680_SPI_STATUS_ERROR		0xa0

#define FT3680_REG_TOUCH_DATA		0x01
#define FT3680_REG_PALM_MODE		0x9a
#define FT3680_REG_PALM_STATE		0x9b
#define FT3680_REG_CHIP_ID_H		0xa3
#define FT3680_REG_POWER_MODE		0xa5
#define FT3680_REG_CHIP_ID_L		0x9f
#define FT3680_REG_GESTURE_TYPES	0xcf
#define FT3680_REG_GESTURE_MODE		0xd0
#define FT3680_REG_GESTURE_ID		0xd3
#define FT3680_CHIP_ID_H		0x56
#define FT3680_CHIP_ID_L		0x62
#define FT3680_PALM_MODE_ON		0x05
#define FT3680_POWER_MODE_SLEEP		0x03
#define FT3680_GESTURE_TYPE_DOUBLE_TAP	BIT(0)
#define FT3680_GESTURE_DOUBLE_TAP	0x24

#define FT3680_WAKE_TIMEOUT_MS		500
#define FT3680_PROXIMITY_IDLE_MS	3000
#define FT3680_GESTURE_WAKE_MS		1000

#define FT3680_CMD_START		0x55
#define FT3680_CMD_READ_BOOT_ID		0x90
#define FT3680_CMD_SET_PRAM_ADDR	0xad
#define FT3680_CMD_WRITE_PRAM		0xae
#define FT3680_CMD_CALC_ECC		0xcc
#define FT3680_CMD_READ_ECC		0xcd
#define FT3680_CMD_START_APP		0x08

#define FT3680_FW_NAME			"focaltech_ts_fw.bin"
#define FT3680_FW_INFO_OFFSET		0x100
#define FT3680_FW_PACKET_SIZE		4000

#define FT3680_EVENT_DOWN		0
#define FT3680_EVENT_UP			1
#define FT3680_EVENT_CONTACT		2

struct ft3680 {
	struct spi_device *spi;
	struct input_dev *input;
	struct touchscreen_properties prop;
	struct regulator *avdd;
	struct regulator *iovdd;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *dvdd_gpio;
	struct mutex lock; /* Serialize SPI transfers. */
	struct mutex state_lock; /* Protects the fields below */
	struct drm_panel_follower follower;
	struct work_struct wake_work;
	struct delayed_work proximity_idle_work;
	bool screen_on;
	bool asleep;
	bool gestures;
	bool gesture_pending;
	bool suspended;
	bool irq_wake;
	bool proximity_on;
	bool near;
	u16 active_slots;
};

static int ft3680_check_panel_id(struct device *dev)
{
	struct gpio_descs *gpios;
	int id0, id1;

	gpios = gpiod_get_array_optional(dev, "panel-id", GPIOD_IN);
	if (IS_ERR(gpios))
		return dev_err_probe(dev, PTR_ERR(gpios) == -EBUSY ?
				     -EPROBE_DEFER : PTR_ERR(gpios),
				     "failed to get panel ID GPIOs\n");
	if (!gpios)
		return 0;
	if (gpios->ndescs != 2) {
		gpiod_put_array(gpios);
		return dev_err_probe(dev, -EINVAL,
				     "expected two panel ID GPIOs\n");
	}

	id0 = gpiod_get_value_cansleep(gpios->desc[0]);
	id1 = gpiod_get_value_cansleep(gpios->desc[1]);
	/* The display panel reads the same pins */
	gpiod_put_array(gpios);
	if (id0 < 0)
		return id0;
	if (id1 < 0)
		return id1;

	/* Other panels carry a Goodix controller on the same bus */
	return id0 == 1 && id1 == 0 ? 0 : -ENODEV;
}

static u16 ft3680_crc_kermit(const u8 *data, size_t len)
{
	u16 crc = 0xffff;
	unsigned int i;

	while (len--) {
		crc ^= *data++;
		for (i = 0; i < 8; i++)
			crc = (crc >> 1) ^ ((crc & 1) ? 0x8408 : 0);
	}

	return crc;
}

static int ft3680_read(struct ft3680 *ts, u8 reg, void *data, size_t len)
{
	size_t data_offset = FT3680_SPI_HEADER_LEN + FT3680_SPI_DUMMY_LEN;
	size_t transfer_len = data_offset + len + FT3680_SPI_CRC_LEN;
	u8 tx[FT3680_SPI_HEADER_LEN + FT3680_SPI_DUMMY_LEN +
	      FT3680_TOUCH_DATA_LEN + FT3680_SPI_CRC_LEN] = { };
	u8 rx[sizeof(tx)] = { };
	u16 expected_crc, received_crc;
	int error = -EIO;
	int retry;

	if (len > FT3680_TOUCH_DATA_LEN)
		return -EINVAL;

	tx[0] = reg;
	tx[1] = FT3680_SPI_READ;
	tx[2] = len >> 8;
	tx[3] = len;

	for (retry = 0; retry < FT3680_SPI_RETRIES; retry++) {
		struct spi_transfer xfer = {
			.tx_buf = tx,
			.rx_buf = rx,
			.len = transfer_len,
		};

		memset(rx, 0, transfer_len);
		error = spi_sync_transfer(ts->spi, &xfer, 1);
		if (error)
			goto retry;

		if (rx[3] & FT3680_SPI_STATUS_ERROR) {
			error = -EIO;
			goto retry;
		}

		expected_crc = ft3680_crc_kermit(rx + data_offset, len);
		received_crc = get_unaligned_le16(rx + data_offset + len);
		if (expected_crc != received_crc) {
			error = -EBADMSG;
			goto retry;
		}

		memcpy(data, rx + data_offset, len);
		return 0;

retry:
		usleep_range(150, 200);
	}
	if (len <= 2)
		dev_err(&ts->spi->dev,
			"read reg %02x failed: %d, response: %*ph\n",
			reg, error, (int)transfer_len, rx);

	return error;
}

static int ft3680_write(struct ft3680 *ts, const u8 *data, size_t len)
{
	size_t payload_len;
	size_t transfer_len;
	u8 *tx;
	u8 *rx;
	int error = -EIO;
	int retry;

	if (!data || !len)
		return -EINVAL;

	payload_len = len - 1;
	transfer_len = FT3680_SPI_HEADER_LEN;
	if (payload_len)
		transfer_len += FT3680_SPI_DUMMY_LEN + payload_len;

	tx = kzalloc(transfer_len, GFP_KERNEL);
	if (!tx)
		return -ENOMEM;
	rx = kzalloc(transfer_len, GFP_KERNEL);
	if (!rx) {
		kfree(tx);
		return -ENOMEM;
	}

	tx[0] = data[0];
	tx[2] = payload_len >> 8;
	tx[3] = payload_len;
	if (payload_len)
		memcpy(tx + FT3680_SPI_HEADER_LEN + FT3680_SPI_DUMMY_LEN,
		       data + 1, payload_len);

	for (retry = 0; retry < FT3680_SPI_RETRIES; retry++) {
		struct spi_transfer xfer = {
			.tx_buf = tx,
			.rx_buf = rx,
			.len = transfer_len,
		};

		memset(rx, 0, transfer_len);
		error = spi_sync_transfer(ts->spi, &xfer, 1);
		if (!error && !(rx[3] & FT3680_SPI_STATUS_ERROR))
			break;
		error = -EIO;
		udelay(150);
	}

	kfree(rx);
	kfree(tx);
	return error;
}

static u16 ft3680_firmware_ecc(const u8 *data, size_t len)
{
	u16 ecc = 0;
	unsigned int bit;
	size_t i;

	for (i = 0; i < len; i += 2) {
		ecc ^= (data[i] << 8) | data[i + 1];
		for (bit = 0; bit < 16; bit++)
			ecc = (ecc >> 1) ^ ((ecc & 1) ? 0x8408 : 0);
	}

	return ecc;
}

static int ft3680_download_firmware(struct ft3680 *ts,
				    const struct firmware *firmware)
{
	u8 command[7];
	u8 boot_id[2];
	u8 device_ecc_buf[2];
	u8 *packet;
	size_t code_len;
	size_t offset;
	u16 code_words;
	u16 code_words_inv;
	u16 device_ecc;
	u16 host_ecc;
	int error;

	if (firmware->size < FT3680_FW_INFO_OFFSET + 4)
		return -EINVAL;

	code_words = get_unaligned_be16(firmware->data + FT3680_FW_INFO_OFFSET);
	code_words_inv = get_unaligned_be16(firmware->data +
					      FT3680_FW_INFO_OFFSET + 2);
	if ((u16)(code_words + code_words_inv) != 0xffff)
		return dev_err_probe(&ts->spi->dev, -EINVAL,
				     "invalid firmware length header\n");

	code_len = code_words * 4;
	if (!code_len || code_len > firmware->size || code_len & 1)
		return dev_err_probe(&ts->spi->dev, -EINVAL,
				     "invalid firmware code length %zu\n", code_len);

	/* Enter the ROM boot environment exactly as Xiaomi's driver does. */
	gpiod_set_value_cansleep(ts->reset_gpio, 1);
	usleep_range(1000, 1100);
	gpiod_set_value_cansleep(ts->reset_gpio, 0);
	usleep_range(8000, 8100);

	command[0] = FT3680_CMD_START;
	error = ft3680_write(ts, command, 1);
	if (error)
		return error;
	usleep_range(8000, 8100);

	error = ft3680_read(ts, FT3680_CMD_READ_BOOT_ID,
			     boot_id, sizeof(boot_id));
	if (error)
		return error;
	if (boot_id[0] != FT3680_CHIP_ID_H ||
	    boot_id[1] != FT3680_CHIP_ID_L)
		return dev_err_probe(&ts->spi->dev, -ENODEV,
				     "unexpected boot ID %02x:%02x\n",
				     boot_id[0], boot_id[1]);

	packet = kmalloc(FT3680_FW_PACKET_SIZE + 1, GFP_KERNEL);
	if (!packet)
		return -ENOMEM;

	for (offset = 0; offset < code_len; offset += FT3680_FW_PACKET_SIZE) {
		size_t packet_len = min_t(size_t, FT3680_FW_PACKET_SIZE,
					  code_len - offset);

		command[0] = FT3680_CMD_SET_PRAM_ADDR;
		put_unaligned_be24(offset, command + 1);
		error = ft3680_write(ts, command, 4);
		if (error)
			goto out_free_packet;

		packet[0] = FT3680_CMD_WRITE_PRAM;
		memcpy(packet + 1, firmware->data + offset, packet_len);
		error = ft3680_write(ts, packet, packet_len + 1);
		if (error)
			goto out_free_packet;
	}

	command[0] = FT3680_CMD_CALC_ECC;
	memset(command + 1, 0, 3);
	put_unaligned_be24(code_len, command + 4);
	error = ft3680_write(ts, command, sizeof(command));
	if (error)
		goto out_free_packet;
	usleep_range(7000, 7100);

	error = ft3680_read(ts, FT3680_CMD_READ_ECC,
			     device_ecc_buf, sizeof(device_ecc_buf));
	if (error)
		goto out_free_packet;
	device_ecc = get_unaligned_be16(device_ecc_buf);
	host_ecc = ft3680_firmware_ecc(firmware->data, code_len);
	if (device_ecc != host_ecc) {
		dev_err(&ts->spi->dev,
			"firmware ECC mismatch: device %04x host %04x\n",
			device_ecc, host_ecc);
		error = -EBADMSG;
		goto out_free_packet;
	}

	command[0] = FT3680_CMD_START_APP;
	error = ft3680_write(ts, command, 1);
	if (!error) {
		msleep(200);
		dev_info(&ts->spi->dev,
			 "loaded %zu-byte PRAM firmware, ECC %04x\n",
			 code_len, host_ecc);
	}

out_free_packet:
	kfree(packet);
	return error;
}

static void ft3680_power_off(void *data)
{
	struct ft3680 *ts = data;

	gpiod_set_value_cansleep(ts->reset_gpio, 1);
	regulator_disable(ts->avdd);
	regulator_disable(ts->iovdd);
	gpiod_set_value_cansleep(ts->dvdd_gpio, 0);
}

static int ft3680_power_on(struct ft3680 *ts)
{
	int error;

	/* Keep reset asserted while bringing the three Ruby touch rails up. */
	gpiod_set_value_cansleep(ts->reset_gpio, 1);
	gpiod_set_value_cansleep(ts->dvdd_gpio, 1);

	error = regulator_enable(ts->iovdd);
	if (error)
		goto err_dvdd;

	usleep_range(1000, 1100);

	error = regulator_enable(ts->avdd);
	if (error)
		goto err_iovdd;

	/* The vendor driver holds reset for 1 ms and waits 200 ms at boot. */
	usleep_range(1000, 1100);
	gpiod_set_value_cansleep(ts->reset_gpio, 0);
	msleep(200);

	return 0;

err_iovdd:
	regulator_disable(ts->iovdd);
err_dvdd:
	gpiod_set_value_cansleep(ts->dvdd_gpio, 0);
	return error;
}

static int ft3680_write_reg(struct ft3680 *ts, u8 reg, u8 value)
{
	u8 buf[] = { reg, value };
	int error;

	mutex_lock(&ts->lock);
	error = ft3680_write(ts, buf, sizeof(buf));
	mutex_unlock(&ts->lock);

	return error;
}

static int ft3680_read_reg(struct ft3680 *ts, u8 reg, u8 *value)
{
	int error;

	mutex_lock(&ts->lock);
	error = ft3680_read(ts, reg, value, 1);
	mutex_unlock(&ts->lock);

	return error;
}

static void ft3680_release_all(struct ft3680 *ts)
{
	unsigned int i;

	for (i = 0; i < FT3680_MAX_TOUCHES; i++) {
		input_mt_slot(ts->input, i);
		input_mt_report_slot_inactive(ts->input);
	}
	input_report_key(ts->input, BTN_TOUCH, 0);
	input_mt_sync_frame(ts->input);
	input_sync(ts->input);
	ts->active_slots = 0;
}

/* Only a reset wakes the controller up */
static int ft3680_wake(struct ft3680 *ts)
{
	unsigned long timeout;
	u8 id;

	gpiod_set_value_cansleep(ts->reset_gpio, 1);
	usleep_range(1000, 1100);
	gpiod_set_value_cansleep(ts->reset_gpio, 0);

	timeout = jiffies + msecs_to_jiffies(FT3680_WAKE_TIMEOUT_MS);
	do {
		msleep(20);
		if (!ft3680_read_reg(ts, FT3680_REG_CHIP_ID_H, &id) &&
		    id == FT3680_CHIP_ID_H)
			return 0;
	} while (time_before(jiffies, timeout));

	return -ETIMEDOUT;
}

/* The controller sleeps on its own and only wakes up for a double tap */
static int ft3680_enable_gestures(struct ft3680 *ts)
{
	static const u8 masks[] = { 0xd1, 0xd2, 0xd5, 0xd6, 0xd7, 0xd8 };
	int error, i;
	u8 mode;

	for (i = 0; i < ARRAY_SIZE(masks); i++) {
		error = ft3680_write_reg(ts, masks[i], 0xff);
		if (error)
			return error;
	}

	error = ft3680_write_reg(ts, FT3680_REG_GESTURE_TYPES,
				 FT3680_GESTURE_TYPE_DOUBLE_TAP);
	if (error)
		return error;

	error = ft3680_write_reg(ts, FT3680_REG_GESTURE_MODE, 1);
	if (error)
		return error;

	usleep_range(1000, 1100);
	error = ft3680_read_reg(ts, FT3680_REG_GESTURE_MODE, &mode);
	if (error)
		return error;

	return mode == 1 ? 0 : -EIO;
}

static void ft3680_report_gesture(struct ft3680 *ts)
{
	u8 id;

	if (ft3680_read_reg(ts, FT3680_REG_GESTURE_ID, &id))
		return;

	dev_dbg(&ts->spi->dev, "gesture %02x\n", id);
	if (id != FT3680_GESTURE_DOUBLE_TAP)
		return;

	pm_wakeup_event(&ts->spi->dev, FT3680_GESTURE_WAKE_MS);
	input_report_key(ts->input, KEY_WAKEUP, 1);
	input_sync(ts->input);
	input_report_key(ts->input, KEY_WAKEUP, 0);
	input_sync(ts->input);
}

/* The controller runs while the screen is on or somebody asks for proximity */
static int ft3680_update_power(struct ft3680 *ts)
{
	bool awake = ts->screen_on || ts->proximity_on;
	int error = 0;

	lockdep_assert_held(&ts->state_lock);

	if (awake == !ts->asleep)
		return 0;

	if (awake) {
		if (ts->gestures) {
			disable_irq(ts->spi->irq);
			WRITE_ONCE(ts->gestures, false);
		}
		error = ft3680_wake(ts);
		if (error)
			dev_err(&ts->spi->dev, "failed to wake up: %d\n", error);
		ts->asleep = false;
		enable_irq(ts->spi->irq);
	} else {
		disable_irq(ts->spi->irq);
		ts->asleep = true;
		if (device_may_wakeup(&ts->spi->dev)) {
			error = ft3680_enable_gestures(ts);
			if (!error) {
				WRITE_ONCE(ts->gestures, true);
				enable_irq(ts->spi->irq);
				return 0;
			}
			dev_err(&ts->spi->dev,
				"failed to enable gestures: %d\n", error);
		}
		error = ft3680_write_reg(ts, FT3680_REG_POWER_MODE,
					 FT3680_POWER_MODE_SLEEP);
		if (error)
			dev_err(&ts->spi->dev, "failed to sleep: %d\n", error);
	}

	return error;
}

static int ft3680_set_proximity(struct ft3680 *ts, bool on)
{
	int error;

	lockdep_assert_held(&ts->state_lock);

	if (ts->proximity_on == on)
		return 0;

	ts->proximity_on = on;
	WRITE_ONCE(ts->near, false);
	error = ft3680_update_power(ts);
	if (error || ts->asleep)
		return error;

	return ft3680_write_reg(ts, FT3680_REG_PALM_MODE,
				on ? FT3680_PALM_MODE_ON : 0);
}

static void ft3680_wake_work(struct work_struct *work)
{
	struct ft3680 *ts = container_of(work, struct ft3680, wake_work);

	guard(mutex)(&ts->state_lock);
	ft3680_update_power(ts);
}

static void ft3680_proximity_idle_work(struct work_struct *work)
{
	struct ft3680 *ts = container_of(to_delayed_work(work), struct ft3680,
					 proximity_idle_work);

	guard(mutex)(&ts->state_lock);
	ft3680_set_proximity(ts, false);
}

static int ft3680_panel_prepared(struct drm_panel_follower *follower)
{
	struct ft3680 *ts = container_of(follower, struct ft3680, follower);

	mutex_lock(&ts->state_lock);
	WRITE_ONCE(ts->screen_on, true);
	mutex_unlock(&ts->state_lock);

	/* Waking up takes a while, do not hold up the panel */
	schedule_work(&ts->wake_work);

	return 0;
}

static int ft3680_panel_unpreparing(struct drm_panel_follower *follower)
{
	struct ft3680 *ts = container_of(follower, struct ft3680, follower);

	cancel_work_sync(&ts->wake_work);

	guard(mutex)(&ts->state_lock);
	WRITE_ONCE(ts->screen_on, false);
	ft3680_update_power(ts);
	synchronize_irq(ts->spi->irq);
	ft3680_release_all(ts);

	return 0;
}

static const struct drm_panel_follower_funcs ft3680_follower_funcs = {
	.panel_prepared = ft3680_panel_prepared,
	.panel_unpreparing = ft3680_panel_unpreparing,
};

/*
 * The phone has no proximity sensor. The controller can tell a face from a
 * finger instead, which is enough to turn the screen off during a call.
 */
static int ft3680_proximity_read(struct iio_dev *indio_dev,
				 struct iio_chan_spec const *chan,
				 int *val, int *val2, long mask)
{
	struct ft3680 *ts = *(struct ft3680 **)iio_priv(indio_dev);
	int error;

	if (mask != IIO_CHAN_INFO_RAW)
		return -EINVAL;

	mod_delayed_work(system_dfl_wq, &ts->proximity_idle_work,
			 msecs_to_jiffies(FT3680_PROXIMITY_IDLE_MS));

	mutex_lock(&ts->state_lock);
	error = ft3680_set_proximity(ts, true);
	mutex_unlock(&ts->state_lock);
	if (error)
		return error;

	*val = READ_ONCE(ts->near);

	return IIO_VAL_INT;
}

static const struct iio_info ft3680_proximity_info = {
	.read_raw = ft3680_proximity_read,
};

static const struct iio_chan_spec ft3680_proximity_channel = {
	.type = IIO_PROXIMITY,
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
};

static void ft3680_stop(void *data)
{
	struct ft3680 *ts = data;

	cancel_work_sync(&ts->wake_work);
	cancel_delayed_work_sync(&ts->proximity_idle_work);
}

static int ft3680_register_proximity(struct ft3680 *ts)
{
	struct device *dev = &ts->spi->dev;
	struct iio_dev *indio_dev;

	indio_dev = devm_iio_device_alloc(dev, sizeof(ts));
	if (!indio_dev)
		return -ENOMEM;

	*(struct ft3680 **)iio_priv(indio_dev) = ts;
	indio_dev->name = "proximity";
	indio_dev->info = &ft3680_proximity_info;
	indio_dev->modes = INDIO_DIRECT_MODE;
	indio_dev->channels = &ft3680_proximity_channel;
	indio_dev->num_channels = 1;

	return devm_iio_device_register(dev, indio_dev);
}

static irqreturn_t ft3680_irq_thread(int irq, void *data)
{
	struct ft3680 *ts = data;
	u8 buf[FT3680_TOUCH_DATA_LEN];
	u16 active = 0;
	u8 event_type, point_count;
	unsigned int i;
	int error;

	if (READ_ONCE(ts->gestures)) {
		/* The SPI controller may still be suspended */
		if (READ_ONCE(ts->suspended))
			WRITE_ONCE(ts->gesture_pending, true);
		else
			ft3680_report_gesture(ts);
		return IRQ_HANDLED;
	}

	mutex_lock(&ts->lock);
	error = ft3680_read(ts, FT3680_REG_TOUCH_DATA, buf, sizeof(buf));
	mutex_unlock(&ts->lock);
	if (error) {
		dev_err_ratelimited(&ts->spi->dev,
				    "failed to read touch report: %d\n", error);
		return IRQ_HANDLED;
	}

	if (READ_ONCE(ts->proximity_on)) {
		u8 state;

		if (!ft3680_read_reg(ts, FT3680_REG_PALM_STATE, &state) &&
		    state <= 1)
			WRITE_ONCE(ts->near, state);
	}

	/* Do not let an ear press buttons on a dark screen */
	if (!READ_ONCE(ts->screen_on))
		return IRQ_HANDLED;

	event_type = buf[1] >> 4;
	point_count = buf[1] & 0x0f;
	if (event_type != 0 && event_type != 2)
		return IRQ_HANDLED;
	if (point_count > FT3680_MAX_TOUCHES)
		return IRQ_HANDLED;

	for (i = 0; i < FT3680_MAX_TOUCHES; i++) {
		unsigned int offset = 2 + i * FT3680_POINT_LEN;
		u8 id = buf[offset + 2] >> 4;
		u8 event;
		u16 x, y;

		if (id >= FT3680_MAX_TOUCHES)
			break;

		event = buf[offset] >> 6;
		input_mt_slot(ts->input, id);

		if (event == FT3680_EVENT_UP) {
			input_mt_report_slot_state(ts->input, MT_TOOL_FINGER, false);
			continue;
		}
		if (event != FT3680_EVENT_DOWN && event != FT3680_EVENT_CONTACT)
			continue;

		/* Ruby enables the FT3680 10x super-resolution report format. */
		x = ((buf[offset] & 0x0f) << 11) |
		    (buf[offset + 1] << 3) |
		    (((buf[offset + 4] & 0xc0) >> 6) << 1) |
		    ((buf[offset] & 0x20) >> 5);
		y = ((buf[offset + 2] & 0x0f) << 11) |
		    (buf[offset + 3] << 3) |
		    (((buf[offset + 4] & 0x30) >> 4) << 1) |
		    ((buf[offset + 2] & 0x10) >> 4);
		x /= 10;
		y /= 10;

		input_mt_report_slot_state(ts->input, MT_TOOL_FINGER, true);
		touchscreen_report_pos(ts->input, &ts->prop, x, y, true);
		input_report_abs(ts->input, ABS_MT_TOUCH_MAJOR,
				 buf[offset + 5] & 0x7f);
		active |= BIT(id);
	}

	/* Release contacts omitted from the current controller frame. */
	for (i = 0; i < FT3680_MAX_TOUCHES; i++) {
		if ((ts->active_slots & BIT(i)) && !(active & BIT(i))) {
			input_mt_slot(ts->input, i);
			input_mt_report_slot_state(ts->input, MT_TOOL_FINGER, false);
		}
	}

	ts->active_slots = active;
	input_report_key(ts->input, BTN_TOUCH, active != 0);
	input_mt_sync_frame(ts->input);
	input_sync(ts->input);

	return IRQ_HANDLED;
}

static int ft3680_suspend(struct device *dev)
{
	struct ft3680 *ts = dev_get_drvdata(dev);

	WRITE_ONCE(ts->suspended, true);
	synchronize_irq(ts->spi->irq);
	if (READ_ONCE(ts->gestures))
		ts->irq_wake = !enable_irq_wake(ts->spi->irq);

	return 0;
}

static int ft3680_resume(struct device *dev)
{
	struct ft3680 *ts = dev_get_drvdata(dev);

	if (ts->irq_wake)
		disable_irq_wake(ts->spi->irq);
	ts->irq_wake = false;

	WRITE_ONCE(ts->suspended, false);
	synchronize_irq(ts->spi->irq);
	if (ts->gesture_pending)
		ft3680_report_gesture(ts);
	ts->gesture_pending = false;

	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(ft3680_pm_ops, ft3680_suspend, ft3680_resume);

static int ft3680_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	const struct firmware *firmware;
	struct ft3680 *ts;
	u8 id_h, id_l;
	int error;

	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;

	ts->spi = spi;
	ts->screen_on = true;
	mutex_init(&ts->lock);
	mutex_init(&ts->state_lock);
	INIT_WORK(&ts->wake_work, ft3680_wake_work);
	INIT_DELAYED_WORK(&ts->proximity_idle_work, ft3680_proximity_idle_work);
	spi_set_drvdata(spi, ts);

	error = ft3680_check_panel_id(dev);
	if (error)
		return error;

	spi->mode = SPI_MODE_0;
	spi->bits_per_word = 8;
	error = spi_setup(spi);
	if (error)
		return error;

	ts->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ts->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ts->reset_gpio),
				     "failed to get reset GPIO\n");

	ts->dvdd_gpio = devm_gpiod_get(dev, "dvdd", GPIOD_OUT_LOW);
	if (IS_ERR(ts->dvdd_gpio))
		return dev_err_probe(dev, PTR_ERR(ts->dvdd_gpio),
				     "failed to get DVDD enable GPIO\n");

	ts->iovdd = devm_regulator_get(dev, "iovdd");
	if (IS_ERR(ts->iovdd))
		return dev_err_probe(dev, PTR_ERR(ts->iovdd),
				     "failed to get IOVDD regulator\n");

	ts->avdd = devm_regulator_get(dev, "avdd");
	if (IS_ERR(ts->avdd))
		return dev_err_probe(dev, PTR_ERR(ts->avdd),
				     "failed to get AVDD regulator\n");

	error = ft3680_power_on(ts);
	if (error)
		return dev_err_probe(dev, error, "failed to power controller\n");

	error = devm_add_action_or_reset(dev, ft3680_power_off, ts);
	if (error)
		return error;

	error = ft3680_read(ts, FT3680_REG_CHIP_ID_H, &id_h, sizeof(id_h));
	if (!error)
		error = ft3680_read(ts, FT3680_REG_CHIP_ID_L, &id_l, sizeof(id_l));
	if (error || id_h != FT3680_CHIP_ID_H || id_l != FT3680_CHIP_ID_L) {
		error = request_firmware(&firmware, FT3680_FW_NAME, dev);
		if (error)
			return dev_err_probe(dev, error,
					     "failed to request %s\n",
					     FT3680_FW_NAME);

		error = ft3680_download_firmware(ts, firmware);
		release_firmware(firmware);
		if (error)
			return dev_err_probe(dev, error,
					     "failed to start controller firmware\n");

		error = ft3680_read(ts, FT3680_REG_CHIP_ID_H,
				     &id_h, sizeof(id_h));
		if (!error)
			error = ft3680_read(ts, FT3680_REG_CHIP_ID_L,
					     &id_l, sizeof(id_l));
		if (error)
			return dev_err_probe(dev, error,
					     "failed to read running chip ID\n");
	}
	if (id_h != FT3680_CHIP_ID_H || id_l != FT3680_CHIP_ID_L)
		return dev_err_probe(dev, -ENODEV,
				     "unexpected chip ID %02x:%02x\n", id_h, id_l);

	ts->input = devm_input_allocate_device(dev);
	if (!ts->input)
		return -ENOMEM;

	ts->input->name = "FocalTech FT3680 Touchscreen";
	ts->input->id.bustype = BUS_SPI;
	input_set_drvdata(ts->input, ts);
	input_set_capability(ts->input, EV_KEY, BTN_TOUCH);
	input_set_capability(ts->input, EV_KEY, KEY_WAKEUP);
	input_set_abs_params(ts->input, ABS_MT_POSITION_X, 0, 1079, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_POSITION_Y, 0, 2399, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_TOUCH_MAJOR, 0, 0x7f, 0, 0);
	touchscreen_parse_properties(ts->input, true, &ts->prop);

	error = input_mt_init_slots(ts->input, FT3680_MAX_TOUCHES,
				    INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (error)
		return error;

	error = input_register_device(ts->input);
	if (error)
		return error;

	error = devm_request_threaded_irq(dev, spi->irq, NULL, ft3680_irq_thread,
					  IRQF_ONESHOT | IRQF_TRIGGER_FALLING,
					  dev_name(dev), ts);
	if (error)
		return dev_err_probe(dev, error, "failed to request IRQ\n");

	error = devm_add_action_or_reset(dev, ft3680_stop, ts);
	if (error)
		return error;

	/* A double tap turns the screen on if user space asks for it */
	device_set_wakeup_capable(dev, true);

	error = ft3680_register_proximity(ts);
	if (error)
		return dev_err_probe(dev, error, "failed to register proximity\n");

	if (drm_is_panel_follower(dev)) {
		ts->follower.funcs = &ft3680_follower_funcs;
		error = devm_drm_panel_add_follower(dev, &ts->follower);
		if (error)
			return dev_err_probe(dev, error,
					     "failed to follow the panel\n");
	}

	dev_info(dev, "FT3680 touchscreen, chip ID %02x:%02x\n", id_h, id_l);
	return 0;
}

static const struct of_device_id ft3680_of_match[] = {
	{ .compatible = "focaltech,ft3680" },
	{ .compatible = "focaltech,3680-spi" },
	{ }
};
MODULE_DEVICE_TABLE(of, ft3680_of_match);

static const struct spi_device_id ft3680_spi_ids[] = {
	{ "ft3680" },
	{ "3680-spi" },
	{ }
};
MODULE_DEVICE_TABLE(spi, ft3680_spi_ids);

static struct spi_driver ft3680_driver = {
	.driver = {
		.name = "focaltech-ft3680",
		.of_match_table = ft3680_of_match,
		.pm = pm_sleep_ptr(&ft3680_pm_ops),
	},
	.probe = ft3680_probe,
	.id_table = ft3680_spi_ids,
};
module_spi_driver(ft3680_driver);

MODULE_AUTHOR("Open-source MT6877 bring-up contributors");
MODULE_DESCRIPTION("FocalTech FT3680 SPI touchscreen driver");
MODULE_LICENSE("GPL");
