#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(realpath -e "$1")
tmp=$(mktemp -d)
trap 'rm -f "$tmp/host.c" "$tmp/test"; rmdir "$tmp"' EXIT
cd "$src"
{
cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#undef static_assert
#define static_assert(e) _Static_assert((e), #e)
#define FM_INVALID_CHAN_NOISE_REDUCING 0
struct fm_lock { int refs; };
struct fm_timer { int refs; };
struct fm_link_event { void *ln_event; };
struct fm_trace_fifo_t { int dummy; };
static int target, step, live;
static void *take(void) {
    if (++step == target) return NULL;
    ++live;
    return calloc(1,32);
}
static void drop(void *x) { if (x) { --live; free(x); } }
#define fm_zalloc(n) take()
#define fm_free(x) drop(x)
#define fm_flag_event_create(n) take()
#define fm_flag_event_get(x) assert(x)
#define fm_flag_event_put(x) drop(x)
#define fm_trace_fifo_create(n) take()
#define fm_trace_fifo_release(x) drop(x)
#define WCN_DBG(...) ((void)0)
#define fm_lock_create(n) ((void)(n), take())
#define fm_timer_create(n) take()
#define fm_lock_get(x) ((x)->refs++)
#define fm_timer_get(x) ((x)->refs++)
#define fm_lock_put(x) do { assert((x)->refs == 1); drop(x); } while (0)
#define fm_timer_put(x) fm_lock_put(x)
static struct fm_lock *fm_ops_lock, *fm_read_lock, *fm_rds_cnt, *fm_rxtx_lock, *fm_rtc_mutex;
static struct fm_timer *fm_timer_sys;
static struct { struct fm_lock *tx_lock, *own_lock; } fm_wcn_ops;
int fm_link_release(void);
int fm_env_destroy(void);
C
sed -n '/^static struct fm_link_event \*link_event;/,/^signed int fm_link_release(void)/p; /^signed int fm_link_release(void)/,/^}/ { /^signed int fm_link_release(void)/!p; }' core/fm_link.c
sed -n '/^static struct fm_lock \*\* const env_locks/,/^signed int fm_env_destroy(void)/p; /^signed int fm_env_destroy(void)/,/^}/ { /^signed int fm_env_destroy(void)/!p; }' core/fm_main.c
cat <<'C'
typedef unsigned int u32;
struct device_node { u32 host, family, conn; };
struct device { struct device_node *of_node; };
struct platform_device { struct device dev; };
static int g_fm, board = 1, irq = 380, fail, stages;
static int of_machine_is_compatible(const char *s) { return board && !strcmp(s,"xiaomi,cezanne"); }
static int of_property_read_u32(struct device_node *n, const char *key, u32 *value) {
    if (!strcmp(key,"host-id")) *value=n->host;
    else if (!strcmp(key,"family-id")) *value=n->family;
    else if (!strcmp(key,"conn-id")) *value=n->conn;
    else return -EINVAL;
    return 0;
}
static int platform_get_irq(struct platform_device *p, int idx) { assert(p && !idx); return irq; }
static int fm_register_plat(struct device *d, u32 h, u32 f, u32 c) {
    assert(d && h==0x6885 && f==h && c==0x2001 && !stages);
    ++stages; return fail==1 ? -ENOMEM : 0;
}
static int fm_register_irq(struct device *d, int n) {
    assert(d && n==irq && stages==1); ++stages; return fail==2 ? -EBUSY : 0;
}
static int fm_mod_init(int n) { assert(!n && stages==2); ++stages; return fail==3 ? -EIO : 0; }
C
sed -n '/^static int mt_fm_probe(/,/^}/p' core/fm_module.c
cat <<'C'
int main(void) {
    struct device_node n={0x6885,0x6885,0x2001};
    struct platform_device p={{&n}};
    for (target=1;target<=13;target++) {
        step=0;
        if (target<=12) assert(fm_env_setup()<0 && step==target);
        else { assert(!fm_env_setup() && live==12); fm_env_destroy(); }
        assert(!live && !link_event && !cmd_fifo && !evt_fifo);
    }
    board=0; assert(mt_fm_probe(&p)==-ENODEV); board=1;
    p.dev.of_node=NULL; assert(mt_fm_probe(&p)==-ENODEV); p.dev.of_node=&n;
    n.family++; assert(mt_fm_probe(&p)==-ENODEV); n.family--;
    n.host++; assert(mt_fm_probe(&p)==-ENODEV); n.host--;
    n.conn++; assert(mt_fm_probe(&p)==-ENODEV); n.conn--;
    g_fm=1; assert(mt_fm_probe(&p)==-EBUSY); g_fm=0;
    irq=-517; assert(mt_fm_probe(&p)==-517);
    irq=0; assert(mt_fm_probe(&p)==-EINVAL); irq=380;
    assert(!stages);
    for (fail=0;fail<4;fail++) {
        int expected[]={0,-ENOMEM,-EBUSY,-EIO};
        stages=0;
        assert(mt_fm_probe(&p)==expected[fail]);
        assert(stages==(fail?fail:3));
    }
    puts("PASS J10 FM 12 allocation rollbacks, probe gating, errors and success");
}
C
} > "$tmp/host.c"
CC_BIN=$(printenv CC || echo cc)
"$CC_BIN" -std=gnu11 -Wall -Werror -fsanitize=undefined,address -fno-omit-frame-pointer -no-pie "$tmp/host.c" -o "$tmp/test"
"$tmp/test"
