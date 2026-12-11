#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the real Nezha fuel gauge wire protocol, verifier ABI and registry under host sanitizers."""
import ast, os, re, subprocess, tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
base=root/'drivers/power/supply/mca'
s=(base/'mca_strategy/strategy_fg/mca_strategy_fg_class.c').read_text()
s=s[s.index('struct mca_fg_entry {'):s.index('static int __init')]
h=(base/'include/mca/strategy/strategy_fg_class.h').read_text().replace('#include <linux/types.h>','')
status_header=(base/'include/mca/strategy/strategy_class.h').read_text().replace('#include <linux/types.h>','')
status_registry=(base/'mca_strategy/mca_strategy_class.c').read_text()
status_registry=status_registry[status_registry.index('struct mca_strategy_func_data {'):
                                status_registry.index('static struct platform_driver')]
ic_header=(base/'include/mca/platform/platform_fg_ic_ops.h').read_text().replace(
    '#include <linux/types.h>', '').replace('#include <linux/stddef.h>', '#include <stddef.h>')
ic_source=(base/'mca_platform/mca_platform_fg_ic_ops.c').read_text()
ic_registry=ic_source[ic_source.index('struct fuelguage_info {'):
                      ic_source.index('EXPORT_SYMBOL(platform_fg_ic_ops_unregister);')]
for api in ('get_batt_cell_info', 'get_temp', 'get_curr', 'get_volt', 'get_cyclecount', 'get_error_state'):
    index=ic_source.index('int platform_fg_ops_'+api+'(')
    ic_registry+='\n'+ic_source[index:ic_source.index('\n}',index)+2]
