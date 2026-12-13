# Drum synth engine (community fork)

Holding **KIT** while in a kit clip opens the **Drum engine** menu. Pick **Stock** for a normal new kit, or a
machine to load a new kit of its synthesized voices, in the row order and with the row names of the factory kit for that machine:

| Machine | Rows (bottom to top) |
|---------|----------------------|
| TR-808  | KICK SNARE HATC HATO MARACA RIM CLAV CLAP CRAS COWB TOML TOMM TOMH CONL CONM CONH |
| TR-909  | KICK SNAR HATC HATO RIDE CRAS CLAP RIM TOML TOMM TOMH |
| CR-78   | KICK SNARE HATC HATO CLAV TAMB CRAS RIM COWB META CONL CONM CONH GUIR |

The TR-909's hats, ride and crash were ROM samples on the real machine, so those four rows play the factory
samples (`SAMPLES/DRUMS/...909...`). If those files are missing from the card, "SAMPLES MISSING" is shown and
the rows stay silent.

The CR-78 has a single hi-hat circuit: HATC and HATO are that circuit with a short and a long decay.

Rows can be rearranged, saved and loaded like any kit row. Velocity drives each machine's accent.

In a drum machine kit, a short press of **KIT** (or **SHIFT** + **KIT**) does nothing except show
"CUSTOM ENGINE", so the kit can't be swapped by accident. Hold **KIT** to open the menu.

## Gold knobs

Each voice's panel controls are on the second-to-last gold knob mode (upper knob = first control, lower knob
= second). A third control (909 BD Attack, 909 SD Snappy, CR-78 SD Snappy, CR-78 guiro Rate) is on the upper
knob of the last mode. The controls are ordinary params: they can be automated and recorded. On the 909 and
CR-78 the knobs and the row's pitch also act on a drum that is already sounding, as on the hardware.

## Credits

- TR-808: Mutable Instruments Plaits' analog drum models (MIT), adapted.
- TR-909: **9W9 by A Thousand Details - https://github.com/athousanddetails/schwung-9W9**
  Used in modified form (see `src/deluge/dsp/drum_synth/machine_tr909.cpp`): only its voice circuit models
  are included, driven one voice per kit row. This is not the original 9W9 and is not made or endorsed by
  A Thousand Details. GPL-3.0 with the additional terms in `src/deluge/dsp/drum_synth/w9/NOTICE`.
- CR-78: **CW-78 - https://github.com/charlesvestal/schwung-cw-78** (GPL-3.0), used in modified form (see
  `src/deluge/dsp/drum_synth/machine_cr78.cpp`): only its voice circuit models are included.
