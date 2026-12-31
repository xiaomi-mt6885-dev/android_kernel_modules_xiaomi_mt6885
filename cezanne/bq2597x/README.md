# J10 charge pump status

Run bash cezanne/bq2597x/build.sh from the module checkout with the
adjacent stock tree. Set BQ_DTB to a merged board DTB and run
bash cezanne/bq2597x/test.sh for the board and simulated register checks.

Load j10-bq2597x.ko on demand after I2C9 probes. Read
/sys/module/j10_bq2597x/parameters/status and unload j10_bq2597x.
The monitor only queries an unbound client and uses live status registers.
It does not switch on the pump or change any protection thresholds.

J10 067 and 069 both reported standalone BQ25968, ID 0x16, adapter
and battery present, charge_en=0, int_stat=0x06 and fault_stat=0x00
on a PC port. This validates the read path only.
