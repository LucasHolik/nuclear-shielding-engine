#include "nse/physics/process_manager.hpp"

namespace nse::physics {

ProcessManager::Sigmas ProcessManager::sigmas(const data::Material& mat,
                                              double energy) const {
    Sigmas s;
    for (const auto& proc : processes_) {
        const double sigma = proc->macro_xs(mat, energy);
        s.total += sigma;
        if (proc->is_scattering())
            s.scatter += sigma;
        else
            s.absorption += sigma;
    }
    return s;
}

const Process* ProcessManager::select_collision(const data::Material& mat,
                                                double energy,
                                                random::Rng& rng) const {
    return select_collision(mat, energy, sigmas(mat, energy).total, rng);
}

const Process* ProcessManager::select_collision(const data::Material& mat,
                                                double energy,
                                                double sigma_total,
                                                random::Rng& rng) const {
    if (!(sigma_total > 0.0)) return nullptr;
    double u = rng.next_double() * sigma_total;
    for (const auto& proc : processes_) {
        u -= proc->macro_xs(mat, energy);
        if (u <= 0.0) return proc.get();
    }
    return processes_.empty() ? nullptr : processes_.back().get();
}

const Process* ProcessManager::select_scatter(const data::Material& mat,
                                              double energy,
                                              random::Rng& rng) const {
    return select_scatter(mat, energy, sigmas(mat, energy).scatter, rng);
}

const Process* ProcessManager::select_scatter(const data::Material& mat,
                                              double energy,
                                              double sigma_scatter,
                                              random::Rng& rng) const {
    if (!(sigma_scatter > 0.0)) return nullptr;
    double u = rng.next_double() * sigma_scatter;
    const Process* last = nullptr;
    for (const auto& proc : processes_) {
        if (!proc->is_scattering()) continue;
        last = proc.get();
        u -= proc->macro_xs(mat, energy);
        if (u <= 0.0) return proc.get();
    }
    return last;  // rounding guard
}

ProcessManager make_photon_processes() {
    ProcessManager pm;
    pm.add(std::make_unique<ComptonProcess>());
    pm.add(std::make_unique<RayleighProcess>());
    pm.add(std::make_unique<PhotoelectricProcess>());
    pm.add(std::make_unique<PairProductionProcess>(
        data::PhotonProcess::pair_nuclear));
    pm.add(std::make_unique<PairProductionProcess>(
        data::PhotonProcess::pair_electron));
    return pm;
}

ProcessManager make_photon_processes_without_coherent() {
    ProcessManager pm;
    pm.add(std::make_unique<ComptonProcess>());
    pm.add(std::make_unique<PhotoelectricProcess>());
    pm.add(std::make_unique<PairProductionProcess>(
        data::PhotonProcess::pair_nuclear));
    pm.add(std::make_unique<PairProductionProcess>(
        data::PhotonProcess::pair_electron));
    return pm;
}

}  // namespace nse::physics
