// SPDX-License-Identifier: GPL-2.0-only
/*
 * STMicroelectronics ST21NFCD and ST54H NFC controllers
 *
 * They speak plain NCI 2.0 over I2C, without the link layer that the older
 * ST21NFCB needs.
 */

#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <net/nfc/nci.h>
#include <net/nfc/nci_core.h>

#define ST21NFCD_IDLE		0x7e
/* Messages of the firmware for its developers */
#define ST21NFCD_LOG_NTF	nci_opcode_pack(NCI_GID_PROPRIETARY, 0x02)
#define ST21NFCD_PROTOCOLS	(NFC_PROTO_JEWEL_MASK | NFC_PROTO_MIFARE_MASK | \
				 NFC_PROTO_FELICA_MASK | NFC_PROTO_ISO14443_MASK | \
				 NFC_PROTO_ISO14443_B_MASK | NFC_PROTO_ISO15693_MASK | \
				 NFC_PROTO_NFC_DEP_MASK)

struct st21nfcd {
	struct i2c_client *client;
	struct gpio_desc *reset;
	struct clk *clk;
	struct nci_dev *ndev;
	struct completion started;
	bool ready;
};

static int st21nfcd_recv(struct i2c_client *client, void *buf, int len)
{
	int ret = i2c_master_recv(client, buf, len);

	if (ret < 0)
		return ret;

	return ret == len ? 0 : -EIO;
}

/* The chip sends idle bytes while it has nothing to say */
static struct sk_buff *st21nfcd_read(struct st21nfcd *st)
{
	u8 hdr[NCI_CTRL_HDR_SIZE];
	struct sk_buff *skb;
	int ret;

	ret = st21nfcd_recv(st->client, hdr, sizeof(hdr));
	if (ret)
		return ERR_PTR(ret);

	if (hdr[0] == ST21NFCD_IDLE) {
		if (hdr[1] == ST21NFCD_IDLE)
			return ERR_PTR(-ENODATA);

		hdr[0] = hdr[1];
		hdr[1] = hdr[2];
		ret = st21nfcd_recv(st->client, &hdr[2], 1);
		if (ret)
			return ERR_PTR(ret);
	}

	skb = alloc_skb(sizeof(hdr) + hdr[2], GFP_KERNEL);
	if (!skb)
		return ERR_PTR(-ENOMEM);

	skb_put_data(skb, hdr, sizeof(hdr));
	if (!hdr[2])
		return skb;

	ret = st21nfcd_recv(st->client, skb_put(skb, hdr[2]), hdr[2]);
	if (ret) {
		kfree_skb(skb);
		return ERR_PTR(ret);
	}

	return skb;
}

static irqreturn_t st21nfcd_irq(int irq, void *data)
{
	struct st21nfcd *st = data;
	struct sk_buff *skb = st21nfcd_read(st);

	if (IS_ERR(skb)) {
		dev_dbg(&st->client->dev, "read failed: %pe\n", skb);
		usleep_range(1000, 2000);
		return IRQ_HANDLED;
	}

	if (nci_opcode(skb->data) == ST21NFCD_LOG_NTF) {
		kfree_skb(skb);
		return IRQ_HANDLED;
	}

	if (READ_ONCE(st->ready)) {
		nci_recv_frame(st->ndev, skb);
		return IRQ_HANDLED;
	}

	/* The chip reports its own start, nobody asked for that */
	if (nci_opcode(skb->data) == NCI_OP_CORE_RESET_NTF)
		complete(&st->started);
	kfree_skb(skb);

	return IRQ_HANDLED;
}

static int st21nfcd_start(struct st21nfcd *st)
{
	int i, ret;

	/* The chip answers without it, but cannot make the field */
	ret = clk_prepare_enable(st->clk);
	if (ret)
		return ret;

	WRITE_ONCE(st->ready, false);
	reinit_completion(&st->started);

	/* One pulse is not enough to leave every state */
	for (i = 0; i < 2; i++) {
		gpiod_set_value_cansleep(st->reset, 1);
		msleep(20);
		gpiod_set_value_cansleep(st->reset, 0);
		usleep_range(10000, 11000);
	}

	enable_irq(st->client->irq);
	if (!wait_for_completion_timeout(&st->started, msecs_to_jiffies(500))) {
		disable_irq(st->client->irq);
		gpiod_set_value_cansleep(st->reset, 1);
		clk_disable_unprepare(st->clk);
		return -ENODEV;
	}

	/* A second message follows the first one */
	msleep(30);

	return 0;
}

