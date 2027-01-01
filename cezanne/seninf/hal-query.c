// SPDX-License-Identifier: GPL-2.0-only
/* J10 libcam.halsensor.so, active phone's ARM64 HAL. No image capture. */
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>

#define LOOKUP(fn, name) do { \
	fn = dlsym(lib, name); \
	if (!fn) { fprintf(stderr, "%s\n", dlerror()); return 2; } \
} while (0)

/* J10 MAIN SET_DRIVER. Query the cached real hardware ID separately
 * from the Xiaomi role label returned by HalSensorList. This read-only
 * descriptor interface is specific to the manual j10_camera_enum.
 */
static int check_main(void)
{
	struct {
		uint32_t id;
		char name[32];
		uint32_t reserved;
		uint64_t callback;
	} info = {};
	uint32_t len = sizeof(info);
	struct {
		uint32_t index, feature;
		uint64_t payload, length;
	} req = { 0, 3107, (uintptr_t)&info, (uintptr_t)&len };
	static const char expected[32] = "imx682sunny_mipi_raw";
	int fd, rc;

	_Static_assert(sizeof(info) == 48 && sizeof(req) == 24, "J10 arm64");
	fd = open("/dev/kd_camera_hw", O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		perror("open MAIN");
		return 1;
	}
	rc = ioctl(fd, 0xc018690f, &req);
	if (rc < 0)
		perror("MAIN SET_DRIVER");
	if (close(fd) || rc)
		return 1;
	printf("MAIN raw id=%04x driver=%.32s\n", info.id, info.name);
	return info.id != 0x0682 || len != sizeof(info) ||
	       memcmp(info.name, expected, sizeof(expected)) ||
	       info.reserved || info.callback;
}

#define LOGICAL "5NSCam20HalLogicalDeviceList"
#define MAIN_ROLE "SENSOR_DRVNAME_XIAOMI_back_main"

/* First discovery step used by the J10 2.6 provider. Run it in this
 * process only. Do not instantiate or register a provider or device.
 */
static int logical(void)
{
	void *(*get)(void);
	unsigned int (*search)(void *), (*devices)(const void *), (*sensors)(const void *);
	unsigned int (*vid)(const void *, unsigned int);
	bool (*hidden)(const void *, unsigned int);
	const char *(*driver)(const void *, unsigned int);
	void *lib = dlopen("/vendor/lib64/libmtkcam.logicalmodule.so",
			   RTLD_NOW | RTLD_LOCAL);
	if (!lib) {
		fprintf(stderr, "%s\n", dlerror());
		return 2;
	}
	LOOKUP(get, "_ZN5NSCam21IHalLogicalDeviceList3getEv");
	LOOKUP(search, "_ZN" LOGICAL "13searchDevicesEv");
	LOOKUP(devices, "_ZNK" LOGICAL "20queryNumberOfDevicesEv");
	LOOKUP(sensors, "_ZNK" LOGICAL "20queryNumberOfSensorsEv");
	LOOKUP(driver, "_ZNK" LOGICAL "15queryDriverNameEj");
	LOOKUP(vid, "_ZNK" LOGICAL "20getVirtualInstanceIdEj");
	LOOKUP(hidden, "_ZNK" LOGICAL "14isCameraHiddenEj");
	void *obj = get();
	if (!obj)
		return 2;
	unsigned int found = search(obj);
	unsigned int total = devices(obj);
	unsigned int physical = sensors(obj);

	printf("HalLogicalDeviceList searchDevices=%u devices=%u sensors=%u\n",
	       found, total, physical);
	if (!found || found != total || physical != 1)
		return 1;
	const char *name = driver(obj, 0);

	printf("HalLogicalDeviceList[0]=%.64s vid=%u hidden=%d\n",
	       name ? name : "", vid(obj, 0), hidden(obj, 0));
	return !name || strcmp(name, MAIN_ROLE);
}

#define HAL_LIST "5NSCam11NSHalSensor13HalSensorList"
int main(int argc, char **argv)
{
	void *(*get)(void);
	int (*init)(void *), (*uninit)(void *);
	unsigned int (*search)(void *), (*count)(const void *);
	const char *(*driver)(const void *, unsigned int);
	void *lib, *object;
	int ret;

	if (argc != 2 || (strcmp(argv[1], "seninf") && strcmp(argv[1], "search") &&
			  strcmp(argv[1], "logical"))) {
		fprintf(stderr, "usage: j10-sen-hal seninf|search|logical\n");
		return 2;
	}
	if (access("/sys/module/j10_sen_enum", F_OK))
		return 2;
	/* The vendor module factory can block if its providers are absent. */
	alarm(12);
	lib = dlopen("/vendor/lib64/libcam.halsensor.so", RTLD_NOW | RTLD_LOCAL);
	if (!lib) {
		fprintf(stderr, "%s\n", dlerror());
		return 2;
	}
	if (!strcmp(argv[1], "seninf")) {
		LOOKUP(get, "_ZN9SeninfDrv11getInstanceEv");
		LOOKUP(init, "_ZN12SeninfDrvImp4initEv");
		LOOKUP(uninit, "_ZN12SeninfDrvImp6uninitEv");
		object = get();
		if (!object)
			return 2;
		ret = init(object);
		printf("SeninfDrv init=%d\n", ret);
		if (ret)
			return 1;
		ret = uninit(object);
		printf("SeninfDrv uninit=%d\n", ret);
		return ret != 0;
	}
	if (access("/sys/module/j10_camera_enum", F_OK))
		return 2;
	if (check_main())
		return 1;
	if (!strcmp(argv[1], "logical"))
		return logical();
	LOOKUP(get, "_ZN" HAL_LIST "9singletonEv");
	LOOKUP(search, "_ZN" HAL_LIST "13searchSensorsEv");
	LOOKUP(count, "_ZNK" HAL_LIST "20queryNumberOfSensorsEv");
	LOOKUP(driver, "_ZNK" HAL_LIST "15queryDriverNameEj");
	object = get();
	if (!object)
		return 2;
	/* The stock search updates both persist.vendor.camera.mi.module
	 * properties. See HAL.md before invoking it on a device.
	 */
	unsigned int found = search(object);
	unsigned int total = count(object);

	printf("HalSensorList searchSensors=%u queryNumberOfSensors=%u\n", found, total);
	if (found != 1 || total != 1)
		return 1;
	const char *name = driver(object, 0);

	printf("HalSensorList[0]=%.64s\n", name ? name : "");
	return !name || strcmp(name, MAIN_ROLE);
}
