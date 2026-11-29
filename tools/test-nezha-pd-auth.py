#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise OS4 batterysecret's USB PD requests against the source provider with modeled GLINK."""
import os
import re
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1] / "drivers/power/supply/mca"
pd = (root / "mca_protocol/protocol_pd/qcom_tcpc/qcom_adsp_pd_protocol.c").read_text()
attr = (root / "mca_strategy/strategy_pd/mca_pd_auth.c").read_text()
header = (root / "include/mca/protocol/protocol_pd_class.h").read_text()


def body(source, name):
    start = re.search(r"^static (?:int|void) " + name + r"\([^;]+?\)\s*\{", source, re.M)
    end = source.index("\n}", start.end()) + 2
    return source[start.start():end] + "\n"


pre = r'''
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
typedef uint8_t u8;
typedef uint32_t u32;
#define IS_ENABLED(x) 1
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x)=(v))
#define spin_lock_irqsave(l,f) do{assert(!*(l));*(l)=1;(f)=0;}while(0)
#define spin_unlock_irqrestore(l,f) do{assert(*(l));*(l)=0;}while(0)
static pthread_mutex_t *take(pthread_mutex_t *m){assert(!pthread_mutex_lock(m));return m;}
static void release(pthread_mutex_t **m){assert(!pthread_mutex_unlock(*m));}
#define guard(m) __attribute__((cleanup(release))) pthread_mutex_t *held=take
#define swab32 __builtin_bswap32
#define memzero_explicit(p,n) memset(p,0,n)
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define pr_info(...) ((void)0)
#define USBPD_UVDM_REQUEST_KEEP_PDO 254
#define ADSP_VDM_REQ_NAK 255
#define ADSP_VDM_REQ_INIT 200
#define PD_AUTH_VDM_CMD_HEX_DATA_LEN 40
#define PAGE_SIZE 4096
#define PD_AUTH_UVDM_AUTH_DATA_LEN 16
#define PD_AUTH_UVDM_AUTH_STR_LEN 128
#define USBPD_UVDM_AUTH_FIRST 4
#define USBPD_UVDM_AUTH_WORDS 4
#define strlcat(d,s,n) strncat(d,s,(n)-strlen(d)-1)
struct adsp_pd_protocol {int state_lock,verify_process,pd_verifed,support_keep_pdo;unsigned state_epoch;
    bool auth_requested,auth_reply_read,verdict_needs_clear,stopping;pthread_mutex_t auth_lock;};
struct usbpd_vdm_data {unsigned ta_version,ta_temp,ta_voltage,reauth;unsigned long s_secert[8];};
static struct adsp_pd_protocol pd={.auth_lock=PTHREAD_MUTEX_INITIALIZER};
static int kstrtouint(const char *s,int base,unsigned *v){
    char *end;unsigned long x=strtoul(s,&end,base);if(!*s||*end)return -EINVAL;*v=x;return 0;}
static int hex_to_bin(char c){if(c>='0'&&c<='9')return c-'0';c=tolower((unsigned char)c);
    return c>='a'&&c<='f'?c-'a'+10:-1;}
static int hex2bin(u8 *dst,const char *src,size_t n){for(size_t i=0;i<n;i++){
    int a=hex_to_bin(src[2*i]),b=hex_to_bin(src[2*i+1]);if(a<0||b<0)return -EINVAL;dst[i]=16*a+b;}return 0;}
static void *memchr_inv(const void *p,int c,size_t n){const u8 *s=p;for(size_t i=0;i<n;i++)if(s[i]!=c)return(void*)(s+i);return NULL;}
'''
qcom = (root / "mca_qcom_sysfs/mca_qcom_sysfs.c").read_text()
qcom_type = qcom[qcom.index("static const char *const power_supply_usb_type_text"):
                 qcom.index("static CLASS_ATTR_RO(real_type)")]
qcom_mock = r"""
struct class;struct class_attribute;
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define ADAPTER_PROTOCOL_BC12 5
static unsigned type_index;static int type_error;
static int protocol_class_get_adapter_type(int which,unsigned *v){assert(which==5);*v=type_index;return type_error;}
"""
ids = pd[pd.index("enum adsp_pd_prop"):pd.index("#define ADSP_VDM_REQ_INIT")]
ids += pd[pd.index("enum nezha_pd_read_prop"):pd.index("struct adsp_pd_protocol {")]
ids += header[header.index("enum uvdm_state"):header.index("struct pd_pdo {")]
transport = r'''
static int state, fail, lose_link, last_prop, last_len;
static u8 last[40];
static int adsp_pd_write_prop(int prop,void *buf,size_t size){
    last_prop=prop;last_len=size;memcpy(last,buf,size);
    if(lose_link==prop)adsp_pd_disconnect(&pd);
    return fail==prop?-EIO:0;
}
static int adsp_pd_read_prop(int prop,void *buf,size_t size){
    if(lose_link==prop)adsp_pd_disconnect(&pd);
    if(fail==prop)return -EIO;
    if(prop==0x21015){assert(size==4);memcpy(buf,&state,4);}
    else if(prop==0x21007){unsigned v[]={0x01020304,0x11121314,0x21222324,0x31323334};assert(size==16);memcpy(buf,v,16);}
    else {assert(size==4);*(unsigned*)buf=1;}
    return 0;
}
static int adsp_pd_read_profile_prop(int old,int board,void *buf,size_t size){return adsp_pd_read_prop(board,buf,size);}
'''
provider = "".join(body(pd, name) for name in (
    "adsp_pd_vdm_bswap4", "adsp_pd_protocol_request_vdm_cmd", "adsp_pd_protocol_get_vdm_cmd",
    "adsp_pd_protocol_set_verify_process", "adsp_pd_set_verdict_locked", "adsp_pd_protocol_set_pd_verifed",
    "nezha_pd_request_vdm", "nezha_pd_get_vdm"))
