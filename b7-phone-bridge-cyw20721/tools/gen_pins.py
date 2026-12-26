"""Writes firmware/src/chip/pins.h from the circuit, so that board and program always use the same pins."""
import os
from design import *
R=os.path.dirname(os.path.abspath(__file__))+'/../firmware/src/chip/pins.h'
n={v:k for k,v in U1N.items() if k in PORT}; o=['/* Made by tools/gen_pins.py from the circuit. Do not edit. */','#ifndef PINS_H','#define PINS_H']
use={'KEY':'button to ground, needs the pull-up of the chip','RING_DET':'low pulses while the telephone rings','BAT_SENSE':'battery voltage / 2','USB_5V':'high = USB 5 V present','LED':'high = light on','HOOK':'high = take the line','VA':'supply of the voice amplifier U5','VC':'supply of the caller number amplifier U9','CHG':'low = charge the battery; input = do not charge','PCM_CLK':'voice converter U2','PCM_SYNC':'','PCM_OUT':'voice to U2','PCM_IN':'voice from U2','SCL':'control of U2','SDA':'','LOG_TX':'log output, 115200 baud'}
for s,t in use.items(): o.append(f"#define PIN_{s:<10} WICED_P{int(PORT[n[s]][1:]):02d}"+(f"      /* pin {n[s]}: {t} */" if t else f"      /* pin {n[s]} */"))
o.append(f"#define ADC_BATTERY    ADC_INPUT_{PORT[n['BAT_SENSE']]}"); o.append('#endif'); open(R,'w').write('\n'.join(o)+'\n'); print('pins.h:',len(use),'signals')
