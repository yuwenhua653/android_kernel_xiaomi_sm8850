/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint64_t u64;
typedef uint32_t u32;
static u64 wired_display;
#define atomic64_read(p) (*(p))
#define atomic64_set(p,v) (*(p)=(v))
#define STRATEGY_FUNC_TYPE_BUCK_CHARGE 1
#define STRATEGY_STATUS_TYPE_ONLINE 1
#define MCA_EVENT_USB_DISCONNECT 2
#define MCA_EVENT_USB_CONNECT 1
struct usb_psy_info { int charge_enable; };
static int blocked, cable, cable_rc, cable_reads;
static int connector_antiburn_is_triggered(void) { return blocked; }
static int mca_strategy_func_get_status(int type,int prop,int *data)
{ cable_reads++; *data=cable; return cable_rc; }
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,y) ((x)=(y))
#define container_of(ptr,type,member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define NOTIFY_DONE 0
#define NOTIFY_OK 1
#define MCA_EVENT_NOTIFY_SIZE 96
#define ADAPTER_PROTOCOL_PPS 3
#define ADAPTER_PROTOCOL_PD 2
#define TYPEC_PORT_0 0
#define MCA_QUICK_PD_FIXED_CHG_ADP_DEFAULT_VOLT 9000
#define MCA_QUICK_CHG_ADP_DEFAULT_VOLT 5000
enum { POWER_SUPPLY_TYPE_USB=4, POWER_SUPPLY_TYPE_USB_CDP, POWER_SUPPLY_TYPE_USB_DCP,
 POWER_SUPPLY_TYPE_USB_PD, POWER_SUPPLY_TYPE_USB_TYPE_C, POWER_SUPPLY_TYPE_USB_ACA };
enum { POWER_SUPPLY_USB_TYPE_UNKNOWN, POWER_SUPPLY_USB_TYPE_SDP, POWER_SUPPLY_USB_TYPE_CDP,
 POWER_SUPPLY_USB_TYPE_DCP, POWER_SUPPLY_USB_TYPE_C, POWER_SUPPLY_USB_TYPE_PD,
 POWER_SUPPLY_USB_TYPE_PD_PPS, POWER_SUPPLY_USB_TYPE_ACA };
enum { ADP_ICON_TYPE_NORMAL,ADP_ICON_TYPE_FAST,ADP_ICON_TYPE_FLASH,ADP_ICON_TYPE_TURBO,ADP_ICON_TYPE_SUPER };
enum { POWER_SUPPLY_HEALTH_UNKNOWN,POWER_SUPPLY_HEALTH_GOOD,POWER_SUPPLY_HEALTH_COLD };
enum { MCA_EVENT_BATT_BTB_CHANGE, MCA_EVENT_LPD_STATUS_CHANGE, MCA_EVENT_CC_SHORT_VBUS,
 MCA_EVENT_VBAT_OVP_CHANGE, MCA_EVENT_IBAT_OCP_CHANGE, MCA_EVENT_SBU_LPD_CHANGE,
 MCA_EVENT_SOC_LIMIT, MCA_EVENT_BATTERY_DTPT, MCA_EVENT_CSD_SEND_PULSE, MCA_EVENT_FG_OTA_PROCESS,
 MCA_EVENT_CP_REVERT_CHANGE=0x2e };
