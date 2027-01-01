// SPDX-License-Identifier: GPL-2.0-only
/* 6.5 second Android NDK event probe. Run with the adb shell identity. */
#include <android/looper.h>
#include <android/sensor.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
	int type, axes, handle, enabled, samples, changes, bad, nonzero;
	int64_t last;
	float v[6];
	uint64_t steps;
	const ASensor *s;
} state;

static int64_t ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Compare complete vectors, including the scalar or bias where applicable. */
static int axes(int type)
{
	switch (type) {
	case ASENSOR_TYPE_ACCELEROMETER:
	case ASENSOR_TYPE_MAGNETIC_FIELD:
	case 3: /* legacy orientation */
	case ASENSOR_TYPE_GYROSCOPE:
	case ASENSOR_TYPE_GRAVITY:
	case ASENSOR_TYPE_LINEAR_ACCELERATION:
		return 3;
	case ASENSOR_TYPE_ROTATION_VECTOR:
	case ASENSOR_TYPE_GAME_ROTATION_VECTOR:
	case ASENSOR_TYPE_GEOMAGNETIC_ROTATION_VECTOR:
		return 4;
	case ASENSOR_TYPE_MAGNETIC_FIELD_UNCALIBRATED:
	case ASENSOR_TYPE_GYROSCOPE_UNCALIBRATED:
	case ASENSOR_TYPE_ACCELEROMETER_UNCALIBRATED:
		return 6;
	default:
		return 0;
	}
}

int main(int argc, char **argv)
{
	/* Keep the six physical channels first for comparison with 081. */
	static const int types[] = {1, 2, 4, 5, 8, 33171055, 3, 9, 10, 11, 15, 20,
				    14, 16, 35, 19, 27, 33171027};
	int scan = argc == 2 && !strcmp(argv[1], "--all");
	if (argc > 2 || (argc == 2 && !scan && strcmp(argv[1], "--extended"))) {
		fprintf(stderr, "usage: %s [--extended|--all]\n", argv[0]);
		return 1;
	}
	ASensorManager *mgr = ASensorManager_getInstanceForPackage("com.android.shell");
	ALooper *looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
	if (!mgr || !looper)
		return 2;
	ASensorList all;
	int n = ASensorManager_getSensorList(mgr, &all), ok = 1;
	if (n <= 0)
		return 2;
	printf("framework list=%d\n", n);
	int count = argc == 1 ? 6 : (scan ? n : (int)(sizeof(types) / sizeof(types[0])));
	state *st = calloc(count, sizeof(*st));
	if (!st)
		return 3;
	ASensorEventQueue *q = ASensorManager_createEventQueue(mgr, looper, 1, NULL, NULL);
	if (!q) {
		free(st);
		return 3;
	}
	for (int i = 0; i < count; i++) {
		state *p = st + i;
		if (scan) {
			/* Step detector and its wake-up variant have different handles. */
			p->s = all[i];
			p->type = ASensor_getType(p->s);
		} else {
			p->type = types[i];
			for (int j = 0; j < n; j++)
				if (ASensor_getType(all[j]) == p->type) {
					p->s = all[j];
					break;
				}
		}
		p->axes = axes(p->type);
		if (!p->s) {
			printf("missing type=%d\n", p->type);
			ok = 0;
			continue;
		}
		p->handle = ASensor_getHandle(p->s);
		int r = ASensorEventQueue_registerSensor(q, p->s, p->axes ? 20000 : 100000, 0);
		printf("type=%d handle=%d sensor=%s vendor=%s enable=%d\n", p->type, p->handle,
		       ASensor_getName(p->s), ASensor_getVendor(p->s), r);
		p->enabled = r == 0;
		if (r)
			ok = 0;
	}
	int64_t end = ms() + 6500;
	while (ms() < end) {
		int ret = ALooper_pollOnce(100, NULL, NULL, NULL);
		if (ret == ALOOPER_POLL_ERROR) {
			ok = 0;
			break;
		}
		ASensorEvent e[64];
		ssize_t m;
		while ((m = ASensorEventQueue_getEvents(q, e, 64)) > 0) {
			for (int j = 0; j < m; j++)
				for (int i = 0; i < count; i++) {
					state *p = st + i;
					if (p->type != e[j].type || p->handle != e[j].sensor)
						continue;
					if (e[j].timestamp <= p->last)
						p->bad++;
					p->last = e[j].timestamp;
					if (p->type == ASENSOR_TYPE_STEP_COUNTER) {
						uint64_t v = e[j].u64.step_counter;
						p->changes += p->samples && p->steps != v;
						p->nonzero += v != 0;
						p->steps = v;
					} else {
						int axes = p->axes ? p->axes : 1;
						size_t len = axes * sizeof(float);
						int nz = 0;
						if (p->samples && memcmp(p->v, e[j].data, len))
							p->changes++;
						memcpy(p->v, e[j].data, len);
						for (int k = 0; k < axes; k++) {
							if (!isfinite(p->v[k]))
								ok = 0;
							nz |= p->v[k] != 0;
						}
						p->nonzero += nz;
					}
					p->samples++;
				}
		}
	}
	for (int i = 0; i < count; i++) {
		state *p = st + i;
		int r = p->enabled ? ASensorEventQueue_disableSensor(q, p->s) : -1;
		printf("type=%d handle=%d samples=%d changes=%d nonzero=%d time_errors=%d ",
		       p->type, p->handle, p->samples, p->changes, p->nonzero, p->bad);
		if (p->type == ASENSOR_TYPE_STEP_COUNTER)
			printf("steps=%" PRIu64, p->steps);
		else
			printf("last=%.3f/%.3f/%.3f/%.3f", p->v[0], p->v[1], p->v[2], p->v[3]);
		printf(" disable=%d\n", r);
		if ((p->axes && (p->samples < 16 || !p->changes || p->bad)) || r)
			ok = 0;
	}
	ASensorManager_destroyEventQueue(mgr, q);
	free(st);
	return ok ? 0 : 4;
}
