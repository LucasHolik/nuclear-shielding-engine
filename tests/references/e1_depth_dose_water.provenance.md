# e1_depth_dose_water.txt

Depth-dose curve of a 1 MeV electron pencil beam into a liquid-water
phantom (30 slabs x 0.2 mm), computed by THIS engine at Phase 7 stage E1
(straight-line CSDA, `electron_f_max = 0.05`, `energy_cutoff = 1 keV`,
committed `electron.bin`). Columns: cell-front depth (cm), mean energy
deposit per history (MeV).

This is **our own E1 output recorded as a baseline**, not published-data
truth: at E1 the depth-dose *shape* is deliberately wrong (straight lines
overshoot the true penetration depth, no straggling, radiative loss smeared
locally — the docs section 7.7 staging errors). The E1 test asserts only
the exact totals and the monotone-rise/zero-tail sanity, and pins the shape
so stages E3 (multiple scattering) and E4 (straggling) can show their A/B
improvements against it.

Regenerate (after an intentional physics or data change) by running the
test suite with `NSE_WRITE_REFERENCES=1` and committing the rewritten file:

    NSE_WRITE_REFERENCES=1 build/tests/nse_tests "[electron][committed]"
