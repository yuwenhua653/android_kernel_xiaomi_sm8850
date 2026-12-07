/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#define min(a,b) ((a)<(b)?(a):(b))
#define spin_lock_irqsave(lock, flags) ((void)(lock), (flags)=0)
#define spin_unlock_irqrestore(lock, flags) ((void)(lock),(void)(flags))
#define time_before(a,b) ((long)((a)-(b))<0)
static unsigned long jiffies, jeita_deadline;
static bool jeita_ready;
static int jeita_ready_lock;
struct mca_buckchg_jeita_volt_data { int voltage, max_current; };
struct mca_buckchg_jeita_volt_para { int size; struct mca_buckchg_jeita_volt_data *volt_data; };
struct mca_buckchg_jeita_data { int max_current; struct mca_buckchg_jeita_volt_para volt_para; };
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */
int main(void)
{
	/* Abstract fixture: numbers test table selection, not a board setting. */
	struct mca_buckchg_jeita_volt_data rows[]={{10,8},{20,5},{30,2}};
	struct mca_buckchg_jeita_data table={.max_current=7,.volt_para={3,rows}};
	int index;
	assert(mca_buckchg_jeita_get_curr(&table,0,&index)==-EINVAL);
	assert(mca_buckchg_jeita_get_curr(&table,5,&index)==7 && index==0);
	assert(mca_buckchg_jeita_get_curr(&table,15,&index)==5 && index==1);
	assert(mca_buckchg_jeita_get_curr(&table,35,&index)==2 && index==-1);
	rows[2].voltage=20;
	assert(mca_buckchg_jeita_get_curr(&table,5,&index)==-EINVAL);
	jiffies=10;
	assert(!mca_strategy_jeita_ready());
	mca_strategy_jeita_publish(true,20);
	assert(mca_strategy_jeita_ready());
	jiffies=20;
	assert(!mca_strategy_jeita_ready());
	mca_strategy_jeita_publish(true,30);
	mca_strategy_jeita_publish(false,0);
	assert(!mca_strategy_jeita_ready());
	puts("PASS JEITA: table validation, missing voltage, bounded current selection and expiring policy readiness");
}
