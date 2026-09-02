format_version = 1

[scenario]
name = Storage cask
seed = 1312148059
histories = 2000

[shell]
label = Source cavity
material = Air
outer_radius_cm = 40
half_height_cm = 90
importance = 1

[shell]
label = Steel liner
material = Steel
outer_radius_cm = 45
half_height_cm = 95
importance = 1

[shell]
label = Lead gamma shield
material = Lead
outer_radius_cm = 55
half_height_cm = 105
importance = 2

[shell]
label = Borated resin
material = Borated resin
outer_radius_cm = 70
half_height_cm = 120
importance = 4

[shell]
label = Steel outer shell
material = Steel
outer_radius_cm = 73
half_height_cm = 123
importance = 8

[shell]
label = Detector shell
material = Air
outer_radius_cm = 100
half_height_cm = 150
importance = 16

[source]
kind = point_isotropic
species = neutron
spectrum = watt
energy_MeV = 1
watt_a_MeV = 1.0249999999999999
watt_b_per_MeV = 2.9260000000000002
watt_e_max_MeV = 20
position_cm = 0, 0, 0
direction = 0, 0, 1

[physics]
photon_cascade = true
coupling = kerma
neutrons = true
energy_cutoff_MeV = 0.001
production_cutoff_MeV = 0.001
electron_w_cut_MeV = 0.050000000000000003
electron_k_cut_MeV = 0.050000000000000003
electron_f_max = 0.050000000000000003
electron_ms = false
electron_ms_model = goudsmit_saunderson
electron_s_max = 0.29999999999999999
electron_mu_cut = -1
electron_exact_boundaries = false
electron_straggling = false
electron_in_flight_annihilation = false

[vr]
implicit_capture = true
roulette = true
roulette_weight = 0.001
roulette_survival = 0.5
weight_cutoff = 9.9999999999999998e-13

[tally]
deposition = true

[tally.flux.photon]
enabled = true
edges_MeV = 0.01, 0.01637893706954064, 0.026826957952797256, 0.043939705607607911, 0.071968567300115194, 0.11787686347935875, 0.193069772888325, 0.31622776601683794, 0.51794746792312096, 0.84834289824407239, 1.3894954943731379, 2.2758459260747883, 3.727593720314939, 6.1054022965853303, 10
dose_table = icru95_photon

[tally.flux.neutron]
enabled = true
edges_MeV = 1e-08, 2.9177729906913334e-08, 8.5133992252078471e-08, 2.4840166318283976e-07, 7.2477966367769566e-07, 2.1147425268811283e-06, 6.1703386272000942e-06, 1.8003647389863872e-05, 5.2530556088075375e-05, 0.00015327223773978246, 0.00044721359549995795, 0.0013048677500197376, 0.0038073078774317551, 0.011108860092016733, 0.03241313193385522, 0.094574160900317575, 0.27594593229224323, 0.80514758813344556, 2.3492378861760392, 6.8545428529932382, 20
dose_table = icrp74_neutron

[tally.flux.electron]
enabled = false
edges_MeV =
dose_table =

[tally.mesh]
enabled = true
species = photon
mode = response_weighted
lo_cm = -70, -70, -145
hi_cm = 70, 70, 145
nx = 8
ny = 8
nz = 8
edges_MeV = 0.01, 0.01637893706954064, 0.026826957952797256, 0.043939705607607911, 0.071968567300115194, 0.11787686347935875, 0.193069772888325, 0.31622776601683794, 0.51794746792312096, 0.84834289824407239, 1.3894954943731379, 2.2758459260747883, 3.727593720314939, 6.1054022965853303, 10
dose_table = icru95_photon
max_accumulators = 2000000

[tracks]
enabled = false
max_histories = 8
max_vertices_per_track = 2048
max_vertices = 20000
