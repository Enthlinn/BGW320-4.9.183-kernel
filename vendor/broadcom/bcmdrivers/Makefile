# Minimal bcmdrivers integration for the k419 hybrid build.
#
# Only the drivers that are actually staged under this directory are
# descended into.  The vendor tree uses Makefile.autogen + LN_RULE
# symlinks (opensource/net/enet/bcm9<chip> -> implN); this file keeps the
# same obj-$(CONFIG_...) conventions but selects implementations
# explicitly, so no symlinks are needed.

obj-$(CONFIG_BCM_BCA_PINCTRL)	+= opensource/misc/bca_pinctrl/impl$(CONFIG_BCM_BCA_PINCTRL_IMPL)/
obj-$(CONFIG_BCM_BCA_GPIO)	+= opensource/misc/bca_gpio/impl$(CONFIG_BCM_BCA_GPIO_IMPL)/
obj-$(CONFIG_BCM_BCA_EXTINTR)	+= opensource/misc/bca_extintr/impl$(CONFIG_BCM_BCA_EXTINTR_IMPL)/
