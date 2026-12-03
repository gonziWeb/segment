#!/usr/bin/env python3
"""SLOOPBOX: JIANT FM's eng_animal.c -> src/eng_animal_sloop.c (SLOOP's engine fields, two helpers from JIANT).
usage: tools/port_animal.py third_party/jiant/eng_animal.c src/eng_animal_sloop.c"""
import sys
src = open(sys.argv[1]).read()
s = src.replace('TAG(FX)', '0').replace('noise_inc(', 'animal_noise_inc(')
s = s.replace("    .knob = {P_E1, P_E4, P_E5, P_E3},\n    .keep = 0x33,                /* the resonators, the formants, the tone poles */\n",
              "    .macro = {P_E1, P_E4, P_E5, P_E3},\n    .fil_page = -1,\n    .color = 0x5D0Bu,\n")
hdr = open(sys.argv[2]).read().split('/* SPDX-License-Identifier: GPL-3.0-only\n * Copyright')[0]
open(sys.argv[2], 'w').write(hdr + s)
