/*
   Copyright (c) 2015 Broadcom Corporation
   All Rights Reserved

   <:label-BRCM:2015:DUAL/GPL:standard

   Unless you and Broadcom execute a separate written software license
   agreement governing use of this software, this software is licensed
   to you under the terms of the GNU General Public License version 2
   (the "GPL"), available at http://www.broadcom.com/licenses/GPLv2.php,
   with the following added to such license:

   As a special exception, the copyright holders of this software give
   you permission to link this software with independent modules, and
   to copy and distribute the resulting executable under terms of your
   choice, provided that you also meet, for each linked independent
   module, the terms and conditions of the license of that module.
   An independent module is a module which is not derived from this
   software.  The special exception does not apply to any modifications
   of the software.

   Not withstanding the above, under no circumstances may you combine
   this software in any way with any other Broadcom software provided
   under a license other than the GPL, without Broadcom's express prior
   written consent.

   :>
   */
/*
 * lport_mdio.c
 *
 *  Created on: 24 Sep 2015
 *      Author: yonatani
 */

#include "bcm6858_drivers_lport_ag.h"
#include "lport_defs.h"
#include "bcm6858_lport_mdio_ag.h"
#include "lport_mdio.h"
#include "lport_compat.h"
#include <linux/moduleparam.h>
#include <linux/atomic.h>
#include <linux/ratelimit.h>

typedef enum
{
    MDIO_CL45 = 0,
    MDIO_CL22,
} E_MDIO_CL_TYPE;

typedef enum
{
    MDIO_CL45_ADDRESS =0,
    MDIO_WRITE,
    MDIO_CL45_RDINC,
    MDIO_CL22_RD = MDIO_CL45_RDINC,
    MDIO_CL45_RD,
} E_MDIO_OPCODE;

#define LPORT_ACCESS_MDIO_TRANSACTION_RETRY 1000
#define LPORT_ACCESS_MDIO_TRANSACTION_TIMEOUT_MS 1000

#if LPORT_MDIO_TRANS_LOCKED
#include <linux/mutex.h>
#define MDIO_CHECK_CNTX_LOCK do{ \
    if(in_interrupt()) BUG(); \
    mutex_lock(&mdio_mtx); \
}while(0);

#define MDIO_CNTX_UNLOCK mutex_unlock(&mdio_mtx)
DEFINE_MUTEX(mdio_mtx);
#else
#define MDIO_CHECK_CNTX_LOCK
#define MDIO_CNTX_UNLOCK
#endif

#if LPORT_MDIO_TRANS_INT
DECLARE_COMPLETION(mdio_done);
static uint32_t mdio_timeout;
#endif

/*
 * ===== BGW320: LPORT MDIO transaction timeout + self-heal (bgw-mdio) =====
 *
 * Port of the 4.1.45 hardening (work/mdio-harden/0001-lport-mdio-timeout.patch)
 * to the 4.19 LPORT driver.  The original code waits for LPORT_MDIO_DONE with
 * a 1 s interruptible timeout and never re-arms the block or clears the
 * sticky W1C CMD.fail bit.  A lost completion credit or a sticky fail leaves
 * every following MDIO transaction failing with "fail=1 busy=0".
 *
 *   bgw_mdio_timeout_ms : 0 = original code path, untouched
 *                         >0 = bounded wait, reinit before arming, fail W1C
 *                              clear, counters and (optional) one retry
 *   bgw_mdio_recover    : 1 = on completion timeout re-arm the block and
 *                             retry the same transaction once
 *   bgw_mdio_busy_reset : consecutive busy/fail observations (default 32)
 *                         before an unconditional block re-arm; 0 = off
 */
int bgw_mdio_timeout_ms = 20;
EXPORT_SYMBOL(bgw_mdio_timeout_ms);
int bgw_mdio_recover = 1;
EXPORT_SYMBOL(bgw_mdio_recover);
int bgw_mdio_busy_reset = 32;
EXPORT_SYMBOL(bgw_mdio_busy_reset);
#ifndef _CFE_
core_param(bgw_mdio_timeout_ms, bgw_mdio_timeout_ms, int, 0644);
core_param(bgw_mdio_recover, bgw_mdio_recover, int, 0644);
core_param(bgw_mdio_busy_reset, bgw_mdio_busy_reset, int, 0644);
#endif

