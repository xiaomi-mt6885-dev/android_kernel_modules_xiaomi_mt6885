# SPDX-License-Identifier: GPL-2.0-only
"""Run with the merged J10 DTB. Only the DT parser and upload wait use mocks."""
import subprocess as sp
from pathlib import Path
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
src=(root / 'kernel_device_modules-6.12/drivers/input/misc/aw8697_haptic/aw8697.c').read_text()
dt=sys.argv[1]
def get(node, prop, kind='u'):
    return sp.check_output(['fdtget','-t',kind,dt,node,prop],text=True).strip()
def part(start, stop, since=0):
    pos=src.index(start,since)
    return src[pos:src.index(stop,pos)]
node='/i2c7@11D03000/aw8697_haptic@5a'
assert 'xiaomi,cezanne' in get('/','compatible','s').split()
assert get(node,'compatible','s')=='awinic,aw8697_haptic'
assert get(node,'status','s') in ('ok','okay')
children=sp.check_output(['fdtget','-l',dt,node],text=True).split()
rows = [(int(get(node+'/'+n,'mtk,effect-id')),int(get(node+'/'+n,'mtk,wf-play-rate-us'))) for n in children]
assert len(rows)==int(get(node,'vib_effect_id_boundary'))==10
assert sorted(rows)==[(i,28000 if i==4 else 20000) for i in range(10)]
print('verified DT:',rows,flush=True)
positions=part('tmp = of_get_available_child_count(np);','effect->vmax_mv = config->vmax_mv;',src.index('int aw8697_parse_dt('))
wait=part('mutex_lock(&aw8697->lock);','if (aw8697->effect_type == FF_CONSTANT)',src.index('int aw8697_haptics_upload_effect('))
source=r'''
#include <assert.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32;
struct wave { int id; unsigned play_rate_us; };
struct aw_data {
    struct { unsigned effect_id_boundary; } info;
    int effects_count, lock, exit_in_rtp_loop;
    struct wave *predefined;
};
static struct wave dt[10] = { ENTRIES };
static int missing, puts_seen, interrupted;
#define of_get_available_child_count(np) 10
#define dev_err_probe(dev,err,msg) (err)
#define devm_kcalloc(dev, n, sz, gfp) calloc(n,sz)
#define for_each_available_child_of_node(np,p) for ((p)=dt; (p)<dt+10; ++(p))
#define of_property_read_u32(p,k,v) (missing ? -ENOENT : (*(v)=(p)->id,0))
#define of_node_put(p) (++puts_seen)
#define aw_info(...) ((void)0)
static int parse(struct aw_data *aw8697, bool j10)
{
    struct wave *effect, *child_node;
    int rc, tmp, i = 0, j;
    INDEXING
        effect->play_rate_us=child_node->play_rate_us;
    }
    return 0;
}
#define atomic_read(p) (*(p))
#define mutex_lock(p) assert((*p)++==0)
#define mutex_unlock(p) assert(--(*p)==0)
#define wait_event_interruptible(queue,cond) (interrupted ? -EINTR : (aw8697->exit_in_rtp_loop=0, assert(cond), 0))
static int lock_for_upload(struct aw_data *aw8697)
{
    int ret;
    WAITCODE
    assert(aw8697->lock==1);
    mutex_unlock(&aw8697->lock);
    return 0;
}
static void verify(bool j10,int n,int expect)
{
    struct aw_data a={.info.effect_id_boundary=n};
    puts_seen=0;
    assert(parse(&a,j10)==expect);
    if (!expect) {
        for (int i=0;i<10;i++) {
            assert(a.predefined[i].id==(j10 ? i : dt[i].id));
            assert(a.predefined[i].play_rate_us==(j10 ? (i==4 ? 28000 : 20000) : dt[i].play_rate_us));
        }
    } else assert(puts_seen==(n==10));
    free(a.predefined);
}
int main(void)
{
    struct aw_data a={0};
    verify(1,10,0); verify(0,10,0);
    for (int i=0;i<5;i++) {
        struct wave t=dt[i];dt[i]=dt[9-i];dt[9-i]=t;
    }
    verify(1,10,0); verify(0,9,0); verify(1,9,-EINVAL);
    missing=1;verify(1,10,-EINVAL);missing=0;
    dt[0].id=dt[1].id;verify(1,10,-EINVAL);verify(0,10,0);
    dt[1].id=10;verify(1,10,-EINVAL);
    dt[1].id=-1;verify(1,10,-EINVAL);
    assert(!lock_for_upload(&a) && !a.lock);
    a.exit_in_rtp_loop=1; assert(!lock_for_upload(&a) && !a.lock);
    a.exit_in_rtp_loop=1; interrupted=1;
    assert(lock_for_upload(&a)==-EINTR && !a.lock);
    puts("PASS J10 forward/reverse, ID validation, other boards, normal and interrupted lock");
}
'''.replace('ENTRIES',','.join('{%d,%d}'%r for r in rows)).replace('INDEXING',positions).replace('WAITCODE',wait)
with tempfile.TemporaryDirectory() as tmp:
    out = Path(tmp)
    (out/'harness.c').write_text(source)
    for cc in ('gcc','clang'):
        print(cc, flush=True)
        sp.run([cc,'-O2','-Wall','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all',str(out/'harness.c'),'-o',str(out/'check')],check=True)
        sp.run([str(out/'check')],check=True)
