/*
 * k419-hybrid: minimal 146class (10GAE SerDes) driver descriptor for 6858.
 *
 * The generic vendor prebuilt/phy_drv.o lookup table references
 * phy_drv_serdes_146class unconditionally. BCM96858 does not define the
 * EXT_PHY/SerDes registers that phy_drv_146class_serdes.c needs
 * (ETH_PHYS_TOP_BASE, ETH_SERDES_MISC_SERDES_CNTRL, ...), and the 6858
 * platform uses lport SerDes (phy_drv_lport_serdes.o) instead.
 *
 * This descriptor keeps the symbol for the lookup table but leaves every
 * operation NULL: if a DTS ever selects PHY_TYPE_146CLASS_SERDES on 6858,
 * phy_drv init will cleanly fail instead of touching wrong registers.
 */
#include "phy_drv.h"

phy_drv_t phy_drv_serdes_146class =
{
    .phy_type = PHY_TYPE_146CLASS_SERDES,
    .name = "10GAE",
};
