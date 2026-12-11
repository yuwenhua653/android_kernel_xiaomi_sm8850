// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint8_t u8;
#define IS_ERR_OR_NULL(p) (!(p) || (uintptr_t)(p)>=(uintptr_t)-4095)
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define PTR_ERR(p) ((long)(intptr_t)(p))
#define pr_info(...) ((void)0)
#define pr_err(...) ((void)0)
#define pr_debug(...) ((void)0)
#define NFCLOG_IPC(...) ((void)0)
struct device { int unused; };
struct i2c_dev { bool irq_enabled,irq_wake_up; };
struct nfc_dev { struct i2c_dev i2c_dev;void *nvmem_nfc_bob1_cell; };
struct i2c_client { struct device dev;int irq;struct nfc_dev *nfc; };
static struct i2c_client client;
static struct i2c_client *to_i2c_client(struct device *d) { return &client; }
static bool allowed;
static int en_error,dis_error,refs,read_error,write_error,freed;
static size_t reply_len=1;
static struct nfc_dev *i2c_get_clientdata(struct i2c_client *c) { return c->nfc; }
static bool device_may_wakeup(struct device *d) { return allowed; }
static int enable_irq_wake(int n) { assert(n==7);if(en_error)return en_error;assert(!refs);refs++;return 0; }
static int disable_irq_wake(int n) { assert(n==7);if(dis_error)return dis_error;assert(refs==1);refs--;return 0; }
static int nvmem_cell_write(void *c,void *p,size_t n) { assert(n==1);return write_error; }
static void *nvmem_cell_read(void *c,size_t *n) { if(read_error)return (void*)(intptr_t)-EIO;*n=reply_len;return calloc(1,reply_len); }
static void kfree(void *p) { assert(!IS_ERR(p));free(p);freed++; }
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */
int main(void)
{
 struct nfc_dev n={.i2c_dev.irq_enabled=true};client.nfc=&n;client.irq=7;allowed=true;
 en_error=-EIO;assert(nfc_i2c_dev_suspend(&client.dev)==-EIO&&!refs&&!n.i2c_dev.irq_wake_up);en_error=0;
 for(int i=0;i<100;i++){assert(!nfc_i2c_dev_suspend(&client.dev));assert(!nfc_i2c_dev_suspend(&client.dev)&&refs==1);allowed=false;dis_error=-EIO;assert(nfc_i2c_dev_resume(&client.dev)==-EIO&&refs==1&&n.i2c_dev.irq_wake_up);dis_error=0;assert(!nfc_i2c_dev_resume(&client.dev)&&!refs);allowed=true;}
 n.nvmem_nfc_bob1_cell=&n;read_error=1;nfc_bob1_set(&n,1);assert(!freed);read_error=0;reply_len=0;nfc_bob1_set(&n,1);assert(freed==1);reply_len=1;nfc_bob1_set(&n,1);assert(freed==2);write_error=-EIO;nfc_bob1_set(&n,1);assert(freed==2);
 puts("PASS NFC wake: balanced wake IRQ on abort/retry and policy change; BOB1 error pointers and empty reads");
}