struct notifier_block { int dummy; };
struct mca_event_notify_data { char *event; int event_len; };
struct business_charger {
 struct usb_psy_info *usb_psy_info;
 struct notifier_block hw_info_nb, chg_sts_nb;
 int wired_power_max, wired_qucik_charge_type, bc12_active;
 struct { unsigned int asuint32; } abnormal_info;
};
struct mca_quick_charge_info {
 bool pd_switch_to_pmic,trigger_antr_burn;
 struct { int cur_adp_volt,cur_adp_cur,max_adp_curr,max_adp_volt,min_adp_volt,adp_type,cur_protocol; } proc_data;
};
static int health=1, health_err, watts, error, last_icon, queued, bytes;
static void business_charger_add_event_node(unsigned long event,void *data,int size,struct business_charger *charger)
{ queued++; bytes=size; }
static int strategy_class_fg_get_health(int *h) { *h=health; return health_err; }
static int protocol_class_get_adapter_max_power(int type,unsigned *p) { *p=watts; return error; }
static void mca_event_report_uevent(struct mca_event_notify_data *e)
{ assert(sscanf(e->event,"POWER_SUPPLY_QUICK_CHARGE_TYPE=%d",&last_icon)==1); }
static int protocol_class_set_adapter_volt_and_curr(int type,int v,int c) { return error; }
static int protocol_class_pd_set_fixed_volt(int port,int v) { return error; }
static int protocol_class_qc_set_volt(int port,int v) { return error; }
static int stategy_quickchg_is_pdo_9v(struct mca_quick_charge_info *q) { return 0; }
/* DRIVER TYPES */
struct strategy_buckchg_dev {
 struct { int real_type,online,curr_pd_pos; bool is_pd_9v,pdsuspendsupported; } proc_data;
 struct adapter_power_cap_info pwr_cap;
};
static struct adapter_power_cap_info incoming;
static int protocol_class_get_adapter_power_cap(int type,struct adapter_power_cap_info *dest)
{ *dest=incoming; return error; }
static int protocol_class_pd_get_suspend_support_status(int port,bool *dest) { *dest=true; return error; }
/* DRIVER FUNCTIONS */
int main(void)
{
 struct usb_psy_info psy={.charge_enable=1};
 struct business_charger c={.bc12_active=1,.usb_psy_info=&psy};
 int icon=0,power=0;
 cable=1;
 assert(!business_charger_online_sample(MCA_EVENT_USB_DISCONNECT) && !cable_reads);
 assert(business_charger_online_sample(MCA_EVENT_USB_CONNECT)==1 && cable_reads==1);
 cable_rc=-EIO;
 assert(business_charger_online_sample(MCA_EVENT_USB_CONNECT)==-ENODATA);
 cable_rc=0; cable=2;
 assert(business_charger_online_sample(MCA_EVENT_USB_CONNECT)==-ENODATA);
 cable=0;
 assert(!business_charger_online_sample(MCA_EVENT_USB_CONNECT));
 assert(usb_psy_limit_ua(65535)==-ENODATA && usb_psy_limit_ua(15000)==15000000);
 int sub=0, mode=1;
 assert(usb_psy_classify(0,&sub)==POWER_SUPPLY_TYPE_USB && sub==POWER_SUPPLY_USB_TYPE_UNKNOWN);
 assert(usb_psy_classify(XM_CHARGER_TYPE_TYPEC,&sub)==POWER_SUPPLY_TYPE_USB_TYPE_C && sub==POWER_SUPPLY_USB_TYPE_C);
 assert(usb_psy_classify(XM_CHARGER_TYPE_PD,&sub)==POWER_SUPPLY_TYPE_USB_PD && sub==POWER_SUPPLY_USB_TYPE_PD);
 assert(usb_psy_classify(XM_CHARGER_TYPE_PPS,&sub)==POWER_SUPPLY_TYPE_USB_PD && sub==POWER_SUPPLY_USB_TYPE_PD_PPS);
 assert(usb_psy_classify(XM_CHARGER_TYPE_DCP,&sub)==POWER_SUPPLY_TYPE_USB_DCP && sub==POWER_SUPPLY_USB_TYPE_DCP);
 assert(usb_psy_limit_ua(500)==500000 && usb_psy_limit_ua(-1)==-ENODATA && usb_psy_limit_ua(INT_MAX)==-ENODATA);
 assert(business_charger_notifier_chg_sts_cb(&c.chg_sts_nb,0x2e,NULL)==NOTIFY_DONE && !queued);
 assert(business_charger_notifier_chg_sts_cb(&c.chg_sts_nb,0x2f,NULL)==NOTIFY_OK && queued==1 && !bytes);
 assert(business_charger_notifier_hw_cb(&c.hw_info_nb,0x2e,&mode)==NOTIFY_OK && queued==2 && bytes==sizeof(int));
 watts=50;
 assert(business_charger_pps_icon(&c)==ADP_ICON_TYPE_SUPER && c.wired_power_max==50);
 watts=30; assert(business_charger_pps_icon(&c)==ADP_ICON_TYPE_TURBO);
 watts=20; assert(business_charger_pps_icon(&c)==ADP_ICON_TYPE_FLASH);
 watts=0; assert(!business_charger_pps_icon(&c) && !c.wired_power_max);
 error=-ETIMEDOUT; watts=60;
 assert(!business_charger_pps_icon(&c) && !c.wired_power_max);
 business_charger_report_wired_quick_charge_type(&c,ADP_ICON_TYPE_FAST);
 assert(last_icon==ADP_ICON_TYPE_FAST && c.wired_qucik_charge_type==last_icon);
 c.wired_power_max=50;
 business_charger_report_wired_quick_charge_type(&c,ADP_ICON_TYPE_SUPER);
 mca_strategy_read_wired(&icon,&power);
 assert(icon==ADP_ICON_TYPE_SUPER && power==50 && last_icon==icon);
 blocked=1;
 business_charger_report_wired_quick_charge_type(&c,ADP_ICON_TYPE_SUPER);
 mca_strategy_read_wired(&icon,&power);
 assert(!icon && !power && !last_icon);
 blocked=0; psy.charge_enable=0;
 business_charger_report_wired_quick_charge_type(&c,ADP_ICON_TYPE_SUPER);
 mca_strategy_read_wired(&icon,&power);
 assert(!icon && !power && !last_icon);
 psy.charge_enable=1;
 health_err=-ENODATA;
 business_charger_report_wired_quick_charge_type(&c,ADP_ICON_TYPE_SUPER);
 assert(!last_icon && !c.wired_qucik_charge_type);
 health_err=0; c.abnormal_info.asuint32=1;
 business_charger_report_wired_quick_charge_type(&c,ADP_ICON_TYPE_SUPER);
 assert(!last_icon && !c.wired_qucik_charge_type);
 struct strategy_buckchg_dev b={.proc_data={.online=1,.real_type=XM_CHARGER_TYPE_PD}};
 incoming.nums=1;
 incoming.cap[0]=(struct adapter_power_cap){.min_voltage=9000,.max_voltage=9000,.max_current=2000,.max_power=18000};
 error=0;
 buck_refresh_pdos(&b);
 assert(b.pwr_cap.nums==1 && b.proc_data.pdsuspendsupported);
 b.proc_data.is_pd_9v=true; b.proc_data.curr_pd_pos=1;
 error=-ENOTCONN;
 buck_refresh_pdos(&b);
 assert(!b.pwr_cap.nums && !b.proc_data.is_pd_9v && !b.proc_data.curr_pd_pos && !b.proc_data.pdsuspendsupported);
 error=0;
 incoming.nums=ADAPTER_CAP_MAX_NR+1; assert(!buck_valid_pdos(&incoming));
 incoming.nums=1; incoming.cap[0].max_current=-1; assert(!buck_valid_pdos(&incoming));
 incoming.cap[0].max_current=1000; incoming.cap[0].min_voltage=5000; assert(!buck_valid_pdos(&incoming));
 struct mca_quick_charge_info q={0};
 const int types[]={XM_CHARGER_TYPE_PD,XM_CHARGER_TYPE_PPS,XM_CHARGER_TYPE_PD_VERIFY,XM_CHARGER_TYPE_HVDCP3P5};
 for(unsigned i=0;i<sizeof(types)/sizeof(types[0]);i++) {
  q.proc_data.adp_type=types[i]; error=-ETIMEDOUT;
  assert(mca_quick_charge_req_adp_volt_and_cur(&q)==error);
  error=0; assert(!mca_quick_charge_req_adp_volt_and_cur(&q));
 }
 puts("PASS USB discovery, PD reset, GLink vs CP routing, adapter failures and icon consistency");
}
