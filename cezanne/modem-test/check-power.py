# SPDX-License-Identifier: GPL-2.0-only
"""Check MD1 power sequencing with a mock regmap."""

from common import ECCCI, ROOT, extract, options, run_test, source


def main():
    args = options(__doc__)
    provider = source(ROOT / "cezanne/md-power.c")
    platform = source(ECCCI / "fsm/md_sys1_platform.c")
    code = extract(provider, "static const struct md_protect",
                   "static struct generic_pm_domain md_domain")
    code += extract(platform, "static int j10_md_check_power(",
                    "static int md_cd_power_off(struct ccci_modem *md, unsigned int timeout)")
    run_test("power", code, args)


if __name__ == "__main__":
    main()
