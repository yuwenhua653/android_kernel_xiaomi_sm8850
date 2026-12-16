#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run Myron's real dyntj marshalling + SCMI routines against a mock transport."""
from pathlib import Path
import argparse, re, subprocess as sp, tempfile

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("--kernel-root", type=Path, required=True)
ap.add_argument("--source", type=Path)
args = ap.parse_args()
root = args.kernel_root
scmi = root / "drivers/firmware/arm_scmi"
driver = (args.source or root / "drivers/thermal/qcom/qti_dynamic_hw_trip.c").read_text()
vendor = (scmi / "qcom_scmi_vendor.c").read_text()
common = (scmi / "common.h").read_text()
header = (root / "include/linux/qcom_scmi_vendor.h").read_text()

def block(s, begin, end):
    i = s.index(begin)
    return s[i:s.index(end, i+len(begin))]

def function(s, name):
    m = re.search(r'^static int '+name+r'\(',s,re.M)
    if not m: raise ValueError(name)
    return s[m.start():s.index('\n}',m.end())+2]+'\n'

code = r"""
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
struct delayed_work { int opaque; };
#undef errno
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "requires little-endian host"
#endif
typedef uint64_t u64;
typedef uint32_t u32;
#define ARRAY_SIZE(x) ((int)(sizeof(x)/sizeof(*(x))))
#define THERMAL_NAME_LENGTH 24
#define IS_ENABLED(x) (x)
#define CONFIG_TARGET_PRODUCT_MYRON 1
#define __packed __attribute__((packed))
#define dev_err(...) ((void)0)
#define pr_err(...) ((void)0)
#define GENMASK(h,l) ((UINT64_MAX >> (63-(h))) & (UINT64_MAX << (l)))
#define cpu_to_le32(n) ((u32)(n))
static void strscpy(char *out,const char *in,size_t cap) {
    assert(strlen(in)+1<=cap);
    memcpy(out,in,strlen(in)+1);
}
struct scmi_xfer {
    struct { void *buf; size_t len; } tx,rx;
};
struct xops;
struct scmi_protocol_handle {const struct xops *xops;};
struct xops {
    int (*xfer_get_init)(const struct scmi_protocol_handle *,int,size_t,size_t,struct scmi_xfer **);
    int (*do_xfer)(const struct scmi_protocol_handle *,struct scmi_xfer *);
    void (*xfer_put)(const struct scmi_protocol_handle *,struct scmi_xfer *);
};
""" + block(common,'enum scmi_error_codes {','#define MSG_ID_MASK') + block(header,'struct qcom_scmi_vendor_ops {','\n#endif') + block(vendor,'#define\tEXTENDED_MSG_ID','static int qcom_scmi_set_param(') + function(vendor,'qcom_scmi_set_param') + function(vendor,'qcom_scmi_get_param') + block(driver,'#define DYN_TJ_SCMI_ALGO_STR','static int qcom_scmi_vp_set_trip_temp') + function(driver,'qcom_scmi_vp_set_trip_temp') + function(driver,'qcom_scmi_vp_get_trip_temp') + r"""
static u32 tx[32],rx[32],expected;
static struct scmi_xfer req;
static int held,msgid,sets,gets,error,replylen;
static int acquire(const struct scmi_protocol_handle *h,int id,size_t size,size_t cap,struct scmi_xfer **out) {
    assert(h && !held);
    assert((id==0x10 && size==24) || (id==0x11 && size==20));
    assert(cap==128);
    held=1;msgid=id;*out=&req;
    memset(tx,0xaa,sizeof(tx));req.tx.buf=tx;req.tx.len=size;
    req.rx.buf=rx;req.rx.len=cap;
    return 0;
}
static int query(const struct scmi_protocol_handle *h,struct scmi_xfer *x) {
    assert(h && held && x==&req);
    assert(tx[0]==0 && !memcmp(tx+1,"dyntj\0\0\0",8) && tx[3]==1);
    assert(tx[4]==expected);
    if(msgid==0x10){assert(tx[5]==95000);sets++;}
    else{assert(tx[5]==0xaaaaaaaa);gets++; rx[0]=expected?105000:95000; req.rx.len=replylen;}
    return scmi_to_linux_errno(error);
}
static void release(const struct scmi_protocol_handle *h,struct scmi_xfer *x){
    assert(h && held && x==&req);held=0;
}
int main(void) {
    const struct xops op={acquire,query,release};
    struct scmi_protocol_handle ph={&op};
    const struct qcom_scmi_vendor_ops vp={.set_param=qcom_scmi_set_param,.get_param=qcom_scmi_get_param};
    struct dyn_hw_trip d={.ph=&ph,.ops=&vp};
    assert(SCMI_ERR_ACCESS==-3 && scmi_to_linux_errno(SCMI_ERR_ACCESS)==-EACCES);
    for(expected=0;expected<2;expected++){
        d.cluster_id=expected;
        int value=-777;
        error=expected?SCMI_ERR_ACCESS:0;
        assert(qcom_scmi_vp_set_trip_temp(&d,95000)==(expected?-EACCES:0));
        assert(!held);
        error=0;replylen=4;
        assert(!qcom_scmi_vp_get_trip_temp(&d,&value));
        assert(!held && value==(expected?105000:95000));
        error=SCMI_ERR_ACCESS;value=-777;
        assert(qcom_scmi_vp_get_trip_temp(&d,&value)==-EACCES && value==-777 && !held);
        error=0;replylen=8;
        assert(qcom_scmi_vp_get_trip_temp(&d,&value)==-EMSGSIZE && value==-777 && !held);
    }
    assert(sets==2 && gets==6);
    printf("PASS dyntj CPUCP SCMI payload, cluster 0/1, -EACCES, GET errors and xfer lifetime (%d simulated exchanges)\n",sets+gets);
}
"""
with tempfile.TemporaryDirectory() as work:
    f=Path(work)/'test.c'
    exe=Path(work)/'test'
    f.write_text(code)
    sp.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all',str(f),'-o',str(exe)],check=True)
    sp.run([str(exe)],check=True)
