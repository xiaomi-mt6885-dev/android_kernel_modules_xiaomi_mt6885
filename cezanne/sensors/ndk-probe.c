// SPDX-License-Identifier: GPL-2.0-only
/* 6.5 second Android NDK event probe. Run with the adb shell identity. */
#include <android/looper.h>
#include <android/sensor.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct {
	int type, handle, enabled, samples, changes, bad, nonzero;
	int64_t last;
	float v[3];
	const ASensor *s;
} state;

static int64_t ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

int main(void)
{
	state st[] = {{.type = 1}, {.type = 2}, {.type = 4},
		      {.type = 5}, {.type = 8}, {.type = 33171055}};
	ASensorManager *mgr = ASensorManager_getInstanceForPackage("com.android.shell");
	ALooper *looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
	if (!mgr || !looper)
		return 2;
	ASensorEventQueue *q = ASensorManager_createEventQueue(mgr, looper, 1, NULL, NULL);
	if (!q)
		return 3;
	ASensorList all;
	int n = ASensorManager_getSensorList(mgr, &all), ok = 1;
	printf("framework list=%d\n", n);
	for (int i = 0; i < 6; i++) {
		state *p = st + i;
		for (int j = 0; j < n; j++)
			if (ASensor_getType(all[j]) == p->type) {
				p->s = all[j];
				break;
			}
		if (!p->s) {
			printf("missing type=%d\n", p->type);
			if (i < 3)
				ok = 0;
			continue;
		}
		p->handle = ASensor_getHandle(p->s);
		int r = ASensorEventQueue_registerSensor(q, p->s, i < 3 ? 20000 : 100000, 0);
		printf("type=%d handle=%d sensor=%s vendor=%s enable=%d\n", p->type, p->handle,
		       ASensor_getName(p->s), ASensor_getVendor(p->s), r);
		p->enabled = r == 0;
	}
	int64_t end = ms() + 6500;
	while (ms() < end) {
		int ret = ALooper_pollOnce(100, NULL, NULL, NULL);
		if (ret == ALOOPER_POLL_ERROR)
			break;
		ASensorEvent e[64];
		ssize_t m;
		while ((m = ASensorEventQueue_getEvents(q, e, 64)) > 0) {
			for (int j = 0; j < m; j++)
				for (int i = 0; i < 6; i++) {
					state *p = st + i;
					if (p->type != e[j].type || p->handle != e[j].sensor)
						continue;
					size_t len = (i < 3 ? 3 : 1) * sizeof(float);
					if (p->samples && memcmp(p->v, e[j].data, len))
						p->changes++;
					if (e[j].timestamp <= p->last)
						p->bad++;
					p->last = e[j].timestamp;
					memcpy(p->v, e[j].data, len);
					if (p->v[0] != 0 || p->v[1] != 0 || p->v[2] != 0)
						p->nonzero++;
					p->samples++;
				}
		}
	}
	for (int i = 0; i < 6; i++) {
		state *p = st + i;
		int r = p->enabled ? ASensorEventQueue_disableSensor(q, p->s) : -1;
		printf("type=%d samples=%d changes=%d nonzero=%d time_errors=%d "
		       "last=%.3f/%.3f/%.3f disable=%d\n",
		       p->type, p->samples, p->changes, p->nonzero, p->bad, p->v[0], p->v[1],
		       p->v[2], r);
		if (i < 3 && (p->samples < 16 || !p->changes || p->bad || r))
			ok = 0;
	}
	ASensorManager_destroyEventQueue(mgr, q);
	return ok ? 0 : 4;
}
