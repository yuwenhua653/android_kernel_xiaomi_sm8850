#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the real vendor GET against simulated CPUCP replies in both builds."""
import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--kernel-root', type=Path, required=True)
parser.add_argument('--source', type=Path)
args = parser.parse_args()
source = args.source or args.kernel_root / 'drivers/firmware/arm_scmi/qcom_scmi_vendor.c'
s = source.read_text()
defs = s[s.index('#define'):s.index('static int qcom_scmi_set_param(')]
begin = s.index('static int qcom_scmi_get_param(')
body = s[begin:s.index('\n}', begin) + 2]
code = r"""
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Myron tests require a little-endian host
#endif
typedef uint64_t u64;
typedef uint32_t u32;
#define IS_ENABLED(n) (n)
#define cpu_to_le32(n) ((u32)(n))
#define GENMASK(h,l) ((UINT64_MAX >> (63 - (h))) & (UINT64_MAX << (l)))
#define pr_err(...) ((void)0)
struct scmi_xfer { struct { void *buf; size_t len; } tx, rx; };
struct scmi_protocol_handle;
struct ops {
    int (*xfer_get_init)(const struct scmi_protocol_handle *, int, size_t, size_t, struct scmi_xfer **);
    int (*do_xfer)(const struct scmi_protocol_handle *, struct scmi_xfer *);
    void (*xfer_put)(const struct scmi_protocol_handle *, struct scmi_xfer *);
};
struct scmi_protocol_handle { const struct ops *xops; };
""" + defs + body + r"""

static struct scmi_xfer req;
static u32 tx[32], reply[32], input[2], param;
static u64 algo;
static int held, error, cases;
static size_t send_len, reply_len;

static int acquire(const struct scmi_protocol_handle *ph, int cmd, size_t len,
                   size_t cap, struct scmi_xfer **out) {
    assert(ph && !held && cmd == 0x11 && len == 16 + send_len && cap == 128);
    *out = &req;
    req.tx.buf = tx;
    req.rx.buf = reply;
    req.rx.len = cap;
    held = 1;
    return 0;
}
static int query(const struct scmi_protocol_handle *ph, struct scmi_xfer *t) {
    assert(ph && held && t == &req);
    assert(!tx[0] && !memcmp(tx + 1, &algo, 8) && tx[3] == param);
    assert(!memcmp(tx + 4, input, send_len));
    req.rx.len = reply_len;
    return error;
}
static void release(const struct scmi_protocol_handle *ph, struct scmi_xfer *t) {
    assert(ph && held && t == &req);
    held = 0;
}
static void check(const char *name, u32 id, size_t txlen, size_t rxlen,
                  size_t actual, int status, int expected) {
    static const struct ops ops = {acquire, query, release};
    const struct scmi_protocol_handle ph = {&ops};
    u32 buf[2], want[2];
    memcpy(buf, input, sizeof(buf));
    memcpy(want, input, sizeof(want));
    if (!expected) memcpy(want, reply, actual);
    algo = 0;
    assert(strlen(name) <= sizeof(algo));
    memcpy(&algo, name, strlen(name));
    param = id;
    send_len = txlen;
    reply_len = actual;
    error = status;
    int ret = qcom_scmi_get_param(&ph, buf, algo, param, txlen, rxlen);
    assert(ret == expected);
    assert(!held && !memcmp(buf, want, sizeof(want)));
    cases++;
}
int main(void) {
    const int short_ret = CONFIG_TARGET_PRODUCT_MYRON ? -EMSGSIZE : 0;
    input[1] = 0xa5a5a5a5;
    for (input[0] = 0; input[0] <= 1; ++input[0]) {
        for (int i = 0; i < 2; i++) {
            reply[0] = i ? 105000 : 95000;
            /* A three-byte copy on top of either cluster ID looks complete. */
            u32 forged = input[0];
            memcpy(&forged, reply, 3);
            assert(forged == reply[0]);
            for (size_t len = 0; len < 4; ++len)
                check("dyntj", 1, 4, 4, len, 0, short_ret);
            check("dyntj", 1, 4, 4, 4, 0, 0);
            check("dyntj", 1, 4, 4, 5, 0, -EMSGSIZE);
            check("dyntj", 1, 4, 4, 0, -EACCES, -EACCES);
            check("dyntj", 1, 4, 4, 0, -ETIMEDOUT, -ETIMEDOUT);
        }
        /* Other algorithms, parameters and buffer shapes preserve their ABI. */
        check("dyntjX", 1, 4, 4, 3, 0, 0);
        check("memlat", 1, 4, 4, 2, 0, 0);
        check("dyntj", 2, 4, 4, 3, 0, 0);
        check("dyntj", 1, 8, 4, 3, 0, 0);
        check("dyntj", 1, 4, 8, 3, 0, 0);
        check("memlat", 1, 4, 4, 5, 0, -EMSGSIZE);
    }
    printf("PASS %d SCMI GET cases (CONFIG_TARGET_PRODUCT_MYRON=%d)\n",
           cases, CONFIG_TARGET_PRODUCT_MYRON);
}
"""
with tempfile.TemporaryDirectory() as td:
    test, binary = Path(td) / 'reply.c', Path(td) / 'reply'
    test.write_text(code)
    for setting in (0, 1):
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-DCONFIG_TARGET_PRODUCT_MYRON=' + str(setting),
                        str(test), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
