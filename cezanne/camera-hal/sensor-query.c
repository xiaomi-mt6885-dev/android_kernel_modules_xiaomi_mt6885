// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the active phone's J10 64-bit ImgSensorDrv enumeration path only. */
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

#define RESOLVE(method, suffix) do { \
	method = dlsym(lib, "_ZN12ImgSensorDrv" suffix); \
	if (!method) { \
		fprintf(stderr, "%s\n", dlerror()); \
		return 2; \
	} \
} while (0)

int main(void)
{
	void *(*instance)(unsigned int);
	int (*init)(void *, unsigned int);
	int (*search)(void *);
	unsigned int (*getid)(void *);
	const char *(*getname)(void *);
	int (*uninit)(void *);
	int ret;

	void *lib = dlopen("/vendor/lib64/libcam.halsensor.so", RTLD_NOW | RTLD_LOCAL);
	if (!lib) {
		fprintf(stderr, "%s\n", dlerror());
		return 2;
	}
	RESOLVE(instance, "11getInstanceE20IMGSENSOR_SENSOR_IDX");
	RESOLVE(init, "4initE20IMGSENSOR_SENSOR_IDX");
	RESOLVE(search, "12searchSensorEv");
	RESOLVE(getid, "5getIDEv");
	RESOLVE(getname, "7getNameEv");
	RESOLVE(uninit, "6uninitEv");
	void *sensor = instance(0);
	if (!sensor || (ret = init(sensor, 0)) != 0) {
		fprintf(stderr, "MAIN init failed, status %d\n", sensor ? ret : -1);
		return 3;
	}
	ret = search(sensor);
	if (ret) {
		fprintf(stderr, "MAIN searchSensor failed, status %d\n", ret);
	} else {
		unsigned int id = getid(sensor);
		const char *name = getname(sensor);

		printf("MAIN searchSensor status=0 id=%04x name=%.32s\n", id, name ? name : "");
		ret = id != 0x0682 || !name || strncmp(name, "imx682sunny_mipi_raw", 32);
	}
	return uninit(sensor) || ret;
}