b=(base/'mca_strategy/strategy_fg/mca_nezha_fg_psy.c').read_text()
b=b[b.index('enum nezha_fg_mode {'):b.index('static const struct of_device_id')]
# Reuse the documented pthread SRCU model, without executing its test.
tree=ast.parse((root/'tools/test-mca-strategy-lifetime.py').read_text())
pre=next(ast.literal_eval(n.value) for n in tree.body if isinstance(n,ast.Assign) and any(isinstance(t,ast.Name) and t.id=='pre' for t in n.targets))
props=sorted(set(re.findall(r'POWER_SUPPLY_PROP_\w+',b)))
pre+='\n#include <limits.h>\n#include <string.h>\nenum power_supply_property {'+','.join(props)+',PROP_COUNT};\n'
pre+=r'''
#define POWER_SUPPLY_STATUS_FULL 4
#define POWER_SUPPLY_HEALTH_GOOD 1
#define EPROBE_DEFER 517
#define ERR_PTR(x) ((void *)(long)(x))
#define PTR_ERR(x) ((long)(x))
#define IS_ERR(x) ((unsigned long)(x) >= (unsigned long)-4095)
union power_supply_propval {int intval; const char *strval;};
struct bq27xxx_device_info;
struct power_supply {struct {void *parent;} dev; struct bq27xxx_device_info *di;struct {void *get_property;} *desc;};
static struct power_supply psy;
static int values[PROP_COUNT], errors[PROP_COUNT];
static const char *cell_vendor;
static int power_supply_get_property(struct power_supply *p,enum power_supply_property prop,union power_supply_propval *v){
 assert(p==&psy); if(errors[prop])return errors[prop];
 if(prop==POWER_SUPPLY_PROP_MANUFACTURER)v->strval=cell_vendor;else v->intval=values[prop];
 return 0;
}
struct device {void *data,*of_node;};struct platform_device {struct device dev;};
static int supplier_error,action_error,refs,nactions;
static void *allocation;
static struct {void (*fn)(void*);void *data;} actions[8];
static void release_mem(void *p){assert(!refs);kfree(p);allocation=NULL;}
static void release_psy(void *p){assert(!rcu_access_pointer(fg_entry));assert(refs==1);refs--;}
static void add_action(void (*fn)(void*),void *data){actions[nactions].fn=fn;actions[nactions++].data=data;}
static void *devm_kzalloc(struct device*d,size_t n,int f){allocation=kzalloc(n,f);if(allocation)add_action(release_mem,allocation);return allocation;}
static struct power_supply *devm_power_supply_get_by_phandle(struct device*d,const char *name){assert(!strcmp(name,"power-supplies"));if(supplier_error==1)return NULL;if(supplier_error)return ERR_PTR(supplier_error);refs++;add_action(release_psy,&psy);return &psy;}
static int dev_err_probe(struct device*d,int ret,const char *fmt,...){return ret;}
static int devm_add_action_or_reset(struct device*d,void(*fn)(void*),void*p){if(action_error){fn(p);return action_error;}add_action(fn,p);return 0;}
static void cleanup(void){while(nactions){--nactions;actions[nactions].fn(actions[nactions].data);}assert(!refs);}
typedef uint8_t u8;
typedef uint32_t u32;
#define BQ27Z561_DIGEST_SIZE 32
#define BQ27Z561 1
#define DL_FLAG_AUTOREMOVE_CONSUMER 1
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define device_property_present(d,k) (board_watts && !strcmp(k,"adapt_power"))
#define device_property_read_u32(d,k,n) (*(n)=board_watts, 0)
#define device_link_add(d,p,f) ((p)?(p):NULL)
#define platform_set_drvdata(p,v) ((p)->dev.data=v)
#define platform_get_drvdata(p) ((p)->dev.data)
#define dev_get_drvdata(p) ((p)->data)
#define bq27xxx_battery_get_property power_supply_get_property
#define power_supply_get_drvdata(p) ((p)->di)
#define of_property_read_bool(node,key) (!!(node))
#define EXPORT_SYMBOL_GPL(name)
#define memzero_explicit(p,n) memset(p,0,n)
#define dev_err(...) ((void)0)
struct mutex {pthread_mutex_t m;};
#define mutex_init(p) pthread_mutex_init(&(p)->m,NULL)
static struct mutex *scope_lock(struct mutex *m){pthread_mutex_lock(&m->m);return m;}
static void scope_unlock(struct mutex **m){pthread_mutex_unlock(&(*m)->m);}
#define guard(kind) __attribute__((cleanup(scope_unlock))) struct mutex *held = scope_lock
struct attribute {int dummy;};struct device_attribute {struct attribute attr;};
struct attribute_group {struct attribute **attrs;};
#define DEVICE_ATTR(n,mode,r,w) struct device_attribute dev_attr_##n
#define DEVICE_ATTR_RO(n) struct device_attribute dev_attr_##n
#define mca_sysfs_remove_link_group(...) ((void)0)
#define mca_sysfs_create_link_group(...) (0)
#define sysfs_emit(p,fmt,v) sprintf(p,fmt,v)
#define MCA_EVENT_TYPE_HW_INFO 3
#define MCA_EVENT_BATT_AUTH_PASS 7
static int notices,board_watts;
static void mca_event_block_notify(int t,int e,void *p){assert(t==3&&e==7);notices++;}
#include <stddef.h>
typedef int64_t s64;
#define div_s64(n,d) ((n)/(d))
struct work_struct {int dummy;};
struct delayed_work {struct work_struct work;};
struct mca_votable {int dummy;};
struct notifier_block {int (*notifier_call)(struct notifier_block *,unsigned long,void *);};
#define container_of(p,t,f) ((t *)((char *)(p)-offsetof(t,f)))
#define to_delayed_work(p) container_of(p,struct delayed_work,work)
#define INIT_DELAYED_WORK(...) ((void)0)
#define cancel_delayed_work_sync(...) ((void)0)
#define mod_delayed_work(...) ((void)0)
#define mca_event_block_notify_register(...) 0
#define mca_event_block_notify_unregister(...) ((void)0)
#define MAIN_BUCK_CHARGER 0
#define MCA_EVENT_USB_DISCONNECT 0
#define NOTIFY_DONE 0
#define NOTIFY_OK 1
#define mca_is_client_vote_enabled(v,n) false
static struct mca_votable *mca_find_votable(const char *name){return NULL;}
static int mca_vote(struct mca_votable *v,const char *n,bool on,int val){return -ENODEV;}
static int platform_class_buckchg_ops_get_online(int role,int *value){return -ENODEV;}
static int kstrtouint(const char*s,int base,unsigned int *out){
 char *end;unsigned long v=strtoul(s,&end,base);if(s==end||(*end&&strcmp(end,"\n")))return -EINVAL;*out=v;return 0;}
static int hex2bin(u8 *out,const char *in,size_t n){
 for(size_t i=0;i<n;i++){unsigned int v;char pair[]={in[2*i],in[2*i+1],0};if(!isxdigit(pair[0])||!isxdigit(pair[1])||sscanf(pair,"%x",&v)!=1)return -EINVAL;out[i]=v;}return 0;}
static void bin2hex(char *out,const u8 *in,size_t n){for(size_t i=0;i<n;i++)sprintf(out+2*i,"%02x",in[i]);}
struct bq27xxx_device_info {
 int chip; struct device *dev; bool removed; struct mutex lock;
 struct {int (*write)(struct bq27xxx_device_info*,u8,int,bool);
 int (*read_bulk)(struct bq27xxx_device_info*,u8,u8*,int);
 int (*write_bulk)(struct bq27xxx_device_info*,u8,u8*,int);} bus;
};
static u8 rating='B',command[4];static int bad_echo,bad_length,bad_sum,error_reg=-1,fail_once=-1,waited,commits;
static void usleep_range(int a,int b){assert(a>=4000);}
static void msleep(int ms){assert(ms==400);waited++;}
static int select_mac(struct bq27xxx_device_info*d,u8 reg,int cmd,bool single){
 assert(reg==0x3e&&cmd==0x4c&&!single);return error_reg==reg?-EIO:0;}
static int get_block(struct bq27xxx_device_info*d,u8 reg,u8 *out,int len){
 if(error_reg==reg)return -EIO;
 if(reg==0x40){assert(len==32&&waited);memset(out,0xa5,len);return 0;}
 assert(reg==0x3e&&len==36);memset(out,0,len);out[0]=bad_echo?0:0x4c;out[6]=rating;out[34]=~(out[0]+rating)+bad_sum;out[35]=bad_length?8:9;return 0;}
static int put_block(struct bq27xxx_device_info*d,u8 reg,u8 *buf,int len){
 if(error_reg==reg)return -EIO;
 if(fail_once==reg){fail_once=-1;return -EIO;}
 if(reg==0x3e&&len==36){assert(!buf[0]&&!buf[1]&&buf[35]==36);unsigned sum=0;for(int i=0;i<32;i++)sum+=buf[2+i];assert(buf[34]==(u8)~sum);return 0;}
 if(reg==0x3e){assert(len==4&&(buf[0]==0x3e||buf[0]==0x3f)&&!buf[1]&&buf[2]==(buf[0]==0x3e)&&!buf[3]);memcpy(command,buf,4);return 0;}
 assert(reg==0x60&&len==2&&buf[1]==6&&buf[0]==(u8)~(command[0]+command[2]));commits++;return 0;}
'''
# release_psy references registry; place stubs after registry definitions.
split=pre.index('struct device {')
pre,stubs=pre[:split],pre[split:]
pre = '#include <stdint.h>\n#include <ctype.h>\n' + pre
ic_preamble = """
typedef uint8_t u8;
typedef uint32_t u32;
#define kmalloc(n,f) kzalloc(n,f)
#ifndef rcu_dereference_protected
#define rcu_dereference_protected(p,c) rcu_access_pointer(p)
#endif
"""
gauge=(root/'drivers/power/supply/bq27xxx_battery.c').read_text()
gauge=gauge[gauge.index('static struct bq27xxx_device_info *bq27z561_nezha_supplier'):
            gauge.index('EXPORT_SYMBOL_GPL(bq27z561_nezha_fastcharge);')]
