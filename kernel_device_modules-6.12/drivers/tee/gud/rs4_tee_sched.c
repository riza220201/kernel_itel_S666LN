// SPDX-License-Identifier: GPL-2.0
/*
 * rs4_tee_sched: the HOT 60 Pro+ 6.12 Trustonic export that Transsion's 6.12 fingerprint driver (tran_fp_v2.ko)
 * imports, for the itel RS4's source-built gud/510 mcDrvModule (Kinibi 510a), which has no such export.
 *
 * tran_fp_v2's ioctl calls set_tee_worker_threads_schedule(1) when a fingerprint operation starts and (0) when it
 * ends. HOT 60's gud/700 implementation (disassembled from its mcDrvModule.ko) switches the TEE worker threads to
 * SCHED_FIFO priority 15 for policy 1 (SCHED_FIFO) and back to SCHED_NORMAL for policy 0; any other policy is -EINVAL.
 * gud/510 names its workers "tee_worker/%d" (kthread_run in nq.c), so this module finds them by name.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/sched/task.h>
#include <linux/rcupdate.h>
#include <linux/string.h>
#include <uapi/linux/sched/types.h>

#define RS4_TEE_WORKER_MAX 8

int set_tee_worker_threads_schedule(int policy)
{
	struct sched_param param = { .sched_priority = 0 };
	struct task_struct *p, *found[RS4_TEE_WORKER_MAX];
	int n = 0, i, ret = 0;

	if (policy == SCHED_FIFO)
		param.sched_priority = 15;
	else if (policy != SCHED_NORMAL)
		return -EINVAL;

	rcu_read_lock();
	for_each_process(p) {
		if (!(p->flags & PF_KTHREAD) || strncmp(p->comm, "tee_worker/", 11))
			continue;
		get_task_struct(p);
		found[n++] = p;
		if (n == RS4_TEE_WORKER_MAX)
			break;
	}
	rcu_read_unlock();

	for (i = 0; i < n; i++) {
		int r = sched_setscheduler_nocheck(found[i], policy, &param);

		if (r && !ret)
			ret = r;
		put_task_struct(found[i]);
	}
	pr_debug("rs4_tee_sched: policy %d on %d tee_worker threads: %d\n", policy, n, ret);
	return ret;
}
EXPORT_SYMBOL(set_tee_worker_threads_schedule);

static int __init rs4_tee_sched_init(void)
{
	return 0;
}

static void __exit rs4_tee_sched_exit(void)
{
}

module_init(rs4_tee_sched_init);
module_exit(rs4_tee_sched_exit);
MODULE_DESCRIPTION("itel RS4: set_tee_worker_threads_schedule for tran_fp_v2 over Trustonic gud/510");
MODULE_LICENSE("GPL");
