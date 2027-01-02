# SPDX-License-Identifier: GPL-2.0-only
"""Check MD1 power sequencing with a mock regmap."""

from common import ECCCI, ROOT, extract, function, options, run_test, source


def main():
    args = options(__doc__)
    provider = source(ROOT / "cezanne/md-power.c")
    platform = source(ECCCI / "fsm/md_sys1_platform.c")
    code = extract(provider, "static const struct md_protect",
                   "static struct generic_pm_domain md_domain")
    code += extract(platform, "static int j10_md_check_power(",
                    "static int md_cd_power_off(struct ccci_modem *md, unsigned int timeout)")
    run_test("power", code, args)

    rails = extract(platform, "struct ccci_md_regulator {",
                    "static struct ccci_clk_node clk_table")
    rails += function(platform, "static int j10_md_supplies(")
    run_test("restore", rails, args)


if __name__ == "__main__":
    main()