glue = r'''
static int protocol_class_pd_request_vdm_cmd(int port,int cmd,unsigned *v,unsigned n){
    assert(!port);return nezha_pd_request_vdm(cmd,v,n,&pd);}
static int protocol_class_pd_get_vdm_cmd(int port,int *cmd,struct usbpd_vdm_data *reply){
    assert(!port);return nezha_pd_get_vdm(cmd,reply,&pd);}
'''
test = r'''
#define send(s) strategy_pd_auth_set_vdm_cmd((s),strlen(s),0)
int main(void){
    char text[PAGE_SIZE];const char *challenge="5,00010203101112132021222330313233";
    for (type_index=10;type_index<=12;type_index++){
        assert(real_type_show(NULL,NULL,text)>0&&!strcmp(text,type_index==10?"PD\n":"PD_PPS\n"));}
    type_error=-ENOTCONN;assert(real_type_show(NULL,NULL,text)==-ENOTCONN);
    assert(!send("1,null")&&last_prop==0x21003&&last_len==2&&last[0]==0xe5&&last[1]==0xcc);
    assert(!send("254,null")&&last_prop==0x2100b&&last_len==2);
    assert(send("5,null")==-EINVAL&&send("5,abcd")==-EINVAL&&send("5,qq")==-EINVAL);
    assert(send("6,01000000")==-EACCES&&adsp_pd_protocol_set_pd_verifed(1,&pd)==-EACCES);
    assert(!send("6,00000000")&&last_prop==0x21008);
    assert(!adsp_pd_protocol_set_verify_process(1,&pd)&&last_prop==0x21002&&pd.verify_process);
    fail=0x21002;assert(adsp_pd_protocol_set_verify_process(0,&pd)==-EIO&&pd.verify_process);fail=0;
    state=5;assert(strategy_pd_auth_get_vdm_cmd(text,0)==-ENODATA);
    assert(!send(challenge)&&last_prop==0x21007&&last_len==16);
    assert(!memcmp(last,(u8[]){3,2,1,0,0x13,0x12,0x11,0x10,0x23,0x22,0x21,0x20,0x33,0x32,0x31,0x30},16));
    fail=0x21007;assert(strategy_pd_auth_get_vdm_cmd(text,0)==-EIO&&!pd.auth_reply_read);fail=0;
    assert(strategy_pd_auth_get_vdm_cmd(text,0)>0&&!strcmp(text,"5,01020304111213142122232431323334\n"));
    assert(!send("6,01000000")&&last_prop==0x21008&&last_len==4);
    assert(!adsp_pd_protocol_set_pd_verifed(1,&pd)&&last_prop==0x21013&&pd.pd_verifed&&pd.support_keep_pdo);
    fail=0x21013;assert(send(challenge)==-EIO&&!pd.pd_verifed&&pd.verdict_needs_clear);fail=0;
    assert(!send(challenge)&&!pd.verdict_needs_clear&&!pd.auth_reply_read);
    adsp_pd_disconnect(&pd);assert(!pd.pd_verifed&&!pd.verify_process&&!pd.auth_reply_read);
    assert(adsp_pd_protocol_set_pd_verifed(1,&pd)==-EACCES);
    lose_link=0x21007;assert(send(challenge)==-ENOTCONN&&!pd.auth_requested);lose_link=0;
    assert(!send(challenge));lose_link=0x21015;
    assert(strategy_pd_auth_get_vdm_cmd(text,0)==-ENOTCONN&&!pd.auth_reply_read);lose_link=0;
    assert(!send(challenge)&&strategy_pd_auth_get_vdm_cmd(text,0)>0);
    lose_link=0x21013;assert(adsp_pd_protocol_set_pd_verifed(1,&pd)==-ENOTCONN&&!pd.pd_verifed);lose_link=0;
    assert(!send(challenge)&&strategy_pd_auth_get_vdm_cmd(text,0)>0);
    assert(!send("4,00000000000000000000000000000000")&&!pd.auth_reply_read);
    pd.stopping=true;assert(send(challenge)==-ESHUTDOWN&&strategy_pd_auth_get_vdm_cmd(text,0)==-ESHUTDOWN);
    puts("PASS OS4 PD verifier framing, firmware properties, real-response admission, link loss and teardown");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    f = Path(tmp) / "test.c"
    exe = f.with_suffix("")
    f.write_text(pre + qcom_mock + qcom_type + ids + body(pd, "adsp_pd_disconnect") + transport + provider + glue +
                 body(attr, "strategy_pd_auth_set_vdm_cmd") + body(attr, "strategy_pd_auth_get_vdm_cmd") + test)
    subprocess.run([os.getenv("CC", "cc"), "-pthread", "-O1", "-g", "-fsanitize=address,undefined",
                    str(f), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=30)
