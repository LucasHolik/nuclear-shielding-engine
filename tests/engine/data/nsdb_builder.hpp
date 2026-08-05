#pragma once

// Synthetic NSDB file builder for tests — the C++ mirror of the pipeline's
// binfmt.write (docs/data_format.md). Builds valid files in memory so the
// DataLibrary reader can be round-tripped and corruption-tested without any
// committed data. Kept in test code only; the runtime engine never writes.

#include "nse/data/nsdb.hpp"
#include "nse/data/sha256.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace nse::test
{

struct BuilderEntry
{
  std::uint16_t z, table_id, component_id, dtype;
  std::vector<std::byte> raw; // already little-endian, 8-byte-multiple
  std::uint64_t count;
};

class NsdbBuilder
{
public:
  // IDS ARE TAKEN AS `int`, NOT `uint16_t`, DELIBERATELY. The TOC stores z,
  // table_id and component_id as u16 (docs/data_format.md 2.2), but every id
  // the engine hands out is an int: DataLibrary's query API takes ints, and so
  // do all four id headers (photon_tables.hpp, electron_tables.hpp,
  // neutron_tables.hpp, relaxation_tables.hpp). Taking u16 here made every
  // call that passed an id helper's RESULT - rather than a constant MSVC could
  // see fits - a narrowing conversion, which is MSVC C4244 and, under /WX,
  // 27 errors across 5 files that no GCC or Clang leg can see (-Wconversion is
  // not in our warning set). Match the reader's type and narrow ONCE, in
  // u16_field()
  // below, where the u16 is actually written.
  NsdbBuilder &f64(int z, int table_id, int comp,
                   std::span<const double> values)
  {
    BuilderEntry e{u16_field(z, "z"),
                   u16_field(table_id, "table_id"),
                   u16_field(comp, "component_id"),
                   nse::data::nsdb::dtype_f64,
                   {},
                   values.size()};
    e.raw = to_bytes(values);
    entries_.push_back(std::move(e));
    return *this;
  }

  NsdbBuilder &u64(int z, int table_id, int comp,
                   std::span<const std::uint64_t> values)
  {
    BuilderEntry e{u16_field(z, "z"),
                   u16_field(table_id, "table_id"),
                   u16_field(comp, "component_id"),
                   nse::data::nsdb::dtype_u64,
                   {},
                   values.size()};
    e.raw = to_bytes(values);
    entries_.push_back(std::move(e));
    return *this;
  }

  // Brace-list convenience overloads (a braced literal has no type and will not
  // bind to std::span directly): materialise into a temporary and forward.
  NsdbBuilder &f64(int z, int table_id, int comp,
                   std::initializer_list<double> values)
  {
    const std::vector<double> v(values);
    return f64(z, table_id, comp, v);
  }
  NsdbBuilder &u64(int z, int table_id, int comp,
                   std::initializer_list<std::uint64_t> values)
  {
    const std::vector<std::uint64_t> v(values);
    return u64(z, table_id, comp, v);
  }

  // A full xs table (components 1-4): E, sigma, ln E, ln sigma.
  NsdbBuilder &xs_table(int z, int table_id, std::span<const double> e_grid,
                        std::span<const double> sigma)
  {
    std::vector<double> ln_e(e_grid.size()), ln_sigma(sigma.size());
    for(std::size_t i = 0; i < e_grid.size(); ++i)
      ln_e[i] = std::log(e_grid[i]);
    for(std::size_t i = 0; i < sigma.size(); ++i)
      ln_sigma[i] = std::log(sigma[i]);
    f64(z, table_id, nse::data::nsdb::comp_e, e_grid);
    f64(z, table_id, nse::data::nsdb::comp_value, sigma);
    f64(z, table_id, nse::data::nsdb::comp_log_e, ln_e);
    f64(z, table_id, nse::data::nsdb::comp_log_value, ln_sigma);
    return *this;
  }

  // A ragged spectrum table (components 1, 5, 6, 7): incident grid, offsets,
  // concatenated outgoing grids, concatenated pdfs (docs/data_format.md 2.4).
  NsdbBuilder &spectrum_table(int z, int table_id,
                              std::span<const double> e_inc,
                              std::span<const std::uint64_t> offsets,
                              std::span<const double> eout,
                              std::span<const double> pdf)
  {
    namespace nsdb = nse::data::nsdb;
    f64(z, table_id, nsdb::comp_e, e_inc);
    u64(z, table_id, nsdb::comp_offsets, offsets);
    f64(z, table_id, nsdb::comp_eout, eout);
    f64(z, table_id, nsdb::comp_pdf, pdf);
    return *this;
  }

  // A ragged angular table (kind `angular`, docs 2.7) — identical byte layout
  // to a spectrum table, but the outgoing axis is mu = cos(theta) in [-1, 1].
  NsdbBuilder &angular_table(int z, int table_id, std::span<const double> e_inc,
                             std::span<const std::uint64_t> offsets,
                             std::span<const double> mu,
                             std::span<const double> pdf)
  {
    return spectrum_table(z, table_id, e_inc, offsets, mu, pdf);
  }

  // Serialise to a valid NSDB byte buffer. Entries are sorted by
  // (z, table_id, component_id) as the format requires.
  std::vector<std::byte> build() const
  {
    namespace nsdb = nse::data::nsdb;
    auto sorted = entries_;
    std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) {
      return std::tie(a.z, a.table_id, a.component_id) <
             std::tie(b.z, b.table_id, b.component_id);
    });

    std::vector<std::byte> toc, payload;
    std::uint64_t offset = 0;
    for(const auto &e : sorted)
    {
      append_toc(toc, e, offset);
      payload.insert(payload.end(), e.raw.begin(), e.raw.end());
      offset += e.raw.size();
    }

    const std::uint64_t toc_offset = nsdb::header_size;
    const std::uint64_t payload_offset = toc_offset + toc.size();
    std::vector<std::byte> out;
    append_header(out, sorted.size(), payload_offset, payload);
    out.insert(out.end(), toc.begin(), toc.end());
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
  }

