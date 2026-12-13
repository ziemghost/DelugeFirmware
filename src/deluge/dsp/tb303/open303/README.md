# Open303 (modified)

Open303 by Robin Schmidt, https://github.com/RobinSchmidt/Open303 (commit 313bf0d), MIT licence: see
LICENSE.txt. Only the DSP files the synth voice needs are included.

This is a modified version, made for the Deluge's community firmware (deluge::dsp::tb303, see ../tb303.cpp).
Changes, each marked with a "Deluge port" comment:

- rosic_Open303: no sequencer, note list, noteOn() or allNotesOff(): the Deluge's voices and legato mode do the
  note handling, through public triggerNote / slideToNote / releaseNote taking frequencies. The saw and square
  wavetables are shared by all voices and passed to the constructor. setDecay() also acts on a decaying note. The
  internal wavetable setters (tanh shaper, square phase shift) are gone, since they'd re-render the shared tables.
- rosic_EllipticQuarterBandFilter: tick(), the state update without the output, for the oversampled samples whose
  output is discarded.
- rosic_MipMappedWaveTable: fixed two out-of-bounds accesses (initPrototypeTable, getValueLinear), and a 16 kB
  stack array made static; both temporary tables in SDRAM.
- GlobalFunctions: wrapped in namespace rosic (its log2, exp2 and round clash with the C library's).
- GlobalDefinitions: EXPOFDBL / EXPOFFLT read the exponent through memcpy, with fixed-width types.
- Line endings converted to LF.
