#include "nse/geometry/slab_geometry.hpp"

#include <algorithm>
#include <stdexcept>

namespace nse::geometry {

Navigator::~Navigator() = default;

SlabGeometry::SlabGeometry(std::vector<double> boundaries_cm,
                           std::vector<const data::Material*> materials)
    : boundaries_(std::move(boundaries_cm)), materials_(std::move(materials)) {
    if (materials_.empty())
        throw std::invalid_argument("SlabGeometry: at least one slab required");
    if (boundaries_.size() != materials_.size() + 1)
        throw std::invalid_argument(
            "SlabGeometry: boundaries must number materials + 1");
    for (std::size_t i = 1; i < boundaries_.size(); ++i)
        if (!(boundaries_[i] > boundaries_[i - 1]))
            throw std::invalid_argument(
                "SlabGeometry: boundaries must be strictly ascending");
    for (const auto* m : materials_)
        if (m == nullptr)
            throw std::invalid_argument("SlabGeometry: null material");
}

SlabGeometry SlabGeometry::stack(const std::vector<Slab>& slabs,
                                 double x_start_cm) {
    if (slabs.empty())
        throw std::invalid_argument("SlabGeometry::stack: empty stack");
    std::vector<double> boundaries;
    std::vector<const data::Material*> materials;
    boundaries.reserve(slabs.size() + 1);
    materials.reserve(slabs.size());
    double x = x_start_cm;
    boundaries.push_back(x);
    for (const Slab& s : slabs) {
        if (s.material == nullptr)
            throw std::invalid_argument("SlabGeometry::stack: null material");
        if (!(s.thickness_cm > 0.0))
            throw std::invalid_argument(
                "SlabGeometry::stack: thickness must be positive");
        x += s.thickness_cm;
        boundaries.push_back(x);
        materials.push_back(s.material);
    }
    return SlabGeometry(std::move(boundaries), std::move(materials));
}

int SlabGeometry::find_cell(const core::Vec3& pos) const {
    const double x = pos.x;
    if (x < boundaries_.front() || x >= boundaries_.back())
        return kOutside;
    // Half-open [b_i, b_{i+1}): the cell is the interval whose upper edge is
    // the first boundary strictly greater than x.
    const auto it = std::upper_bound(boundaries_.begin(), boundaries_.end(), x);
    return static_cast<int>((it - boundaries_.begin()) - 1);
}

double SlabGeometry::distance_to_boundary(const core::Vec3& pos,
                                          const core::Vec3& dir) const {
    const double vx = dir.x;
    if (vx == 0.0) return infinity();  // parallel to every slab boundary
    const double x = pos.x;
    if (vx > 0.0) {
        // Next boundary strictly greater than x (so exactly-on-boundary
        // motion crosses to the *next* plane, never a zero-length step).
        const auto it =
            std::upper_bound(boundaries_.begin(), boundaries_.end(), x);
        if (it == boundaries_.end()) return infinity();  // leaving through back
        return (*it - x) / vx;
    }
    // vx < 0: nearest boundary strictly less than x.
    const auto it = std::lower_bound(boundaries_.begin(), boundaries_.end(), x);
    if (it == boundaries_.begin()) return infinity();  // leaving through front
    const double x_b = *(it - 1);
    return (x_b - x) / vx;  // both numerator and vx negative -> positive
}

const data::Material* SlabGeometry::material(int cell) const {
    if (cell < 0 || cell >= num_cells()) return nullptr;
    return materials_[static_cast<std::size_t>(cell)];
}

}  // namespace nse::geometry