#if LPORT_MDIO_TRANS_INT
/* ---- BGW320 mdio timeout/self-heal state (interrupt build only) ---- */
static atomic64_t bgw_mdio_tx = ATOMIC64_INIT(0);
static atomic64_t bgw_mdio_err = ATOMIC64_INIT(0);
static atomic64_t bgw_mdio_cnt_timeout = ATOMIC64_INIT(0);
static atomic64_t bgw_mdio_cnt_timeout2 = ATOMIC64_INIT(0);
static atomic64_t bgw_mdio_cnt_bus_reset = ATOMIC64_INIT(0);
static atomic64_t bgw_mdio_cnt_failclear = ATOMIC64_INIT(0);
static int bgw_mdio_busy_cur;          /* consecutive busy/fail observations */
static int bgw_mdio_busy_max;          /* high-water mark of the above */
static unsigned long bgw_mdio_tx_mark; /* tx count at the last summary line */
static unsigned long bgw_mdio_sum_next;
static int bgw_mdio_sum_dirty;
/* at most 10 timeout/re-arm lines and one summary line per 10 s */
static DEFINE_RATELIMIT_STATE(bgw_mdio_rl, 10 * HZ, 10);

/* Print the aggregate line at most once per 10 s (or per 1000 transactions),
 * and only if something went wrong since the previous line. */
static void bgw_mdio_summary(void)
{
    unsigned long long tx;

    if (!bgw_mdio_sum_dirty)
        return;

    tx = (unsigned long long)atomic64_read(&bgw_mdio_tx);
    if (time_before(jiffies, bgw_mdio_sum_next) &&
        (tx - bgw_mdio_tx_mark) < 1000)
        return;

    pr_err("bgw-mdio: tx=%llu err=%llu to=%llu to2=%llu busrst=%llu failclr=%llu busy_max=%d\n",
           tx,
           (unsigned long long)atomic64_read(&bgw_mdio_err),
           (unsigned long long)atomic64_read(&bgw_mdio_cnt_timeout),
           (unsigned long long)atomic64_read(&bgw_mdio_cnt_timeout2),
           (unsigned long long)atomic64_read(&bgw_mdio_cnt_bus_reset),
           (unsigned long long)atomic64_read(&bgw_mdio_cnt_failclear),
           bgw_mdio_busy_max);

    bgw_mdio_sum_dirty = 0;
    bgw_mdio_tx_mark = (unsigned long)tx;
    bgw_mdio_sum_next = jiffies + msecs_to_jiffies(10000);
}

/*
 * Clear the sticky W1C CMD.fail bit.  Writing 0 does not clear it, only
 * writing 1 does.  Without this a single failed transaction (e.g. a clause-22
 * read against a clause-45-only PHY such as the BCM54991L) leaves fail=1 and
 * poisons every following transaction.
 */
static void lport_mdio_fail_clear(void)
{
    static int dbg_left = 8;
    lport_mdio_control c;

    if (ag_drv_lport_mdio_control_get(&c))
        return;
    if (!c.fail)
        return;

    c.start_busy = 0;
    c.op_code = 0;
    c.fail = 1;                 /* W1C */
    ag_drv_lport_mdio_control_set(&c);
    ag_drv_lport_mdio_control_get(&c);
    atomic64_inc(&bgw_mdio_cnt_failclear);
    bgw_mdio_sum_dirty = 1;

    if (dbg_left-- > 0)
        pr_err("MDIO-FAILCLEAR: wrote fail=1 -> readback fail=%d busy=%d data=0x%04x\n",
               c.fail, c.start_busy, c.data_addr);
}

/*
 * Bring the LPORT MDIO block back to a known state: mask DONE, drop pending
 * DONE/READ_ERROR status, force CMD.busy=0 + clear sticky W1C fail, re-program
 * the MDIO clock (free_run=1, divider=12) and drop any completion credit.
 */
