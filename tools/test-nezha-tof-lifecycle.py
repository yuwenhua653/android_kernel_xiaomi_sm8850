#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the actual Nezha ToF open, transfer, rail and sleep paths with modeled I/O."""
from pathlib import Path
import os
import subprocess
import tempfile

driver = Path(__file__).resolve().parents[1] / "drivers/stmvl53l5"
source = (driver / "stmvl53l5_module.c").read_text()
firmware = (driver / "stmvl53l5_load_firmware.c").read_text()


def body(declaration, source=source):
    start = source.index(declaration)
    return source[start:source.index("\n}", start) + 2]


model = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <errno.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define BIT(n) (1U<<(n))
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define guard(m) __attribute__((cleanup(unlock_scope))) int *lock_guard=scope
#define __user
#define GFP_KERNEL 0
#define kfree free
#define kmalloc(len,flags) malloc(len)
#define IS_ERR(p) (!(p))
#define PTR_ERR(p) (-ENOMEM)
#define STMVL53L5_FIRMWARE_NOT_LOADED_ERROR (-100)
#define STMVL53L5_POWER_STATE_OFF 0
#define STMVL53L5_POWER_STATE_HP_IDLE 1
#define STMVL53L5_AFTERBOOT_POWER_STATE 2
struct work_struct { int unused; };
struct miscdevice { int unused; };
struct kref { int n; };
struct inode {}; struct file { void *private_data; };
struct sensor { struct { int power_state; bool device_booted; unsigned char device_id,revision_id; } host_dev; };
#define stmvl53l5_dev_t sensor
#define LOG_FUNCTION_START(x) ((void)0)
#define LOG_FUNCTION_END(x) ((void)0)
#define STMVL53L5_ISNULL(p) (!(p))
#define STMVL53L5_ERROR_NONE 0
#define STMVL53L5_ERROR_INVALID_PARAMS (-EINVAL)
#define STMVL53L5_UNKNOWN_SILICON_REVISION (-ENODEV)
enum {GO2_PAGE=0,DEFAULT_PAGE=2,STMVL53L5_BOOT_STATE_HIGH=1};
struct stmvl53l5_comms_struct_t { unsigned short len,reg_index; unsigned char *buf; };
struct device { void *data; };
struct spi_device { struct device dev; };
struct stmvl53l5_module_t {
 int lock, powered, load_error, open_count;
 bool stopping, suspended, firmware_loaded;
 int *supply[3]; struct sensor stdev; struct kref ref;
 struct miscdevice misc; struct work_struct load_work; struct spi_device *device;
};
static const char *const supply_names[3]={"3.3","1.8","1.2"};
static int rails[3], fail_off=-1,fail_on=-1, fw_error, transfers, downloads;
static int regulator_enable(int *r){if(r-rails==fail_on)return -EIO; assert(!*r);*r=1;return 0;}
static int regulator_disable(int *r){if(r-rails==fail_off)return -EIO;assert(*r);*r=0;return 0;}
static int device_id=0xf0,revision=0xc,already_booted=1,wait_error,ack_error,page_error;
static int ack_count,boot_checks,hardware_checks;
static int stmvl53l5_set_page(struct sensor *s,int page){
 return page==DEFAULT_PAGE?page_error:0;}
static int _stmvl53l5_read_byte(struct sensor *s,unsigned reg,unsigned char *v){
 assert(rails[0]&&rails[1]&&rails[2]);hardware_checks++;*v=reg?revision:device_id;return 0;}
static int _stmvl53l5_check_device_booted(struct sensor *s){
 boot_checks++;s->host_dev.device_booted=already_booted;return 0;}
static int stmvl53l5_wait_mcu_boot(struct sensor *s,int goal,int a,int b){
 assert(goal==STMVL53L5_BOOT_STATE_HIGH);if(!wait_error)s->host_dev.device_booted=true;return wait_error;}
static int _stmvl53l5_write_byte(struct sensor *s,unsigned reg,unsigned value){
 assert(reg==0x0e&&value==1);ack_count++;return ack_error;}
static int stmvl53l5_load_fw_stm(struct sensor *s){downloads++;return fw_error;}
static int stmvl53l5_set_power_mode(struct sensor *s,int state){s->host_dev.power_state=state;return 0;}
static void mutex_lock(int *l){assert(!*l);*l=1;}
static void mutex_unlock(int *l){assert(*l);*l=0;}
static int *scope(int *l){mutex_lock(l);return l;}
static void unlock_scope(int **l){mutex_unlock(*l);}
static void kref_get(struct kref *r){r->n++;}
static void kref_put(struct kref *r,void (*f)(struct kref*)){assert(r->n>1);r->n--;}
static void tof_free(struct kref *r){abort();}
#define dev_get_drvdata(dev) ((dev)->data)
#define dev_err(...) ((void)0)
static void cancel_work_sync(struct work_struct *w){}
static int copy_from_user(void *d,const void*s,size_t n){memcpy(d,s,n);return 0;}
#define copy_to_user copy_from_user
static void *memdup_user(const void *p,size_t n){void *q=malloc(n);return q?memcpy(q,p,n):NULL;}
static int stmvl53l5_read_multi(struct sensor*s,unsigned i,void *buf,unsigned len){
 assert(s->host_dev.device_booted);memset(buf,0x55,len);transfers++;return 0;}