static void st21nfcd_stop(struct st21nfcd *st)
{
	disable_irq(st->client->irq);
	gpiod_set_value_cansleep(st->reset, 1);
	clk_disable_unprepare(st->clk);
}

static int st21nfcd_open(struct nci_dev *ndev)
{
	struct st21nfcd *st = nci_get_drvdata(ndev);
	int ret;

	ret = st21nfcd_start(st);
	if (!ret)
		WRITE_ONCE(st->ready, true);

	return ret;
}

static int st21nfcd_close(struct nci_dev *ndev)
{
	st21nfcd_stop(nci_get_drvdata(ndev));

	return 0;
}

static int st21nfcd_send(struct nci_dev *ndev, struct sk_buff *skb)
{
	struct st21nfcd *st = nci_get_drvdata(ndev);
	int ret, tries = 3;

	/* The chip does not answer while it wakes up */
	while ((ret = i2c_master_send(st->client, skb->data, skb->len)) < 0 && --tries)
		usleep_range(5000, 6000);

	if (ret >= 0 && ret != skb->len)
		ret = -EIO;

	if (ret < 0) {
		dev_err(&st->client->dev, "cannot send: %d\n", ret);
		kfree_skb(skb);
		return ret;
	}

	consume_skb(skb);

	return 0;
}

static const struct nci_ops st21nfcd_ops = {
	.open = st21nfcd_open,
	.close = st21nfcd_close,
	.send = st21nfcd_send,
};

static int st21nfcd_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct st21nfcd *st;
	int ret;

	st = devm_kzalloc(dev, sizeof(*st), GFP_KERNEL);
	if (!st)
		return -ENOMEM;

	st->client = client;
	init_completion(&st->started);
	i2c_set_clientdata(client, st);

	st->reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(st->reset))
		return dev_err_probe(dev, PTR_ERR(st->reset), "no reset line\n");

	st->clk = devm_clk_get_optional(dev, NULL);
	if (IS_ERR(st->clk))
		return dev_err_probe(dev, PTR_ERR(st->clk), "no clock\n");

	ret = devm_request_threaded_irq(dev, client->irq, NULL, st21nfcd_irq,
					IRQF_ONESHOT | IRQF_NO_AUTOEN, "st21nfcd", st);
	if (ret)
		return dev_err_probe(dev, ret, "no interrupt\n");

	/* Some phones are sold with an empty place instead of the chip */
	ret = st21nfcd_start(st);
	if (ret)
		return dev_err_probe(dev, ret, "no answer\n");
	st21nfcd_stop(st);

	st->ndev = nci_allocate_device(&st21nfcd_ops, ST21NFCD_PROTOCOLS, 0, 0);
	if (!st->ndev)
		return -ENOMEM;

	nci_set_parent_dev(st->ndev, dev);
	nci_set_drvdata(st->ndev, st);

	ret = nci_register_device(st->ndev);
	if (ret)
		nci_free_device(st->ndev);

	return ret;
}

static void st21nfcd_remove(struct i2c_client *client)
{
	struct st21nfcd *st = i2c_get_clientdata(client);

	nci_unregister_device(st->ndev);
	nci_free_device(st->ndev);
}

static const struct of_device_id st21nfcd_of_match[] = {
	{ .compatible = "st,st21nfcd-i2c" },
	{ }
};
MODULE_DEVICE_TABLE(of, st21nfcd_of_match);

static struct i2c_driver st21nfcd_driver = {
	.driver = {
		.name = "st21nfcd",
		.of_match_table = st21nfcd_of_match,
	},
	.probe = st21nfcd_probe,
	.remove = st21nfcd_remove,
};
module_i2c_driver(st21nfcd_driver);

MODULE_DESCRIPTION("STMicroelectronics ST21NFCD NFC driver");
MODULE_LICENSE("GPL");
