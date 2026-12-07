// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
#define dev_err_ratelimited(...) ((void)0)
struct device { int id; };
struct snd_event_ops { int (*enable)(struct device *,void *); void (*disable)(struct device *,void *); };
struct snd_event_client { struct device *dev; const struct snd_event_ops *ops; void *data; bool attached,state; };
struct snd_event_client_array { struct device *dev; struct snd_event_client *clnt; };
struct snd_event_clients { unsigned int num_clients; struct snd_event_client_array *cl_arr; };
struct snd_master { struct device *dev; const struct snd_event_ops *ops; void *data;
	bool state, fwk_state, clients_found; struct snd_event_clients *clients; };
static struct snd_master *master;
static unsigned int disabled;
static void disable(struct device *dev,void *p) { disabled |= 1U<<dev->id; }
/* DRIVER FUNCTIONS */
int main(void)
{
	struct device d1={1},d2={2},dm={3};
	struct snd_event_ops ops={.disable=disable};
	struct snd_event_client a={.dev=&d1,.ops=&ops,.attached=true,.state=true};
	struct snd_event_client b={.dev=&d2,.ops=&ops,.attached=true,.state=true};
	struct snd_event_client_array slots[3]={{.clnt=&a,.dev=&d1},{0},{.clnt=&b,.dev=&d2}};
	struct snd_event_clients cs={3,slots};
	struct snd_master m={.dev=&dm,.ops=&ops,.state=true,.clients=&cs};
	master=&m;
	assert(!snd_event_detach_client(&b));
	assert(!slots[2].clnt && !slots[2].dev && !b.attached && !b.state && !disabled);
	snd_event_detach_all(&m); assert(!a.attached);
	/* A re-probe can attach the same providers, including their old slots. */
	a.attached=b.attached=a.state=b.state=true;
	slots[1]=(struct snd_event_client_array){.clnt=&b,.dev=&d2};
	cs.num_clients=2; m.clients_found=m.fwk_state=true;
	assert(!snd_event_detach_client(&a));
	assert(!m.clients_found && !m.fwk_state && !slots[0].clnt && !a.attached);
	assert(disabled==((1U<<1)|(1U<<2)|(1U<<3)));
	snd_event_detach_all(&m); assert(!b.attached);
	puts("PASS SND event partial detach, one offline transition and reusable provider attachments");
}