static int stmvl53l5_write_multi(struct sensor*s,unsigned i,void *p,unsigned len){return 0;}
"""
test = r"""
int main(void){
 struct spi_device spi={0};struct stmvl53l5_module_t m={.device=&spi,.ref.n=1};
 spi.dev.data=&m;for(int i=0;i<3;i++)m.supply[i]=&rails[i];
 struct file a={.private_data=&m.misc},b={.private_data=&m.misc};
 unsigned char sample=0;struct stmvl53l5_comms_struct_t io={1,1,&sample};
 assert(!tof_power_up(&m));
 device_id=0xff;assert(stmvl53l5_check_rom_firmware_boot(&m.stdev)==-ENODEV && !boot_checks);
 device_id=0xf0;revision=3;assert(stmvl53l5_check_rom_firmware_boot(&m.stdev)==-ENODEV && !boot_checks);
 revision=2;assert(!stmvl53l5_check_rom_firmware_boot(&m.stdev) && boot_checks==1 && !ack_count);
 already_booted=0;revision=0xc;wait_error=-ETIMEDOUT;
 assert(stmvl53l5_check_rom_firmware_boot(&m.stdev)==-ETIMEDOUT && !ack_count);
 wait_error=0;ack_error=-EIO;page_error=-EBUSY;
 assert(stmvl53l5_check_rom_firmware_boot(&m.stdev)==-EIO && ack_count==1);
 ack_error=0;assert(stmvl53l5_check_rom_firmware_boot(&m.stdev)==-EBUSY && ack_count==2);
 page_error=0;already_booted=1;assert(!tof_power_down(&m));
 fw_error=-ENOENT;tof_worker(&m.load_work);assert(m.load_error==-ENOENT&&!m.powered&&!m.firmware_loaded);
 assert(!tof_open(NULL,&a));assert(tof_transfer(&m,&io,false)==-ENOENT&&!transfers);tof_release(NULL,&a);
 a.private_data=&m.misc;fw_error=0;
 assert(!tof_open(NULL,&a)&&m.firmware_loaded&&m.open_count==1&&m.ref.n==2);
 assert(!tof_transfer(&m,&io,false)&&sample==0x55&&transfers==1);
 assert(!tof_open(NULL,&b)&&downloads==3);assert(!tof_suspend(&spi.dev)&&m.powered==7);
 struct file c={.private_data=&m.misc};assert(tof_open(NULL,&c)==-EHOSTDOWN);
 assert(!tof_resume(&spi.dev));tof_release(NULL,&a);tof_release(NULL,&b);
 assert(!m.open_count&&m.ref.n==1);fail_off=1;
 assert(tof_suspend(&spi.dev)==-EIO&&!m.suspended&&m.powered==2);
 int prev_reads=hardware_checks;
 assert(tof_load(&m)==-EIO && m.powered==2 && hardware_checks==prev_reads && downloads==3);
 fail_off=-1;assert(!tof_load(&m) && m.powered==7 && m.firmware_loaded && downloads==4);
 assert(!tof_suspend(&spi.dev)&&m.suspended&&!m.powered&&!m.stdev.host_dev.device_booted);
 tof_worker(&m.load_work);assert(downloads==4&&!m.powered);assert(!tof_resume(&spi.dev)&&!m.powered);
 a.private_data=&m.misc;fail_on=1;assert(!tof_open(NULL,&a)&&m.load_error==-EIO&&!m.powered);
 tof_release(NULL,&a);a.private_data=&m.misc;fail_on=-1;assert(!tof_open(NULL,&a)&&downloads==5);
 assert(!tof_transfer(&m,&io,false)&&transfers==2);tof_release(NULL,&a);
 m.stopping=true;a.private_data=&m.misc;assert(tof_open(NULL,&a)==-ENODEV&&m.ref.n==1);
 puts("PASS ToF first transfer, late firmware, multiple opens, idle suspend, rail errors and reopen");
}
"""
functions = [body("static " + name) for name in (
    "int tof_power_down(", "int tof_power_up(", "int tof_load(", "void tof_worker(",
    "int tof_open(", "int tof_release(", "int tof_transfer(", "int tof_suspend(", "int tof_resume(")]
rom = [body("static int _check_rom_firmware_boot(", firmware),
       body("int stmvl53l5_check_rom_firmware_boot(", firmware)]
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / "check.c").write_text("\n".join([model, *rom, *functions, test]))
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-fsanitize=address,undefined",
                    str(path / "check.c"), "-o", str(path / "check")], check=True)
    subprocess.run([str(path / "check")], check=True)
