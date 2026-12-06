# Compile the actual module retry wrapper with a simulated MDT loader.
from pathlib import Path as P
import tempfile,sys,subprocess as sp
p=P(sys.argv[1] if len(sys.argv)>1 else 'modules')/'qcom/opensource/graphics-kernel/kgsl_util.c'
src=p.read_text()
fn=src[src.index('#define GPU_PASID 13'):src.index('int kgsl_zap_shader_load(')]
assert src.index('ret = kgsl_zap_load_mdt(')<src.index('ret = qcom_scm_pas_auth_and_reset(')
c=r"""
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define dev_info(...) ((void)0)
#define MYRON_KGSL 1
typedef unsigned long phys_addr_t;
struct firmware { int dummy; };
struct device { int dummy; };
static int data[3], calls, delay;
static int qcom_mdt_load(struct device *d, const struct firmware *f,const char *s, int id, void *m,phys_addr_t p,size_t n,void *arg){
 assert(id==13 && calls<3); return data[calls++];
}
static void msleep(int n){ delay+=n; }
""" + fn + r"""
static void test(const char *n,int a,int b,int c,int result,int count,int ms){
 calls=delay=0;data[0]=a;data[1]=b;data[2]=c;
 assert(kgsl_zap_load_mdt(NULL,NULL,n,NULL,0,0)==result);
 assert(calls==count && delay==ms);
}
int main(void){
 const char *n="gen80200_zap.mbn";
 test(n,0,-1,-1,0,1,0);
 test(n,-ENOMEM,0,-1,0,2,40);
 test(n,-ENOMEM,-ENOMEM,0,0,3,120);
 test(n,-ENOMEM,-ENOMEM,-ENOMEM,-ENOMEM,3,120);
 test(n,-ENOMEM,-EACCES,0,-EACCES,2,40);
 test(n,-EBADMSG,0,0,-EBADMSG,1,0);
 test("other.mbn",-ENOMEM,0,0,-ENOMEM,1,0);
 puts("kgsl_zap_load_mdt: seven host cases passed with mocked MDT return values.");
}
"""
with tempfile.TemporaryDirectory() as tmp:
 f=P(tmp)/'zap.c';f.write_text(c)
 sp.run(['cc','-O2','-Wall','-Werror',str(f),'-o',tmp+'/check'],check=True)
 sp.run([tmp+'/check'],check=True)
