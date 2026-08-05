#include "nse/data/sha256.hpp"

// FIPS 180-4, section 6.2. Straightforward one-shot implementation; the
// unit tests pin it to the standard's vectors and to the payload hashes of
// the three committed binaries (independently computed by the pipeline).

#include <bit>
#include <cstring>

namespace nse::data
{

namespace
{

constexpr std::array<std::uint32_t, 64> k = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

void compress(std::array<std::uint32_t, 8> &h, const std::uint8_t block[64])
{
  std::uint32_t w[64];
  for(int t = 0; t < 16; ++t)
  {
    w[t] = (std::uint32_t{block[4 * t]} << 24) |
           (std::uint32_t{block[4 * t + 1]} << 16) |
           (std::uint32_t{block[4 * t + 2]} << 8) |
           std::uint32_t{block[4 * t + 3]};
  }
  for(int t = 16; t < 64; ++t)
  {
    const std::uint32_t s0 =
        std::rotr(w[t - 15], 7) ^ std::rotr(w[t - 15], 18) ^ (w[t - 15] >> 3);
    const std::uint32_t s1 =
        std::rotr(w[t - 2], 17) ^ std::rotr(w[t - 2], 19) ^ (w[t - 2] >> 10);
    w[t] = w[t - 16] + s0 + w[t - 7] + s1;
  }

  std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
  std::uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
  for(int t = 0; t < 64; ++t)
  {
    const std::uint32_t sigma1 =
        std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
    const std::uint32_t ch = (e & f) ^ (~e & g);
    const std::uint32_t t1 = hh + sigma1 + ch + k[t] + w[t];
    const std::uint32_t sigma0 =
        std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
    const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    const std::uint32_t t2 = sigma0 + maj;
    hh = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }
  h[0] += a;
  h[1] += b;
  h[2] += c;
  h[3] += d;
  h[4] += e;
  h[5] += f;
  h[6] += g;
  h[7] += hh;
}

} // namespace

Sha256Digest sha256(std::span<const std::byte> data)
{
  std::array<std::uint32_t, 8> h = {0x6a09e667, 0xbb67ae85, 0x3c6ef372,
                                    0xa54ff53a, 0x510e527f, 0x9b05688c,
                                    0x1f83d9ab, 0x5be0cd19};

  const auto *p = reinterpret_cast<const std::uint8_t *>(data.data());
  std::size_t remaining = data.size();
  while(remaining >= 64)
  {
    compress(h, p);
    p += 64;
    remaining -= 64;
  }

  // Final block(s): message tail, 0x80, zero padding, 64-bit bit length.
  std::uint8_t tail[128] = {};
  // Guarded, because memcpy is declared nonnull: hashing an EMPTY span gives
  // p == data.data() == null with remaining == 0, and `memcpy(tail, nullptr,
  // 0)` is undefined behaviour despite copying nothing (UBSan's
  // nonnull-attribute check). No caller does that today - DataLibrary hashes
  // `bytes.subspan(payload_offset, payload_length)`, whose data() points into
  // a real buffer even when the length is 0 - so this is the property held by
  // construction rather than a fix for a reachable failure. The sibling shape
  // in the test builder WAS reachable (P13-1).
  if(remaining > 0)
    std::memcpy(tail, p, remaining);
  tail[remaining] = 0x80;
  const std::size_t tail_len = (remaining < 56) ? 64 : 128;
  const std::uint64_t bit_len = std::uint64_t{data.size()} * 8;
  for(int i = 0; i < 8; ++i)
    tail[tail_len - 1 - i] = static_cast<std::uint8_t>(bit_len >> (8 * i));
  compress(h, tail);
  if(tail_len == 128)
    compress(h, tail + 64);

  Sha256Digest digest;
  for(int i = 0; i < 8; ++i)
  {
    digest[4 * i] = static_cast<std::uint8_t>(h[i] >> 24);
    digest[4 * i + 1] = static_cast<std::uint8_t>(h[i] >> 16);
    digest[4 * i + 2] = static_cast<std::uint8_t>(h[i] >> 8);
    digest[4 * i + 3] = static_cast<std::uint8_t>(h[i]);
  }
  return digest;
}

std::string to_hex(const Sha256Digest &digest)
{
  static constexpr char hex[] = "0123456789abcdef";
  std::string out;
  out.reserve(64);
  for(const std::uint8_t byte : digest)
  {
    out.push_back(hex[byte >> 4]);
    out.push_back(hex[byte & 0xf]);
  }
  return out;
}

} // namespace nse::data
