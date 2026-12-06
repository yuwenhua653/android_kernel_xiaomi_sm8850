# Host tests of the exact gdsc_toggle_logic function, with mock hardware.
from pathlib import Path as P
import tempfile,re,subprocess as sp,sys
src=P(sys.argv[1] if len(sys.argv)>1 else 'kernel')/'drivers/clk/qcom'
s=(src/'gdsc.c').read_text()
header=(src/'gdsc.h').read_text()
co='\n'.join(re.findall(r'^#define (?:HW_CONTROL_MASK|HW_CTRL_TRIGGER|SKIP_DIS|TIMEOUT_US|VOTABLE)\s+[^\n]+',s+header,re.M))
co+='\n'+s[s.index('enum gdsc_status {'):s.index('};',s.index('enum gdsc_status {'))+2]
fn=s[s.index('static int gdsc_toggle_logic('):s.index('static inline int gdsc_deassert_reset(')]
c=r"""
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#define BIT(n) (1U << (n))
#define WARN(r,...) ((void)r)
#define pr_info_once(...) ((void)0)
""" + co + r"""
struct gdsc { unsigned int flags, gdscr, gds_hw_ctrl; void *rsupply, *regmap, *path; struct { const char *name; } pd; };
static int rd, wr, poll, votes, val, re, pe, se, bw, be, we;
static int icc_set_bw(void *p, int ab, int ib){ assert(ab == 0 && p); if(be)return be; bw=ib; return 0; }
static void clear(void){ rd=wr=poll=votes=val=re=pe=se=bw=be=we=0; }
static int regulator_enable(void *s){ if(se)return se; votes++; return 0; }
static int regulator_disable(void *s){ votes--; return 0; }
static int regmap_read(void *s,unsigned int off,unsigned int *v){rd++;*v=val;return re;}
static int gdsc_update_collapse_bit(struct gdsc *p,bool off){wr++;return we;}
static int gdsc_poll_status(struct gdsc *p,enum gdsc_status st){poll++;return pe;}
static void udelay(int d){}
""" + fn + r"""
int main(void) {
 const unsigned int mdss = SKIP_DIS | HW_CTRL_TRIGGER;
 struct gdsc d = {.flags=mdss, .rsupply=&votes};
 clear();assert(gdsc_toggle_logic(&d,GDSC_ON,0)==0 && rd==1 && wr==1 && poll==1 && votes==1);
 clear();pe=-ETIMEDOUT;assert(gdsc_toggle_logic(&d,GDSC_ON,0)==-ETIMEDOUT && poll==1);
 clear();val=HW_CONTROL_MASK;pe=-ETIMEDOUT;
 assert(gdsc_toggle_logic(&d,GDSC_ON,0)==0 && rd==1 && !wr && !poll && votes==1);
 clear();val=HW_CONTROL_MASK;re=-EIO;
 assert(gdsc_toggle_logic(&d,GDSC_ON,0)==-EIO && rd==1 && !wr && !poll && !votes);
 clear();se=-EACCES;
 assert(gdsc_toggle_logic(&d,GDSC_ON,0)==-EACCES && !rd && !wr && !poll && !votes);
 unsigned int cases[]={0,SKIP_DIS,HW_CTRL_TRIGGER};
 for(int i=0;i<3;i++){
   d.flags=cases[i];clear();val=HW_CONTROL_MASK;
   assert(gdsc_toggle_logic(&d,GDSC_ON,0)==0 && !rd && wr==1 && poll==1 && votes==1);
 }
 clear();votes=1;
 assert(gdsc_toggle_logic(&d,GDSC_OFF,1)==0 && !rd && wr==1 && poll==1 && !votes);
 d.path=&bw;d.flags=0;
 clear();assert(!gdsc_toggle_logic(&d,GDSC_ON,0) && bw==1 && votes==1);
 assert(!gdsc_toggle_logic(&d,GDSC_OFF,1) && !bw && !votes);
 clear();be=-EIO;assert(gdsc_toggle_logic(&d,GDSC_ON,0)==-EIO && !wr && !votes);
 clear();we=-EIO;assert(gdsc_toggle_logic(&d,GDSC_ON,0)==-EIO && !bw && !votes);
 clear();pe=-ETIMEDOUT;assert(gdsc_toggle_logic(&d,GDSC_ON,0)==-ETIMEDOUT && !bw && !votes);
 clear();bw=votes=1;we=-EIO;assert(gdsc_toggle_logic(&d,GDSC_OFF,1)==-EIO && bw && votes);
 puts("PASS display GDSC handoff and camera GDSC power/interconnect votes, failure and rollback.");
}
"""
with tempfile.TemporaryDirectory() as tmp:
 fn=P(tmp)/'gdsc.c';fn.write_text(c)
 sp.run(['cc','-O2','-Wall','-Werror',str(fn),'-o',tmp+'/check'],check=True)
 sp.run([tmp+'/check'],check=True)