# Registry mutexes are pthread mutexes. Bridge and gauge model struct mutex.
bridge_locks = """\n#undef mutex_lock
#undef mutex_unlock
#define mutex_lock(x) pthread_mutex_lock(&(x)->m)
#define mutex_unlock(x) pthread_mutex_unlock(&(x)->m)
"""
test=r'''
static int a=3,bdata=4;
static int pack_match(int *out)
{
 return mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_FG,
                                     STRATEGY_STATUS_TYPE_FG_BATT_MATCH, out);
}
static atomic_int entered,leave,removed;
static int block(void *p,int*out){atomic_store(&entered,1);while(!atomic_load(&leave))sched_yield();*out=*(int*)p;return 0;}
static void *reader(void*p){int v;assert(!strategy_class_fg_ops_get_voltage(&v)&&v==3);return NULL;}
static void *remover(void*p){assert(!strategy_class_fg_ops_unregister(&a));atomic_store(&removed,1);return NULL;}
int main(void){
 struct platform_device p={0};int v=99;bool auth=true;pthread_t rd,wr;
 struct strategy_fg_class_ops ops={.strategy_fg_get_voltage=block};
 assert(strategy_class_fg_ops_get_voltage(&v)==-ENODEV&&v==99);
 assert(!strategy_class_fg_ops_get_charging_done());
 assert(strategy_class_fg_ops_get_voltage(NULL)==-EINVAL);
 assert(strategy_class_fg_ops_get_soc_decimal(&v,NULL)==-EINVAL);
 assert(strategy_class_fg_ops_register(NULL,&ops)==-EINVAL);
 fail_alloc=1;assert(strategy_class_fg_ops_register(&a,&ops)==-ENOMEM);fail_alloc=0;
 assert(!strategy_class_fg_ops_register(&a,&ops));
 assert(strategy_class_fg_ops_register(&bdata,&ops)==-EBUSY);
 assert(strategy_class_fg_ops_unregister(&bdata)==-ENOENT);
 pthread_create(&rd,NULL,reader,NULL);while(!atomic_load(&entered))sched_yield();
 pthread_create(&wr,NULL,remover,NULL);while(rcu_access_pointer(fg_entry))sched_yield();
 assert(!atomic_load(&removed));atomic_store(&leave,1);pthread_join(rd,NULL);pthread_join(wr,NULL);
 assert(!atomic_load(&live));
 supplier_error=1;assert(nezha_fg_probe(&p)==-EPROBE_DEFER);cleanup();
 supplier_error=-ENODEV;assert(nezha_fg_probe(&p)==-ENODEV);cleanup();
 supplier_error=0;action_error=-ENOMEM;assert(nezha_fg_probe(&p)==-ENOMEM);cleanup();
 action_error=0;assert(!nezha_fg_probe(&p));assert(refs==1);
 values[POWER_SUPPLY_PROP_VOLTAGE_NOW]=4400123;
 assert(!strategy_class_fg_ops_get_voltage(&v)&&v==4400);
 values[POWER_SUPPLY_PROP_CURRENT_NOW]=2500000;
 assert(!strategy_class_fg_ops_get_current(&v)&&v==-2500000);
 values[POWER_SUPPLY_PROP_CURRENT_NOW]=-350000;
 assert(!strategy_class_fg_ops_get_current(&v)&&v==350000);
 values[POWER_SUPPLY_PROP_TEMP]=-50;assert(!strategy_class_fg_ops_get_temperature(&v)&&v==-50);
 values[POWER_SUPPLY_PROP_CAPACITY]=87;assert(strategy_class_fg_ops_get_soc()==87);
 assert(!strategy_class_fg_ops_get_rsoc(&v)&&v==87);
 values[POWER_SUPPLY_PROP_CHARGE_NOW]=1234000;assert(!strategy_class_fg_get_rm(&v)&&v==1234000);
 values[POWER_SUPPLY_PROP_STATUS]=POWER_SUPPLY_STATUS_FULL;assert(strategy_class_fg_ops_get_charging_done());
 errors[POWER_SUPPLY_PROP_STATUS]=-EIO;assert(!strategy_class_fg_ops_get_charging_done());
 errors[POWER_SUPPLY_PROP_VOLTAGE_NOW]=-EIO;v=77;assert(strategy_class_fg_ops_get_voltage(&v)==-EIO&&v==77);
 values[POWER_SUPPLY_PROP_CURRENT_NOW]=INT_MIN;assert(strategy_class_fg_ops_get_current(&v)==-ERANGE&&v==77);
 values[POWER_SUPPLY_PROP_CAPACITY]=101;assert(strategy_class_fg_ops_get_soc()==-ERANGE);
 assert(strategy_class_fg_set_fastcharge(true)==-EOPNOTSUPP);
 assert(pack_match(&v)==-ENODEV);
 assert(strategy_class_fg_is_chip_ok()==-EIO);
 errors[POWER_SUPPLY_PROP_VOLTAGE_NOW]=0;values[POWER_SUPPLY_PROP_VOLTAGE_NOW]=0;
 assert(strategy_class_fg_is_chip_ok()==-ERANGE);
 values[POWER_SUPPLY_PROP_VOLTAGE_NOW]=4400000;assert(strategy_class_fg_is_chip_ok()==1);
 assert(!strategy_class_fg_ops_get_thermal_temperature(&v)&&v==-50);
 errors[POWER_SUPPLY_PROP_TEMP]=-EIO;v=77;
 assert(strategy_class_fg_ops_get_thermal_temperature(&v)==-EIO&&v==77);
 assert(strategy_class_fg_get_authentic(&auth)==-EOPNOTSUPP&&auth);
 assert(strategy_class_fg_ops_set_charging_done(true)==-EOPNOTSUPP);
 cleanup();assert(!atomic_load(&live));assert(strategy_class_fg_ops_get_voltage(&v)==-ENODEV);
 struct device gauge_dev={.of_node=(void*)1};
 struct bq27xxx_device_info di={.chip=1,.dev=&gauge_dev,.bus={select_mac,get_block,put_block}};
 typeof(*psy.desc) descriptor={.get_property=power_supply_get_property};
 psy.desc=&descriptor;psy.di=&di;psy.dev.parent=&gauge_dev;mutex_init(&di.lock);
 board_watts=90;
 assert(!mca_strategy_ops_register(STRATEGY_FUNC_TYPE_FG,NULL,nezha_fg_get_status,NULL,&a));
 assert(nezha_fg_probe(&p)==-EBUSY);cleanup();
 assert(!mca_strategy_ops_unregister(STRATEGY_FUNC_TYPE_FG,&a));assert(!atomic_load(&live));
 assert(!nezha_fg_probe(&p));assert(!strategy_class_fg_get_authentic(&auth)&&!auth);
 const char *cell=NULL; bool bad=false;
 cell_vendor="atl";assert(!platform_fg_ops_get_batt_cell_info(FG_IC_MASTER,&cell)&&!strcmp(cell,"atl"));
 cell_vendor="lwn";assert(!platform_fg_ops_get_batt_cell_info(FG_IC_MASTER,&cell)&&!strcmp(cell,"lwn"));
 cell_vendor="unknown";assert(platform_fg_ops_get_batt_cell_info(FG_IC_MASTER,&cell)==-ENODATA&&!cell);
 cell_vendor=NULL;assert(platform_fg_ops_get_batt_cell_info(FG_IC_MASTER,&cell)==-ENODATA&&!cell);
 errors[POWER_SUPPLY_PROP_MANUFACTURER]=-EBADMSG;
 assert(platform_fg_ops_get_batt_cell_info(FG_IC_MASTER,&cell)==-EBADMSG&&!cell);
 errors[POWER_SUPPLY_PROP_MANUFACTURER]=0;cell_vendor="atl";
 assert(platform_fg_ops_get_batt_cell_info(FG_IC_SLAVE,&cell)==-EOPNOTSUPP);
 values[POWER_SUPPLY_PROP_HEALTH]=POWER_SUPPLY_HEALTH_GOOD;
 assert(!platform_fg_ops_get_error_state(FG_IC_MASTER,&bad)&&!bad);
 values[POWER_SUPPLY_PROP_HEALTH]=0;assert(!platform_fg_ops_get_error_state(FG_IC_MASTER,&bad)&&bad);
 errors[POWER_SUPPLY_PROP_VOLTAGE_NOW]=-EIO;
 assert(platform_fg_ops_get_error_state(FG_IC_MASTER,&bad)==-EIO&&bad);
 errors[POWER_SUPPLY_PROP_VOLTAGE_NOW]=0;
 values[POWER_SUPPLY_PROP_CURRENT_NOW]=884000;
 assert(!platform_fg_ops_get_curr(FG_IC_MASTER,&v)&&v==-884000);
 assert(!platform_fg_ops_get_volt(FG_IC_MASTER,&v)&&v==4400);
 errors[POWER_SUPPLY_PROP_TEMP]=0;values[POWER_SUPPLY_PROP_TEMP]=263;
 assert(!platform_fg_ops_get_temp(FG_IC_MASTER,&v)&&v==263);
 values[POWER_SUPPLY_PROP_CYCLE_COUNT]=16;assert(!platform_fg_ops_get_cyclecount(FG_IC_MASTER,&v)&&v==16);
 v=99;assert(!pack_match(&v)&&v==0);
 assert(mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_FG, STRATEGY_STATUS_TYPE_FG_FIRST_TERM, &v)==-EOPNOTSUPP);
 char challenge[66],digest[70];memset(challenge,'3',64);challenge[64]='\n';challenge[65]=0;
 assert(verify_digest_show(&p.dev,NULL,digest)==-ENODATA);
 assert(authentic_store(&p.dev,NULL,"1",1)==-EACCES&&strategy_class_fg_set_fastcharge(true)==-EACCES);
 assert(verify_slave_flag_store(&p.dev,NULL,"1",1)==-ENODEV);
 assert(verify_digest_store(&p.dev,NULL,challenge,65)==-ENODEV);assert(verify_slave_flag_store(&p.dev,NULL,"0",1)==1);
 assert(verify_digest_store(&p.dev,NULL,challenge,63)==-EINVAL);
 error_reg=0x40;assert(verify_digest_store(&p.dev,NULL,challenge,65)==-EIO);error_reg=-1;
 assert(verify_digest_show(&p.dev,NULL,digest)==-ENODATA);
 assert(verify_digest_store(&p.dev,NULL,challenge,65)==65);
 assert(authentic_store(&p.dev,NULL,"1",1)==-EACCES);
 assert(verify_digest_show(&p.dev,NULL,digest)==65&&!strcmp(digest+60,"a5a5"));
 bad_echo=1;assert(authentic_store(&p.dev,NULL,"1",1)==-EPROTO);bad_echo=0;
 bad_length=1;assert(authentic_store(&p.dev,NULL,"1",1)==-EPROTO);bad_length=0;
 bad_sum=1;assert(authentic_store(&p.dev,NULL,"1",1)==-EBADMSG);bad_sum=0;
 rating='?';assert(authentic_store(&p.dev,NULL,"1",1)==-ENODATA);
 rating='C';assert(authentic_store(&p.dev,NULL,"1",1)==-EKEYREJECTED&&notices==0);
 rating='B';assert(authentic_store(&p.dev,NULL,"1",1)==-EACCES);
 assert(verify_digest_store(&p.dev,NULL,challenge,64)==64&&verify_digest_show(&p.dev,NULL,digest)==65);
 assert(authentic_store(&p.dev,NULL,"1",1)==1&&notices==1&&strategy_class_fg_get_authentic(&auth)==0&&auth);
 assert(!pack_match(&v)&&v==1);
 error_reg=0x3e;v=99;assert(pack_match(&v)==-EIO&&v==0);error_reg=-1;
 assert(!pack_match(&v)&&v==1);
 assert(authentic_store(&p.dev,NULL,"1",1)==-EACCES);
 error_reg=0x60;assert(strategy_class_fg_set_fastcharge(true)==-EIO&&strategy_class_fg_get_fastcharge()==-ENODATA);
 error_reg=-1;assert(!strategy_class_fg_set_fastcharge(true)&&strategy_class_fg_get_fastcharge()==1&&commits==1);
 assert(!strategy_class_fg_set_fastcharge(true)&&commits==1);
 error_reg=0x60;assert(authentic_store(&p.dev,NULL,"0",1)==-EIO);assert(!strategy_class_fg_get_authentic(&auth)&&!auth);
 error_reg=-1;assert(authentic_store(&p.dev,NULL,"0",1)==1&&strategy_class_fg_get_fastcharge()==0&&commits==2);
 assert(verify_digest_store(&p.dev,NULL,challenge,64)==64&&verify_digest_show(&p.dev,NULL,digest)==65);
 assert(authentic_store(&p.dev,NULL,"1",1)==1&&!strategy_class_fg_set_fastcharge(true));
 rating='C';assert(strategy_class_fg_set_fastcharge(true)==-EKEYREJECTED);
 assert(strategy_class_fg_get_fastcharge()==0&&!strategy_class_fg_get_authentic(&auth)&&!auth);
 rating='B';assert(verify_digest_store(&p.dev,NULL,challenge,64)==64&&verify_digest_show(&p.dev,NULL,digest)==65);
 assert(authentic_store(&p.dev,NULL,"1",1)==1&&!strategy_class_fg_set_fastcharge(true));
 rating='C';v=99;assert(!pack_match(&v)&&v==0);
 assert(!strategy_class_fg_get_authentic(&auth)&&!auth&&strategy_class_fg_get_fastcharge()==0);
 rating='B';assert(!pack_match(&v)&&v==0);
 /* OS4 batterysecret: write 64 hex characters and NUL, rewind, read 64. */
 rating='B';challenge[64]=0;assert(verify_digest_store(&p.dev,NULL,challenge,65)==65);
 assert(verify_digest_show(&p.dev,NULL,digest)==65&&digest[64]==0);
 assert(authentic_store(&p.dev,NULL,"1\n",2)==2);
 fail_once=0x60;assert(strategy_class_fg_set_fastcharge(true)==-EIO);
 assert(strategy_class_fg_get_fastcharge()==0&&command[0]==0x3f);
 assert(verify_digest_store(&p.dev,NULL,challenge,63)==-EINVAL);
 assert(verify_digest_show(&p.dev,NULL,digest)==-ENODATA&&!strategy_class_fg_get_authentic(&auth)&&!auth);
 challenge[64]='!';assert(verify_digest_store(&p.dev,NULL,challenge,65)==-EINVAL);
 challenge[9]='X';assert(verify_digest_store(&p.dev,NULL,challenge,64)==-EINVAL);
 nezha_fg_stop(&p);assert(verify_digest_store(&p.dev,NULL,challenge,64)==-ENODEV);
 v=77;assert(pack_match(&v)==-ENODEV&&v==0);
 assert(strategy_class_fg_is_chip_ok()==-ENODEV);cleanup();
 assert(platform_fg_ops_get_batt_cell_info(FG_IC_MASTER,&cell)==-EOPNOTSUPP);
 assert(pack_match(&v)==-ENODEV&&!atomic_load(&live));
 puts("PASS fuel gauge protocol, verifier lifecycle, pack rating, mode retry and synchronized withdrawal");
}
'''
with tempfile.TemporaryDirectory() as tmp:
 c=Path(tmp)/'test.c';exe=Path(tmp)/'test';c.write_text(pre+h+status_header+s+status_registry+ic_preamble+ic_header+ic_registry+stubs+bridge_locks+gauge+b+test)
 subprocess.run([os.getenv('CC','cc'),'-g','-O1','-pthread','-fsanitize=address,undefined','-fno-omit-frame-pointer',str(c),'-o',str(exe)],check=True)
 env=dict(os.environ);env.setdefault('ASAN_OPTIONS','detect_leaks=0');subprocess.run([str(exe)],check=True,env=env,timeout=30)
