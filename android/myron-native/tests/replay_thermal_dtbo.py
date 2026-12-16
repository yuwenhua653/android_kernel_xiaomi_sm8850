#!/usr/bin/env python3
"""Host-only input DTBO replay through native MCA table parsers, stores and voters."""
import argparse, os, subprocess, struct, sys, tempfile
from pathlib import Path
here=Path(__file__).resolve().parent
a=argparse.ArgumentParser()
a.add_argument('--dtbo',type=Path,required=True)
a.add_argument('--zig',type=Path)
a.add_argument('--kernel-root',type=Path,default=here.parents[2])
def require(ok, message):
    if not ok:
        raise ValueError(message)


def fdt(data):
    require(len(data) >= 40, 'Truncated FDT header')
    h = struct.unpack_from('>10I', data)
    require(h[0] == 0xd00dfeed and 40 <= h[1] <= len(data), 'Invalid FDT header')
    require(h[2] + h[9] <= h[1] and h[3] + h[8] <= h[1], 'Invalid FDT bounds')
    pos, end = h[2], h[2] + h[9]
    strings = data[h[3]:h[3] + h[8]]
    nodes, stack = {}, []
    while pos + 4 <= end:
        token = struct.unpack_from('>I', data, pos)[0]
        pos += 4
        if token == 1:
            stop = data.index(b'\0', pos, end)
            stack.append(data[pos:stop].decode())
            pos = (stop + 4) & ~3
            path = '/'.join(stack) or '/'
            require(path not in nodes, 'Duplicate FDT node')
            nodes[path] = {}
        elif token == 2:
            require(bool(stack), 'Unbalanced FDT')
            stack.pop()
        elif token == 3:
            require(bool(stack) and pos + 8 <= end, 'Invalid FDT property')
            length, offset = struct.unpack_from('>2I', data, pos)
            pos += 8
            require(pos + length <= end and offset < len(strings), 'FDT property out of bounds')
            name = strings[offset:strings.index(b'\0', offset)].decode()
            props = nodes['/'.join(stack) or '/']
            require(name not in props, 'Duplicate FDT property')
            props[name] = data[pos:pos + length]
            pos = (pos + length + 3) & ~3
        elif token == 4:
            continue
        elif token == 9:
            require(not stack and '/' in nodes, 'Incomplete FDT')
            return nodes
        else:
            raise ValueError('Unknown FDT token')
    raise ValueError('Missing FDT end token')



p=a.parse_args()
dt=p.dtbo.read_bytes()
magic,total,hdr,entry_count_size,num,first=struct.unpack_from('>6I',dt)
assert magic==0xd7b7ab1e and num==1 and total<=len(dt)
size,offset=struct.unpack_from('>2I',dt,first)
nodes=fdt(dt[offset:offset+size])
def node(compatible):
    [n]=[n for n in nodes.values() if n.get('compatible')==compatible+b'\0']
    assert n.get('status',b'ok\0') in (b'ok\0',b'okay\0')
    return n
