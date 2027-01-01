// SPDX-License-Identifier: GPL-2.0-only
/* Host-only fault injection for the MT6885 v010 data link. */
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GPS_DL_HAS_MCUDL 0
#define GPS_DL_USE_THREADED_IRQ 1
#define IRQF_TRIGGER_RISING 0x00000001
#define IRQF_TRIGGER_HIGH   0x00000004
#define IRQF_ONESHOT        0x00002000
#define IRQF_NO_AUTOEN      0x00080000
#define GDL_LOGE_INI(...) ((void)0)
#define GDL_LOGW_INI(...) ((void)0)
#define GDL_LOGD_INI(...) ((void)0)
#define GDL_LOGI_INI(...) ((void)0)
typedef int (*irq_handler_t)(int, void *);
#include "irq-types.h"
_Static_assert(GPS_DL_IRQ_NUM == 7, "MT6885 requires 7 IRQs");

static struct gps_each_irq line[7];
static const char *const names[] = {
    "gps_da0", "gps_nd0", "gps_mb0", "gps_da1", "gps_nd1", "gps_mb1", "gps_dma"
};
static int request_fail, wake_fail, requests, wakes, active, disables, frees;
static bool armed[7];

#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "FAIL request=%d wake=%d active=%d line %d: %s\n", \
            request_fail, wake_fail, active, __LINE__, #cond); \
    exit(EXIT_FAILURE); \
} } while (0)

static int gps_dl_linux_irq_index_to_id(enum gps_dl_irq_index_enum i)
{
    CHECK((unsigned int)i < 7);
    return 101 + 3 * i;
}

static int handler(int id, void *data)
{
    (void)id;
    (void)data;
    return 1;
}

static int request_threaded_irq(int id, irq_handler_t top, irq_handler_t thread,
                                unsigned long flags, const char *name, void *data)
{
    const int i = requests++;

    CHECK(i < 7 && i == active && i == wakes && !frees);
    CHECK(id == gps_dl_linux_irq_index_to_id(i) && data == &line[i]);
    CHECK(!top && thread == handler && !strcmp(name, names[i]));
    CHECK((flags & (IRQF_NO_AUTOEN | IRQF_ONESHOT | IRQF_TRIGGER_HIGH)) ==
          (IRQF_NO_AUTOEN | IRQF_ONESHOT | IRQF_TRIGGER_HIGH));
    if (i == request_fail)
        return -EBUSY;
    active++;
    return 0;
}

static int enable_irq_wake(int id)
{
    const int i = wakes++;

    CHECK(i < 7 && i == active - 1 && !armed[i] && !frees);
    CHECK(id == gps_dl_linux_irq_index_to_id(i));
    if (i == wake_fail)
        return -EINVAL;
    armed[i] = true;
    return 0;
}

static int disable_irq_wake(int id)
{
    const int i = active - 1;

    CHECK(i >= 0 && id == gps_dl_linux_irq_index_to_id(i) && armed[i]);
    armed[i] = false;
    disables++;
    return 0;
}

static void free_irq(int id, void *data)
{
    const int i = active - 1;

    CHECK(i >= 0 && id == gps_dl_linux_irq_index_to_id(i));
    CHECK(data == &line[i] && !armed[i]);
    active--;
    frees++;
}

int gps_dl_linux_irqs_unregister(struct gps_each_irq *, int);
#include "irq-functions.h"

static void run(int req, int wake)
{
    const int acquired = req < 0 ? 7 : req;

    request_fail = req;
    wake_fail = wake;
    requests = wakes = active = disables = frees = 0;
    memset(line, 0, sizeof(line));
    for (int i = 0; i < 7; i++) {
        line[i].cfg.index = i;
        line[i].cfg.isr = (void *)handler;
        line[i].cfg.name = names[i];
        line[i].cfg.trig_type = GPS_DL_IRQ_TRIG_LEVEL_HIGH;
    }
    int rc = gps_dl_linux_irqs_register(line, 7);
    CHECK(rc == (req < 0 ? 0 : -EBUSY));
    CHECK(requests == acquired + (req >= 0) && wakes == acquired);
    if (req < 0) {
        CHECK(active == 7 && !frees && !disables);
        for (int i = 0; i < 7; i++) {
            CHECK(line[i].register_done);
            CHECK(line[i].reg_irq_id == gps_dl_linux_irq_index_to_id(i));
            CHECK(line[i].wake_enabled == (i != wake));
        }
        CHECK(!gps_dl_linux_irqs_unregister(line, 7));
    }
    CHECK(!active && frees == acquired && disables == acquired - (wake >= 0));
    for (int i = 0; i < 7; i++) {
        CHECK(!line[i].register_done && !line[i].reg_irq_id);
        CHECK(!line[i].wake_enabled && !armed[i]);
    }
    /* A later teardown following rollback or unload must be a no-op. */
    CHECK(!gps_dl_linux_irqs_unregister(line, 7));
    CHECK(!active && frees == acquired && disables == acquired - (wake >= 0));
}

int main(void)
{
    run(-1, -1);
    for (int i = 0; i < 7; i++) {
        run(i, -1);
        run(-1, i);
        for (int j = 0; j < i; j++)
            run(i, j);
    }
    puts("PASS GPS IRQ: 1 success, 7 request failures, 7 wake failures, 21 mixed failures");
    return 0;
}
