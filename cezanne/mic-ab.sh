#!/system/bin/sh
# Run on an idle J10. Report sample count, L/R nonzero counts and L/R energy.
set -e
[ "$(getprop ro.product.device)" = cezanne ]
tinymix MISO0_MUX | grep '>UL1_CH1'
tinymix MISO1_MUX | grep '>UL1_CH2'
f=/data/local/tmp/cez-ab-$$.wav
l="UL1_CH1 ADDA_UL_CH1"
r="UL1_CH2 ADDA_UL_CH2"
for c in "$l" "$r"; do tinymix "$c"|grep Off; done
for c in ADC_L_Mux ADC_R_Mux;do tinymix "$c"|grep '>Idle ';done
for c in PGA_L_Mux PGA_R_Mux;do tinymix "$c"|grep '>None ';done
trap 'set +e; tinymix "$l" 0; tinymix "$r" 0; for c in ADC_L_Mux ADC_R_Mux PGA_L_Mux PGA_R_Mux; do tinymix "$c" 0; done; rm -f "$f"' EXIT
tinymix "$l" 1; tinymix "$r" 1
for i in 0 1;do
if [ "$i" = 1 ];then
tinymix ADC_L_Mux 'Left Preamplifier'; tinymix ADC_R_Mux 'Right Preamplifier'; tinymix PGA_L_Mux AIN0; tinymix PGA_R_Mux AIN2
fi
tinycap "$f" -D 0 -d 10 -r 48000 -b 16 -c 2 -T 1
od -An -v -t d2 -j 44 "$f" | awk '{for(i=1;i<=NF;i++){k=n++%2;if($i!=0) nz[k]++; q[k]+=$i*$i}}END{print n,nz[0]+0,nz[1]+0,q[0]+0,q[1]+0}'
done