tc=node(b'mca_charger_thermal')
node(b'mca,qcom_sysfs')
assert tc['support_wireless']==b'\0\0\0\1' and 'support-base-flip' not in tc
assert 'xiaomi,wireless-thermal-columns' not in tc
arrays=''
for key in ('wired_thermal','wireless_thermal'):
    arr=struct.unpack('>150I',tc[key])
    arrays+='static const int '+key+'[]={'+','.join(map(str,arr))+'};\n'
    print(key,len(arr)//10,'levels at 10 columns, mA',min(arr),'to',max(arr),flush=True)
suite=p.kernel_root/'android/myron-native/tests/test_charger_thermal_levels.py'
sys.argv=[str(suite),'--kernel-root',str(p.kernel_root)]
scope={'__name__':'host_dt_replay'}
exec(compile(suite.read_text().split('with tempfile.TemporaryDirectory() as tmp:')[0],str(suite),'exec'),scope)
fn=lambda name:scope['function'](scope['s'],name)
code=scope['code'].split('int main(int argc, char **argv) {')[0]
code=code.replace('static void mca_charger_thermal_update_chg_curr(struct mca_thermal_info *p) { }',fn('mca_charger_thermal_update_chg_curr'))
code+=arrays+r'''
typedef uint32_t u32;
#define mca_log_debug(...) ((void)0)
#define ARRAY_SIZE(x) (sizeof(x)/sizeof(*(x)))
struct device_node { int dummy; };
static int of_find_property(struct device_node *n,const char *k,void *p) { return 0; }
static int of_property_count_u32_elems(struct device_node *n,const char *k) { return -EINVAL; }
static int of_property_read_u32(struct device_node *n,const char *k,u32 *val) { return -EINVAL; }
static int mca_parse_dts_u32_count(struct device_node *n,const char *k,int count,int width) {
 assert(width==10 && count>=15); return 150;
}
static int mca_parse_dts_u32_array(struct device_node *n,const char *k,int *out,int len) {
 assert(len==150);
 const int *data=!strcmp(k,"wired_thermal")?wired_thermal:wireless_thermal;
 memcpy(out,data,len*sizeof(int));return 0;
}
'''
code+=fn('mca_wireless_charger_thermal_parse_data')+'\n'+fn('mca_charger_thermal_parse_data')+r'''
int main(void) {
 struct device_node dt={0};char buf[PAGE_SIZE];int checks=0;
 reset(0);
 g_wlscharger_thermal_info=&info;
 info.wireless_car_column=false;
 assert(!mca_charger_thermal_parse_data("wired_thermal",&dt,info.wired_thermal_data,&info.wired_ctrl_info.max_level));
 assert(!mca_wireless_charger_thermal_parse_data("wireless_thermal",&dt,info.wireless_thermal_data,&info.wireless_ctrl_info.max_level));
 assert(info.wired_ctrl_info.max_level==15 && info.wireless_ctrl_info.max_level==15);
 for(int limit=0;limit<=15;limit++) {
  int len=snprintf(buf,sizeof(buf),"%d",limit);
  assert(!mca_charger_thermal_set_cur_level(&cdev,limit));
  assert(wls_quick_chg_control_limit_store(NULL,NULL,buf,len)==len);
  attribute.sysfs_attr_name=MCA_THERMAL_WIRELESS_CTRL_LIMIT;
  int ordinary=15-limit;
  len=snprintf(buf,sizeof(buf),"%d",ordinary);
  assert(mca_charger_thermal_sysfs_store(&dev,&attr,buf,len)==len);
  for(int i=0;i<10;i++) {
   int wanted=limit ? wired_thermal[(limit-1)*10+i] : 0;
   assert(wired[i].enabled==(wanted>0) && wired[i].value==wanted);
   checks++;
  }
  for(int super=0;super<2;super++) {
   assert(!mca_charger_thermal_wls_super_sts_callback(&info,super));
   int selected=super ? limit : ordinary;
   for(int i=0;i<10;i++) {
    int wanted=selected ? wireless_thermal[(selected-1)*10+i] : 0;
    assert(wireless[i].enabled==(wanted>0) && wireless[i].value==wanted);
    checks++;
   }
   assert(!wireless[10].enabled);
  }
 }
 assert(!mca_charger_thermal_set_cur_level(&cdev,0));
 attribute.sysfs_attr_name=MCA_THERMAL_WIRED_CHG_CURR;
 info.wired_ctrl_info.sic_init_fcc=6300;
 assert(mca_charger_thermal_sysfs_store(&dev,&attr,"22000000",8)==8);
 assert(info.wired_ctrl_info.sic_chg_curr==22000 && info.wired_ctrl_info.chg_curr==6300);
 assert(mca_charger_thermal_sysfs_show(&dev,&attr,buf)==8 && !strcmp(buf,"6300000\n"));
 assert(mca_charger_thermal_sysfs_store(&dev,&attr,"2250000",7)==7);
 assert(info.wired_ctrl_info.sic_chg_curr==2250 && info.wired_ctrl_info.chg_curr==2250);
 assert(mca_charger_thermal_sysfs_show(&dev,&attr,buf)==8 && !strcmp(buf,"2250000\n"));
 printf("PASS %d input DTBO voting checks for battery, wireless_charge, wls_limit, plus 2 SIC/FCC current caps\n",checks);
 checks=0;
 for(int initial=0;initial<2;initial++) for(int limit=1;limit<=15;limit++) {
  reset(0);g_wlscharger_thermal_info=&info;
  info.wireless_car_column=false;
  info.smartchg_data.wls_super_sts=initial;
  assert(!mca_wireless_charger_thermal_parse_data("wireless_thermal",&dt,info.wireless_thermal_data,&info.wireless_ctrl_info.max_level));
  attribute.sysfs_attr_name=initial ? MCA_THERMAL_WIRELESS_QUICK_CHG_CTRL_LIMIT : MCA_THERMAL_WIRELESS_CTRL_LIMIT;
  int len=snprintf(buf,sizeof(buf),"%03d\n",limit);
  assert(mca_charger_thermal_sysfs_store(&dev,&attr,buf,len)==len);
  assert(!mca_charger_thermal_wls_super_sts_callback(&info,!initial));
  assert(logged_level==limit && logged_source==initial && logged_quick==!initial);
  for(int i=0;i<10;i++){
   int wanted=wireless_thermal[(limit-1)*10+i];
   assert(wireless[i].enabled==(wanted>0) && wireless[i].value==wanted);
   checks++;
  }
  if(!initial) assert(wls_quick_chg_control_limit_store(NULL,NULL,"0",1)==1);
  else {
   attribute.sysfs_attr_name=MCA_THERMAL_WIRELESS_CTRL_LIMIT;
   assert(mca_charger_thermal_sysfs_store(&dev,&attr,"0",1)==1);
  }
  for(int i=0;i<10;i++)assert(!wireless[i].enabled);
  assert(!mca_charger_thermal_wls_super_sts_callback(&info,initial));
  for(int i=0;i<10;i++)assert(wireless[i].value==wireless_thermal[(limit-1)*10+i]);
 }
 assert(checks==300);
 printf("PASS %d input DTBO wireless first-switch checks, explicit zero and return\n",checks);
}
'''
with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    c=tmp/'replay.c'
    c.write_text(code,encoding='utf8')
    exe=tmp/('replay.exe' if os.name=='nt' else 'replay')
    cc=['cc','-fsanitize=undefined','-fno-sanitize-recover=undefined']
    if p.zig:
        os.environ.update(TMPDIR=str(tmp),TEMP=str(tmp),TMP=str(tmp),ZIG_GLOBAL_CACHE_DIR=str(tmp/'zg'),ZIG_LOCAL_CACHE_DIR=str(tmp/'zl'))
        cc=[str(p.zig),'cc','-fno-sanitize=undefined']
    subprocess.run(cc+['-std=gnu11','-Wall','-Wextra','-Werror','-Wno-sign-compare','-Wno-unused-function','-Wno-unused-parameter',str(c),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)

