# Example scenarios

`.nse` scenario files - the complete textual description of a run (geometry,
materials, source, physics switches, variance reduction, tallies, seed, history
count). The format is specified in [`docs/scenario_format.md`](../docs/scenario_format.md).

| file       | what it is                                                                                                                                                                     |
| ---------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `cask.nse` | Storage cask scenario: a Cf-252 Watt neutron source in the cavity of six nested shells, kerma coupling, importance splitting outward to a detector shell, neutron and secondary-photon spectra folded to ambient dose. |

`cask.nse` is the project's **reference scenario**, and there is exactly one.
It is what the unit tests build their cask from, what `nse_cli run` runs in CI,
and what the app opens at startup - so a change here is a change to what all
three do, and the tests will say so.

```sh
nse_cli validate examples/cask.nse           # semantic check, no run
nse_cli print    examples/cask.nse           # canonical re-emit (idempotent)
nse_cli run      examples/cask.nse --histories 500 --csv out/
```

The committed file is in **canonical form**: fixed section order, fixed key
order, every key present, doubles at full precision, and no trailing
whitespace on any line: an empty value is written `key =`, so that nothing
which strips trailing spaces (an editor, `git apply --whitespace=fix`) can
break the byte comparison. `nse_cli print` reproduces the file byte for byte,
which is what CI checks - so hand-edits are fine, but run `print` over the
result before committing.
