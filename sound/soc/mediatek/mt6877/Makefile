# SPDX-License-Identifier: GPL-2.0

# platform driver
snd-soc-mt6877-afe-objs := \
	mt6877-afe-pcm.o \
	mt6877-afe-clk.o \
	mt6877-afe-gpio.o \
	mt6877-dai-adda.o \
	mt6877-afe-control.o \
	mt6877-dai-i2s.o \
	mt6877-dai-hw-gain.o \
	mt6877-dai-src.o \
	mt6877-dai-pcm.o \
	mt6877-dai-hostless.o \
	mt6877-misc-control.o \
	mt6877-reg-autogen.o

obj-$(CONFIG_SND_SOC_MT6877) += snd-soc-mt6877-afe.o

# machine driver
obj-$(CONFIG_SND_SOC_MT6877_MT6359) += mt6877-mt6359.o