private:
  // The one narrowing from the int-typed public API to the u16 the TOC holds.
  // Checked rather than a bare static_cast: an id that does not fit is a bug in
  // the test that built it, and silent truncation would produce a VALID file
  // holding a different table than the one asked for - which is the kind of
  // wrong that shows up as a mystifying lookup failure much later.
  static std::uint16_t u16_field(int v, const char *field)
  {
    if(v < 0 || v > 0xffff)
      throw std::out_of_range(std::string("NsdbBuilder: ") + field + " = " +
                              std::to_string(v) + " does not fit in u16");
    return static_cast<std::uint16_t>(v);
  }

  // The object bytes of a value array, for an entry's payload - little-endian
  // by the same assumption the reader makes (nsdb.hpp's static_assert), which
  // is what let the old memcpy write them straight out.
  //
  // std::as_bytes rather than a memcpy from values.data(), because an EMPTY
  // component is a case this builder exists to construct: the ragged-row
  // corruption tests build a spectrum whose eout/pdf arrays are empty
  // (offsets {0, 0}), and an empty std::vector's data() is null. memcpy is
  // declared __attribute__((nonnull)), so `memcpy(dst, nullptr, 0)` is
  // undefined behaviour even though it copies nothing - UBSan's
  // nonnull-attribute check fails the "reject an empty ragged row" case on
  // exactly that. The range copy has no such precondition and needs no
  // special case for the empty span.
  template <class T>
  static std::vector<std::byte> to_bytes(std::span<const T> values)
  {
    const std::span<const std::byte> bytes = std::as_bytes(values);
    return std::vector<std::byte>(bytes.begin(), bytes.end());
  }

  static void put_u16(std::vector<std::byte> &b, std::uint16_t v)
  {
    b.push_back(std::byte(v & 0xff));
    b.push_back(std::byte((v >> 8) & 0xff));
  }
  static void put_u32(std::vector<std::byte> &b, std::uint32_t v)
  {
    for(int i = 0; i < 4; ++i)
      b.push_back(std::byte((v >> (8 * i)) & 0xff));
  }
  static void put_u64(std::vector<std::byte> &b, std::uint64_t v)
  {
    for(int i = 0; i < 8; ++i)
      b.push_back(std::byte((v >> (8 * i)) & 0xff));
  }

  static void append_toc(std::vector<std::byte> &toc, const BuilderEntry &e,
                         std::uint64_t offset)
  {
    put_u16(toc, e.z);
    put_u16(toc, e.table_id);
    put_u16(toc, e.component_id);
    put_u16(toc, e.dtype);
    put_u64(toc, e.count);
    put_u64(toc, offset);
    put_u64(toc, 0); // reserved
  }

  static void append_header(std::vector<std::byte> &out,
                            std::uint64_t toc_count,
                            std::uint64_t payload_offset,
                            std::span<const std::byte> payload)
  {
    namespace nsdb = nse::data::nsdb;
    for(char c : nsdb::magic)
      out.push_back(std::byte(c));
    put_u32(out, nsdb::format_version);
    put_u32(out, nsdb::endian_marker);
    put_u32(out, nsdb::header_size);
    put_u64(out, nsdb::header_size); // toc_offset
    put_u64(out, toc_count);
    put_u64(out, payload_offset);
    put_u64(out, payload.size());
    const auto digest = nse::data::sha256(payload);
    for(std::uint8_t byte : digest)
      out.push_back(std::byte(byte));
  }

  std::vector<BuilderEntry> entries_;
};

} // namespace nse::test
