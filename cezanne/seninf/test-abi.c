// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "j10-sen-abi.h"

/* Keep each node paired with its own module presence check. */
#ifdef J10_IDLE
#define SEN_MODULE_PATH "/sys/module/j10_sen_idle"
#define SEN_DEVICE_PATH "/dev/j10-seninf"
#else
#define SEN_MODULE_PATH "/sys/module/j10_sen_enum"
#define SEN_DEVICE_PATH "/dev/seninf"
#endif

#ifndef DEVICE_TEST
enum { SEN };
struct sen {
	unsigned int regs[1024], writes, fail;
};

static unsigned int rd(struct sen *s, int block, unsigned int reg)
{
	assert(block == SEN);
	assert(reg == SEN_MUX_EN || reg == SEN_MUX_AUX || reg == SEN_MUX_AUX2);
	return s->regs[reg / 4];
}

static void wr(struct sen *s, int block, unsigned int reg, unsigned int val)
{
	assert(block == SEN && reg == SEN_MUX_EN && s->writes < 13);
	assert((s->regs[reg / 4] ^ val) == (1u << s->writes));
	assert(!(val & (1u << s->writes)));
	if (++s->writes != s->fail)
		s->regs[reg / 4] = val;
}

#include "j10-sen-mux.h"

static void test_mux(void)
{
	unsigned int page[1024] = {}, i, j;
	const unsigned int offsets[] = { SEN_MUX_EN, SEN_MUX_AUX, SEN_MUX_AUX2 };
	struct sen s = {};

	s.regs[SEN_MUX_EN / 4] = SEN_MUX_RESET;
	for (i = 0; i < 3; i++) {
		for (j = 0; j < 32; j++) {
			s.regs[offsets[i] / 4] ^= 1u << j;
			assert(sen_mux_init(&s, page) == -EBUSY && !s.writes);
			s.regs[offsets[i] / 4] ^= 1u << j;
		}
	}
	for (i = 1; i <= 13; i++) {
		s.writes = 0;
		s.fail = i;
		s.regs[SEN_MUX_EN / 4] = SEN_MUX_RESET;
		assert(sen_mux_init(&s, page) == -EIO && s.writes == i);
	}
	s.writes = s.fail = 0;
	s.regs[SEN_MUX_EN / 4] = SEN_MUX_RESET;
	assert(!sen_mux_init(&s, page) && s.writes == 13);
	assert(page[SEN_MUX_EN / 4] == 0xe000);
	assert(!memcmp(page, s.regs, sizeof(page)));
	puts("SENINF MUX passed: 96 unexpected states, 13 write failures, readback e000");
}

int main(void)
{
	struct sen_mclk m = { .on = 1, .mhz = 24 };
	unsigned int offset, pages, count = 0;

#ifdef J10_IDLE
	assert(!strcmp(SEN_MODULE_PATH, "/sys/module/j10_sen_idle"));
	assert(!strcmp(SEN_DEVICE_PATH, "/dev/j10-seninf"));
#else
	assert(!strcmp(SEN_MODULE_PATH, "/sys/module/j10_sen_enum"));
	assert(!strcmp(SEN_DEVICE_PATH, "/dev/seninf"));
#endif
	puts("SENINF check targets " SEN_MODULE_PATH " and " SEN_DEVICE_PATH);
	test_mux();
	assert(SEN_RANGES == 0xc0187328 && SEN_SET_MCLK == 0xc00c733c);
	assert(SEN_FREQS == 0xc02c7364 && SEN_CUR_FREQ == 0xc0047369);
	for (offset = 0; offset < 1u << 20; offset++) {
		for (pages = 0; pages <= 17; pages++) {
			enum sen_window w = sen_window_id(offset, pages * 4096);

			if (offset == 0x1a004 && pages == 8)
				assert(w == WINDOW_MUX);
			else if (offset == 0x11c80 && pages == 16)
				assert(w == WINDOW_ANA);
			else
				assert(w == WINDOW_INVALID);
			count += w != WINDOW_INVALID;
		}
	}
	assert(count == 2);
	assert(!sen_window_id(0x10001a004ul, 32768));
	assert(!sen_window_id(0x1a004, 0x100008000ul));
	assert(!sen_check_tg(&m, 0xff71ffff));
	m.on = 0;
	assert(!sen_check_tg(&m, 0x00010000));
	m.on = 2;
	assert(sen_check_tg(&m, 0x00010000) == -EINVAL);
	m.on = 1;
	for (offset = 0; offset < 256; offset++) {
		m.tg = offset;
		assert(!sen_check_tg(&m, 0x00010000) == (offset == 0));
		m.tg = 0;
		m.mhz = offset;
		assert(!sen_check_tg(&m, 0x00010000) == (offset == 24));
		m.mhz = 24;
		assert(!sen_check_tg(&m, offset << 16) == ((offset & 0x87) == 1));
	}
	puts("SENINF ABI passed: two allowed window sizes/offsets, TG1 24 MHz only");
	return 0;
}
#else
/* Run only with the matching module loaded, never on 4.14. */
#define CHECK(call) do { if (!(call)) { \
	fprintf(stderr, "%s: %s\n", #call, strerror(errno)); return 1; \
} } while (0)
/* Expand the path before CHECK stringifies it for diagnostics. */
#define CHECK_MODULE(path) CHECK(!access(path, F_OK))

int main(void)
{
	struct sen_ranges r;
	struct sen_freqs f;
	struct sen_mclk m = { .on = 1, .mhz = 24 };
	volatile unsigned int *mux;
	unsigned int mhz = 0;
	void *phy;
	int fd;

	CHECK_MODULE(SEN_MODULE_PATH);
	fd = open(SEN_DEVICE_PATH, O_RDWR | O_CLOEXEC);
	CHECK(fd >= 0);
	CHECK(!ioctl(fd, SEN_RANGES, &r));
	CHECK(!memcmp(&r, &sen_abi, sizeof(r)));
	mux = mmap(NULL, r.digital_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, r.digital);
	CHECK(mux != MAP_FAILED);
	phy = mmap(NULL, r.analog_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, r.analog);
	CHECK(phy != MAP_FAILED);
	CHECK(!ioctl(fd, SEN_FREQS, &f) && f.count == 1 && f.mhz[0] == 624);
	CHECK(!ioctl(fd, SEN_CUR_FREQ, &mhz) && mhz == f.mhz[0]);
	CHECK(!ioctl(fd, SEN_SET_MCLK, &m));
	m.on = 0;
	CHECK(!ioctl(fd, SEN_SET_MCLK, &m));
	printf("SENINF mux=%08x/%08x/%08x CAM=%uMHz TG1=%uMHz\n",
	       mux[SEN_MUX_EN / 4], mux[SEN_MUX_AUX / 4],
	       mux[SEN_MUX_AUX2 / 4], mhz, m.mhz);
	CHECK(mux[SEN_MUX_EN / 4] == 0xe000);
	CHECK(!mux[SEN_MUX_AUX / 4] && !mux[SEN_MUX_AUX2 / 4]);
	CHECK(!munmap(phy, r.analog_len));
	CHECK(!munmap((void *)mux, r.digital_len));
	CHECK(!close(fd));
	return 0;
}
#endif
