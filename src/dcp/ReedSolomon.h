#pragma once
#include <QtGlobal>
#include <array>
#include <vector>

namespace dcp {

// RS(255,207) of the DCP PFT layer: GF(2^8) with 0x11D, generator roots a^1..a^48.
// UDP fragments either arrive intact or not at all, so only erasures are corrected.
namespace rs {
constexpr int N = 255;
constexpr int K = 207;
constexpr int Parity = N - K;

// `erasures` are byte positions (0 = first transmitted). Erased bytes must be 0.
// Returns false if there are too many, or if the result is not a codeword.
bool correctErasures(std::array<quint8, N> &codeword, const std::vector<int> &erasures);
} // namespace rs

} // namespace dcp
