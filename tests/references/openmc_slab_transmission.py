#!/usr/bin/env python3
# OpenMC code-to-code reference for V-N5d: the water(5 cm)+iron(3 cm) layered
# slab, 2.0 MeV normally-incident neutron beam, TOTAL transmission (leakage
# through the far face) per source neutron. Matches test_neutron_benchmark.cpp:
#   - water: H:O = 2:1 atom fractions, 1.0 g/cc
#   - iron : natural Fe, 7.87 g/cc
#   - infinite transverse slab (reflective +/-y,+/-z), vacuum +/-x
#   - free-gas thermal motion (default), NO S(a,b) bound law (the test binds
#     water with default options), photon production irrelevant to neutron
#     leakage. Same evaluated data (ENDF/B-VIII.0 HDF5, sha256 200cc6...) the
#     engine's neutron.bin was extracted from.
import openmc

T = 293.6  # K, the library temperature (our data is 293.6 K)

water = openmc.Material(name="water")
water.add_element("H", 2.0)
water.add_element("O", 1.0)
water.set_density("g/cm3", 1.0)
water.temperature = T

iron = openmc.Material(name="iron")
iron.add_element("Fe", 1.0)
iron.set_density("g/cm3", 7.87)
iron.temperature = T

openmc.Materials([water, iron]).export_to_xml()

# Geometry: x in [0,5] water, [5,8] iron; vacuum at x=0 and x=8; reflective
# transverse (infinite slab).
x0 = openmc.XPlane(0.0, boundary_type="vacuum")
x1 = openmc.XPlane(5.0)
x2 = openmc.XPlane(8.0, boundary_type="vacuum")
ylo = openmc.YPlane(-0.5, boundary_type="reflective")
yhi = openmc.YPlane(0.5, boundary_type="reflective")
zlo = openmc.ZPlane(-0.5, boundary_type="reflective")
zhi = openmc.ZPlane(0.5, boundary_type="reflective")
transverse = +ylo & -yhi & +zlo & -zhi

c_water = openmc.Cell(fill=water, region=+x0 & -x1 & transverse)
c_iron = openmc.Cell(fill=iron, region=+x1 & -x2 & transverse)
root = openmc.Universe(cells=[c_water, c_iron])
geom = openmc.Geometry(root)
geom.export_to_xml()

# Source: 2.0 MeV monodirectional +x beam entering the -x face.
src = openmc.IndependentSource()
src.space = openmc.stats.Point((1e-4, 0.0, 0.0))
src.angle = openmc.stats.Monodirectional((1.0, 0.0, 0.0))
src.energy = openmc.stats.Discrete([2.0e6], [1.0])  # eV
src.particle = "neutron"

settings = openmc.Settings()
settings.run_mode = "fixed source"
settings.source = src
settings.batches = 40
settings.particles = 100000
settings.temperature = {"method": "nearest", "default": T, "tolerance": 100.0}
settings.photon_transport = False
settings.export_to_xml()

# Transmission = net neutron current through the far (x=8) vacuum face, per
# source neutron. With reflective transverse + vacuum far face, all current
# there is outward leakage.
surf_filter = openmc.SurfaceFilter([x2])
tally = openmc.Tally(name="transmission")
tally.filters = [surf_filter]
tally.scores = ["current"]
openmc.Tallies([tally]).export_to_xml()

openmc.run(output=True)
