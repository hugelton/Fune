#!/bin/sh
# A/B WAVs for the effects (area A): fx_ab.sh BUILD DIR
M=$1/kreisel_fx_meas; D=$2; mkdir -p "$D"
FX_NAME=dly_time_move FX_MOVE=0 FX_TO=20 $M wav "$D" DLY 40 60 0
FX_NAME=dly_default $M wav "$D" DLY 25 50 0
FX_NAME=rev_default $M wav "$D" REV 50 50 50
FX_NAME=rev_big $M wav "$D" REV 92 88 48
FX_NAME=rev_size_move FX_MOVE=0 $M wav "$D" REV 0 70 50
FX_NAME=dist_default $M wav "$D" DIST 50 50 50
FX_NAME=dist_e7 FX_HIGH=1 $M wav "$D" DIST 50 100 50
FX_NAME=fuzz_e7 FX_HIGH=1 $M wav "$D" FUZZ 50 50 50
FX_NAME=fuzz_default $M wav "$D" FUZZ 50 50 50
FX_NAME=dist_drive_move FX_MOVE=0 $M wav "$D" DIST 0 50 50
FX_NAME=cho_depth_move FX_MOVE=2 $M wav "$D" CHO 50 50 0
FX_NAME=trem_depth_move FX_MOVE=1 $M wav "$D" TREMOLO 70 0 0
FX_NAME=wobble_default $M wav "$D" WOBBLE 50 50 0
FX_NAME=wobble_depth_move FX_MOVE=1 $M wav "$D" WOBBLE 50 0 0
FX_NAME=crush_dwn_move FX_MOVE=1 $M wav "$D" CRUSH 30 0 50
FX_NAME=crush_default $M wav "$D" CRUSH 50 50 50