static void bgw_mdio_bus_rearm(const char *why)
{
    lport_mdio_control c;
    uint8_t free_run = 0, suppress = 0, divider = 0, clause = 0;
    int have_cmd = !ag_drv_lport_mdio_control_get(&c);

    /* 1) mask DONE first: a late DONE must not leave completion credit */
    lport_mdio_intr_enable(LPORT_MDIO_DONE, 0);
    lport_mdio_intr_clear(LPORT_MDIO_DONE);
    lport_mdio_intr_clear(LPORT_MDIO_READ_ERROR);

    /* 2) CMD: no transaction running, clear the sticky fail bit (W1C) */
    if (have_cmd)
    {
        c.start_busy = 0;
        c.fail = 1;
        c.op_code = 0;
        ag_drv_lport_mdio_control_set(&c);
    }

    /* 3) re-program the MDIO clock block, same values as lport_mdio_bus_init() */
    if (!ag_drv_lport_mdio_cfg_get(&free_run, &suppress, &divider, &clause))
        ag_drv_lport_mdio_cfg_set(1, suppress, 12, clause);

    /* 4) no stale completion credit */
    reinit_completion(&mdio_done);

    atomic64_inc(&bgw_mdio_cnt_bus_reset);
    bgw_mdio_sum_dirty = 1;
    if (__ratelimit(&bgw_mdio_rl))
        pr_err("bgw-mdio: bus re-arm (%s) cnt=%llu busy_run=%d\n",
               why,
               (unsigned long long)atomic64_read(&bgw_mdio_cnt_bus_reset),
               bgw_mdio_busy_cur);
}

/* bad != 0: one more busy/fail observation; bad == 0: the bus works again. */
static void bgw_mdio_health(int bad)
{
    if (!bad)
    {
        bgw_mdio_busy_cur = 0;
        bgw_mdio_summary();
        return;
    }

    if (bgw_mdio_busy_cur < 0x7fffffff)
        bgw_mdio_busy_cur++;
    if (bgw_mdio_busy_cur > bgw_mdio_busy_max)
        bgw_mdio_busy_max = bgw_mdio_busy_cur;

    if (bgw_mdio_busy_reset > 0 && bgw_mdio_busy_cur >= bgw_mdio_busy_reset)
    {
        bgw_mdio_busy_cur = 0;
        bgw_mdio_bus_rearm("busy-storm");
    }
    bgw_mdio_summary();
}

static void mdio_trans_done_isr(const lport_intr_info_s *info, void *priv)
{
    struct completion *mdio_done_isr = (struct completion *)priv;
    lport_mdio_intr_enable(LPORT_MDIO_DONE,0);
    lport_mdio_intr_clear(LPORT_MDIO_DONE);
    complete(mdio_done_isr);
}

