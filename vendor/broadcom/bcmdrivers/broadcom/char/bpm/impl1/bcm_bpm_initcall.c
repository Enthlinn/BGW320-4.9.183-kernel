/*
 * k419-hybrid: the vendor prebuilt bcm_bpm.o is a module-format object
 * (init_module alias, no .initcall section), so when linked built-in via
 * CONFIG_BCM_BPM=y nothing invokes its init.  Call it explicitly at
 * late_initcall so BPM binds its gbpm hooks before rdpa_mw is loaded.
 */
#include <linux/init.h>
#include <linux/kernel.h>

extern int init_module(void);

static int __init bcm_bpm_builtin_init(void)
{
	return init_module();
}
late_initcall(bcm_bpm_builtin_init);
