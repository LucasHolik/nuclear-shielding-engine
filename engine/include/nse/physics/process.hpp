#pragma once

// Process (seam; full SOLID) — the interface every photon interaction honours
// (plan sections 0, 2). One subclass per physics process; adding physics is a
// new subclass + a registration, and must NEVER touch the transport loop
// (Open/Closed). The Liskov contract, policed by the per-history
// energy-conservation audit (V4):
//
//   sample() conserves energy exactly (energy deposited locally + energy the
//   surviving photon carries away + energy of any pushed secondary == the
//   incident energy), returns a valid particle state, and reports whether the
//   incident photon survives (a scatter) or is absorbed.
//
// Virtual dispatch happens ONCE per collision here — the only indirection the
// inner loop pays (plan section 0). xs lookups and free-path sampling stay
// flat and non-virtual.

#include "nse/data/material.hpp"
#include "nse/data/photon_tables.hpp"
#include "nse/random/rng.hpp"
#include "nse/transport/particle.hpp"
#include "nse/transport/particle_stack.hpp"

namespace nse::physics {

// The outcome of one collision (energies in MeV, unweighted — the loop
// applies the particle weight when it scores). `secondaries` are pushed onto
// the stack passed to sample(); Phase 4's kerma approximation pushes none.
struct SampleResult {
    double energy_deposited;  // deposited locally at the collision site
    bool survived;            // did the incident photon continue?
};

class Process {
public:
    virtual ~Process();

    // Which Material cross-section table feeds this process' macroscopic xs.
    virtual data::PhotonProcess kind() const = 0;

    // Scattering (photon survives, redirected) vs absorbing (photon killed).
    // Drives the Sigma_scatter / Sigma_absorption split that implicit capture
    // reads — data-driven, so registering a process needs no loop edit.
    virtual bool is_scattering() const = 0;
    bool is_absorbing() const { return !is_scattering(); }

    // Macroscopic cross section of this process in `mat` at energy E (1/cm).
    // Non-virtual: every process reads it the same way, from its kind().
    double macro_xs(const data::Material& mat, double energy) const {
        return mat.sigma_macro(kind(), energy);
    }

    // Sample one collision of this process on `p` in `mat`. Updates `p` in
    // place (energy/direction for a scatter; caller kills it on absorption),
    // pushes any secondaries, and returns the deposited energy + survival.
    virtual SampleResult sample(transport::Particle& p,
                                const data::Material& mat, random::Rng& rng,
                                transport::ParticleStack& secondaries) const = 0;

protected:
    // Shared D3 helper: pick the struck element by walking the cumulative
    // per-element macroscopic shares of `kind()` (N_i * sigma_i(E)), the
    // independent-atom weighting the plan pins down (weight by Sigma-share,
    // not atom fraction). Returns the element's Z.
    int sample_struck_element(const data::Material& mat, double energy,
                              random::Rng& rng) const;
};

// Incoherent (Compton) scattering: Klein-Nishina angle with S(x,Z) binding
// suppression; the scattered photon survives with reduced energy and a new
// direction (this is what builds the buildup factor), the recoil-electron
// energy is deposited locally (kerma).
class ComptonProcess final : public Process {
public:
    data::PhotonProcess kind() const override {
        return data::PhotonProcess::incoherent;
    }
    bool is_scattering() const override { return true; }
    SampleResult sample(transport::Particle& p, const data::Material& mat,
                        random::Rng& rng,
                        transport::ParticleStack& secondaries) const override;
};

// Coherent (Rayleigh) scattering: F(x,Z)^2 * (1 + cos^2) angular shape. The
// photon changes direction only — no energy loss, no deposit.
class RayleighProcess final : public Process {
public:
    data::PhotonProcess kind() const override {
        return data::PhotonProcess::coherent;
    }
    bool is_scattering() const override { return true; }
    SampleResult sample(transport::Particle& p, const data::Material& mat,
                        random::Rng& rng,
                        transport::ParticleStack& secondaries) const override;
};

// Photoelectric absorption: the photon is absorbed and its energy deposited
// locally (kerma covers the photoelectron + fluorescence/Auger cascade,
// which is Phase 6). Absorbing.
class PhotoelectricProcess final : public Process {
public:
    data::PhotonProcess kind() const override {
        return data::PhotonProcess::photoelectric;
    }
    bool is_scattering() const override { return false; }
    SampleResult sample(transport::Particle& p, const data::Material& mat,
                        random::Rng& rng,
                        transport::ParticleStack& secondaries) const override;
};

// Pair / triplet production above threshold: the photon is absorbed and all
// its energy deposited locally (kerma; the annihilation-photon pair is
// deferred to Phase 6, D5). One instance per channel (nuclear id 4, electron
// / triplet id 5). Absorbing.
class PairProductionProcess final : public Process {
public:
    explicit PairProductionProcess(data::PhotonProcess channel)
        : channel_(channel) {}
    data::PhotonProcess kind() const override { return channel_; }
    bool is_scattering() const override { return false; }
    SampleResult sample(transport::Particle& p, const data::Material& mat,
                        random::Rng& rng,
                        transport::ParticleStack& secondaries) const override;

private:
    data::PhotonProcess channel_;
};

}  // namespace nse::physics