static uint32_t mdio_set_and_wait_polling(lport_mdio_control *control)
{
    int rc = LPORT_ERR_OK;
    uint32_t retries = LPORT_ACCESS_MDIO_TRANSACTION_RETRY;

    /* Poll for transaction end & not error */
    do
    {
        UDELAY(10);
        rc = ag_drv_lport_mdio_control_get(control);
    } while ((!rc) && retries-- && control->start_busy && (!control->fail));

    if (!retries)
    {
        pr_err( "%s(%d):LPORT MDIO write transaction passed too many retries rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control->fail, control->start_busy);
        return LPORT_ERR_IO;
    }
    else if (control->fail || control->start_busy || rc)
    {
        pr_err( "%s(%d):LPORT MDIO write transaction failed or busy rc=%d,fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control->fail, control->start_busy);
        return LPORT_ERR_IO;
    }

    return rc;
}

static uint32_t mdio_set_and_wait(lport_mdio_control *control)
{
    int rc = LPORT_ERR_OK;
    int rv = 0;

    reinit_completion(&mdio_done);

    /* First Arm the mdio interrupt */
    lport_mdio_intr_clear(LPORT_MDIO_DONE);
    lport_mdio_intr_enable(LPORT_MDIO_DONE, 1);

    ag_drv_lport_mdio_control_set(control);

    rv = wait_for_completion_interruptible_timeout(&mdio_done, mdio_timeout);
    if (rv == -ERESTARTSYS)
    {
        /* Try to wait again as polling on this time, Wake up by unexpected interrupt signal from kernel. */
        pr_err("%s(%d):LPORT MDIO Received -ERESTARTSYS, Try to wait again as polling on this time, rc=%d\n",
            __FUNCTION__, __LINE__, rc);

        rc = mdio_set_and_wait_polling(control);
        if (rc || control->fail || control->start_busy)
        {
            pr_err("%s(%d):LPORT MDIO interface is not ready rc=%d, fail=%d, busy=%d\n",
                __FUNCTION__, __LINE__, rc, control->fail, control->start_busy);
            rc =  LPORT_ERR_IO;
        }
        goto done;
    }
    else if (rv == 0)
    {
        rc =  LPORT_ERR_IO;
        goto done;
    }

    rc = ag_drv_lport_mdio_control_get(control);
    if (rc || control->fail || control->start_busy)
    {
        pr_err("%s(%d):LPORT MDIO interface is not ready rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control->fail, control->start_busy);
        rc =  LPORT_ERR_IO;
    }

done:
    return rc;
}

#define BGW_MDIO_HEALTH(bad) do { if (bgw_mdio_timeout_ms > 0) bgw_mdio_health(bad); } while (0)

/* Hardened replacement for the wait above; only reached when
 * bgw_mdio_timeout_ms > 0.  Same protocol (arm DONE, write CMD, wait, read
 * back) but with a deterministic completion state and a bounded wait. */
static uint32_t bgw_mdio_set_and_wait(lport_mdio_control *control)
{
    int rc = LPORT_ERR_OK;
    int attempt;
    int max_attempts = (bgw_mdio_recover > 0) ? 2 : 1;
    unsigned long timeout = msecs_to_jiffies(bgw_mdio_timeout_ms);
    long w;

    atomic64_inc(&bgw_mdio_tx);

    /* clear a sticky W1C fail before arming the next transaction */
    lport_mdio_fail_clear();

    for (attempt = 0; attempt < max_attempts; attempt++)
    {
        /* Deterministic completion state: drop any stale credit before arming. */
        lport_mdio_intr_clear(LPORT_MDIO_DONE);
        reinit_completion(&mdio_done);
        lport_mdio_intr_enable(LPORT_MDIO_DONE, 1);
        ag_drv_lport_mdio_control_set(control);

        w = wait_for_completion_timeout(&mdio_done, timeout);
        if (w > 0)
            break;                      /* our DONE arrived */

        /* No DONE inside the budget: mask the interrupt immediately so a late
         * DONE cannot deposit credit for the next transaction. */
        lport_mdio_intr_enable(LPORT_MDIO_DONE, 0);
        atomic64_inc(&bgw_mdio_cnt_timeout);
        bgw_mdio_sum_dirty = 1;
        if (__ratelimit(&bgw_mdio_rl))
            pr_err("bgw-mdio: timeout phy=%d reg=%#x cnt=%llu\n",
                   control->phy_prt_addr, control->reg_dev_addr,
                   (unsigned long long)atomic64_read(&bgw_mdio_cnt_timeout));

        if (attempt + 1 >= max_attempts)
        {
            if (max_attempts > 1)
                atomic64_inc(&bgw_mdio_cnt_timeout2);
            atomic64_inc(&bgw_mdio_err);
            bgw_mdio_health(1);
            bgw_mdio_summary();
            return (uint32_t)-ETIMEDOUT;
        }

        /* One self-heal attempt: un-stick the block, then re-issue exactly the
         * same command (control still carries start_busy/op/phy/dev/data). */
        bgw_mdio_bus_rearm("timeout");
    }

    rc = ag_drv_lport_mdio_control_get(control);
    if (rc || control->fail || control->start_busy)
    {
        pr_err("%s(%d):LPORT MDIO interface is not ready rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control->fail, control->start_busy);
        rc = LPORT_ERR_IO;
        atomic64_inc(&bgw_mdio_err);
        bgw_mdio_health(1);
    }
    else
    {
        bgw_mdio_health(0);
    }

    bgw_mdio_summary();
    return rc;
}

#define BGW_MDIO_WAIT(c) \
    ((bgw_mdio_timeout_ms > 0) ? bgw_mdio_set_and_wait(c) : mdio_set_and_wait(c))
#else
#define BGW_MDIO_HEALTH(bad) do { } while (0)
#define BGW_MDIO_WAIT(c) mdio_set_and_wait(c)
static uint32_t mdio_set_and_wait(lport_mdio_control *control)
{
    int rc = LPORT_ERR_OK;
    uint32_t retries = LPORT_ACCESS_MDIO_TRANSACTION_RETRY;

    rc = ag_drv_lport_mdio_control_set(control);
    if (rc)
    {
        pr_err("%s(%d):LPORT MDIO interface is not ready, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, control->fail, control->start_busy);
        return LPORT_ERR_IO;

    }

    /* Poll for transaction end & not error */
    do
    {
        UDELAY(10);
        rc = ag_drv_lport_mdio_control_get(control);
    }while ((!rc) && retries-- && control->start_busy && (!control->fail));

    if (!retries)
    {
        pr_err(
            "%s(%d):LPORT MDIO write transaction passed too many retries rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control->fail, control->start_busy);
        return LPORT_ERR_IO;
    }
    else if (control->fail || control->start_busy || rc)
    {
        pr_err(
            "%s(%d):LPORT MDIO write transaction failed or busy rc=%d,fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control->fail, control->start_busy);
        return LPORT_ERR_IO;
    }
    return rc;
}
#endif

int lport_mdio_bus_init(void)
{
    int rc = LPORT_ERR_OK;
    uint8_t free_run_clk_enable;
    uint8_t supress_preamble;
    uint8_t mdio_clk_divider;
    uint8_t mdio_clause;

#if LPORT_MDIO_TRANS_LOCKED
    mutex_init(&mdio_mtx);
#endif
#if LPORT_MDIO_TRANS_INT
    init_completion(&mdio_done);
    lport_mdio_intr_register(LPORT_MDIO_DONE,mdio_trans_done_isr, &mdio_done);
    mdio_timeout = msecs_to_jiffies(LPORT_ACCESS_MDIO_TRANSACTION_TIMEOUT_MS);
    pr_debug ("LPORT MDIO on Interrupt mode\n");
#endif

    rc = ag_drv_lport_mdio_cfg_get(&free_run_clk_enable,&supress_preamble,&mdio_clk_divider,&mdio_clause);
    /*
     * Reference clock (typically 250 MHz) is divided by 2x(mdio_clk_divider+1) to generate MDIO clock(MDC),
     * For example: 0 = 125MHz, 9 = 12.5MHz,  12 = 9.6MHz, 63 = 1.95MHz, 127 = 0.98MHz, 255 = 0.49MHz
     */
    mdio_clk_divider = 12;
    free_run_clk_enable = 1;
    rc = rc ? rc: ag_drv_lport_mdio_cfg_set(free_run_clk_enable,supress_preamble,mdio_clk_divider,mdio_clause);

    return rc;
}

/*
 * BGW320: once a port is configured as PORT_XFI/PORT_HSGMII, lport_serdes_init()
 * runs merlin_core_init()/lane init, which resets the LPORT core.  The LPORT
 * MDIO CFG register then may fall back to its default value -> MDC does not
 * toggle and every C45 access fails with fail=1 busy=0.  Rewrite CFG after
 * serdes init (same log/values as the 4.1.45 production kernel).
 */
int lport_mdio_cfg_rearm(void)
{
    uint8_t free_run_clk_enable;
    uint8_t supress_preamble;
    uint8_t mdio_clk_divider;
    uint8_t mdio_clause;
    int rc;

    MDIO_CHECK_CNTX_LOCK;

    rc = ag_drv_lport_mdio_cfg_get(&free_run_clk_enable, &supress_preamble,
                                   &mdio_clk_divider, &mdio_clause);
    pr_err("LPORT mdio cfg before re-arm: free_run=%d suppress=%d div=%d clause=%d (rc=%d)\n",
        free_run_clk_enable, supress_preamble, mdio_clk_divider, mdio_clause, rc);

    free_run_clk_enable = 1;
    mdio_clk_divider = 12;
    rc = rc ? rc : ag_drv_lport_mdio_cfg_set(free_run_clk_enable, supress_preamble,
                                             mdio_clk_divider, mdio_clause);
    if (rc)
        pr_err("LPORT mdio cfg re-arm write failed rc=%d\n", rc);

    MDIO_CNTX_UNLOCK;
    return rc;
}

int lport_mdio22_wr(uint16_t phyid,uint16_t addr, uint16_t data)
{
    uint8_t free_run_clk_enable;
    uint8_t supress_preamble;
    uint8_t mdio_clk_divider;
    uint8_t mdio_clause;
    lport_mdio_control control;
    int rc = LPORT_ERR_OK;

    MDIO_CHECK_CNTX_LOCK;

    rc = ag_drv_lport_mdio_control_get(&control);
    if (rc || control.start_busy)
    {
        pr_err("%s(%d):LPORT MDIO interface is not ready rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__,__LINE__, rc, control.fail, control.start_busy);
        rc =  LPORT_ERR_IO;
        goto done;
    }
    rc = ag_drv_lport_mdio_cfg_get(&free_run_clk_enable,&supress_preamble,&mdio_clk_divider,&mdio_clause);

    mdio_clause = MDIO_CL22;

    rc = rc ? rc: ag_drv_lport_mdio_cfg_set(free_run_clk_enable,supress_preamble,mdio_clk_divider,mdio_clause);

    control.phy_prt_addr = phyid;
    control.reg_dev_addr = addr;
    control.data_addr = data;
    control.start_busy = 1;
    control.op_code =MDIO_WRITE;
    control.fail = 0;

    rc = BGW_MDIO_WAIT(&control);
    if ( rc )
    {
        pr_err("%s(%d):LPORT MDIO transaction failed rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__,__LINE__, rc, control.fail, control.start_busy);
        rc =  LPORT_ERR_IO;
        goto done;
    }

done:
    MDIO_CNTX_UNLOCK;
    return rc;
}
EXPORT_SYMBOL(lport_mdio22_wr);

int lport_mdio22_rd(uint16_t phyid,uint16_t addr, uint16_t *data)
{
    uint8_t free_run_clk_enable;
    uint8_t supress_preamble;
    uint8_t mdio_clk_divider;
    uint8_t mdio_clause;
    lport_mdio_control control;
    int rc = LPORT_ERR_OK;

    MDIO_CHECK_CNTX_LOCK;
    rc = ag_drv_lport_mdio_control_get(&control);
    if(rc /* || control.fail */ || control.start_busy)
    {
        pr_err("%s(%d):LPORT MDIO interface is not ready rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__,__LINE__, rc, control.fail, control.start_busy);
        rc =  LPORT_ERR_IO;
        goto done;
    }
    rc = ag_drv_lport_mdio_cfg_get(&free_run_clk_enable,&supress_preamble,&mdio_clk_divider,&mdio_clause);

    mdio_clause = MDIO_CL22;

    rc = rc ? rc: ag_drv_lport_mdio_cfg_set(free_run_clk_enable,supress_preamble,mdio_clk_divider,mdio_clause);

    control.phy_prt_addr = phyid;
    control.reg_dev_addr = addr;
    control.start_busy = 1;
    control.op_code =MDIO_CL22_RD;
    control.fail = 0;

    rc = BGW_MDIO_WAIT(&control);
    if ( rc )
    {
        pr_err("%s(%d):LPORT MDIO transaction failed rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__,__LINE__, rc, control.fail, control.start_busy);
        rc =  LPORT_ERR_IO;
        goto done;
    }

    //read the result,mdio_set_and_wait also fetch the result
    *data = control.data_addr;

done:
    MDIO_CNTX_UNLOCK;
    return rc;
}
EXPORT_SYMBOL(lport_mdio22_rd);

int lport_mdio45_rd(uint16_t phyid, uint16_t devid, uint16_t addr, uint16_t *data)
{
    uint8_t free_run_clk_enable;
    uint8_t supress_preamble;
    uint8_t mdio_clk_divider;
    uint8_t mdio_clause;
    lport_mdio_control control;
    int rc = LPORT_ERR_OK;

    MDIO_CHECK_CNTX_LOCK;
    rc = ag_drv_lport_mdio_control_get(&control);
    if (rc || control.start_busy)
    {
        pr_err(
            "%s(%d):LPORT MDIO interface is not ready rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control.fail, control.start_busy);
        rc = LPORT_ERR_IO;
        goto done;
    }
    rc = ag_drv_lport_mdio_cfg_get(&free_run_clk_enable,&supress_preamble, &mdio_clk_divider,
        &mdio_clause);

    mdio_clause = MDIO_CL45;

    rc = rc ?
        rc :
        ag_drv_lport_mdio_cfg_set(free_run_clk_enable,supress_preamble, mdio_clk_divider,
            mdio_clause);

    //write the CL45 address
    control.phy_prt_addr = phyid;
    control.reg_dev_addr = devid;
    control.data_addr = addr;
    control.start_busy = 1;
    control.op_code = MDIO_CL45_ADDRESS;
    control.fail = 0;

    rc = BGW_MDIO_WAIT(&control);
    if (rc)
    {
        pr_err(
            "%s(%d):LPORT MDIO transaction failed rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control.fail, control.start_busy);
        rc = LPORT_ERR_IO;
        goto done;
    }

    //write the read request
    control.start_busy = 1;
    control.op_code = MDIO_CL45_RD;

    rc = BGW_MDIO_WAIT(&control);
    if (rc)
    {
        pr_err(
            "%s(%d):LPORT MDIO transaction failed rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control.fail, control.start_busy);
        rc = LPORT_ERR_IO;
        goto done;
    }

    //read the result,mdio_set_and_wait also fetch the result
    *data = control.data_addr;
done:
    MDIO_CNTX_UNLOCK;
    return rc;
}
EXPORT_SYMBOL(lport_mdio45_rd);

int lport_mdio45_wr(uint16_t phyid, uint16_t devid, uint16_t addr,
    uint16_t data)
{
    uint8_t free_run_clk_enable;
    uint8_t supress_preamble;
    uint8_t mdio_clk_divider;
    uint8_t mdio_clause;
    lport_mdio_control control;
    int rc = LPORT_ERR_OK;

    MDIO_CHECK_CNTX_LOCK;
    rc = ag_drv_lport_mdio_control_get(&control);
    if (rc || control.start_busy)
    {
        pr_err( "%s(%d):LPORT MDIO interface is not ready rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control.fail, control.start_busy);
        rc = LPORT_ERR_IO;
        goto done;
    }
    rc = ag_drv_lport_mdio_cfg_get(&free_run_clk_enable,&supress_preamble, &mdio_clk_divider,
        &mdio_clause);

    mdio_clause = MDIO_CL45;

    rc = rc ?
        rc :
        ag_drv_lport_mdio_cfg_set(free_run_clk_enable,supress_preamble, mdio_clk_divider,
            mdio_clause);

    //write the CL45 address
    control.phy_prt_addr = phyid;
    control.reg_dev_addr = devid;
    control.data_addr = addr;
    control.start_busy = 1;
    control.op_code = MDIO_CL45_ADDRESS;
    control.fail = 0;

    rc = BGW_MDIO_WAIT(&control);
    if (rc)
    {
        pr_err(
            "%s(%d):LPORT MDIO transaction failed rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control.fail, control.start_busy);
        rc = LPORT_ERR_IO;
        goto done;
    }

    //write the read request
    control.start_busy = 1;
    control.op_code = MDIO_WRITE;
    control.data_addr = data;

    rc = BGW_MDIO_WAIT(&control);
    if (rc)
    {
        pr_err(
            "%s(%d):LPORT MDIO transaction failed rc=%d, fail=%d, busy=%d\n",
            __FUNCTION__, __LINE__, rc, control.fail, control.start_busy);
        rc = LPORT_ERR_IO;
        goto done;
    }

done:
    MDIO_CNTX_UNLOCK;
    return rc;
}
EXPORT_SYMBOL(lport_mdio45_wr);
