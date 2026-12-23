#include "ReedSolomon.h"

namespace dcp::rs {
namespace {

struct Gf {
    std::array<quint8, 512> exp{};
    std::array<int, 256> log{};
    Gf()
    {
        int x = 1;
        for (int i = 0; i < 255; ++i) {
            exp[i] = exp[i + 255] = quint8(x);
            log[x] = i;
            x <<= 1;
            if (x & 0x100)
                x ^= 0x11D;
        }
    }
    quint8 mul(quint8 a, quint8 b) const { return (a && b) ? exp[log[a] + log[b]] : quint8(0); }
    quint8 div(quint8 a, quint8 b) const { return a ? exp[log[a] + 255 - log[b]] : quint8(0); }
    quint8 pow(int e) const { return exp[((e % 255) + 255) % 255]; }
};

const Gf &gf()
{
    static const Gf t;
    return t;
}

// syndrome[i] = r(a^(i+1)); returns true if all are zero.
bool syndromes(const std::array<quint8, N> &r, std::array<quint8, Parity> &s)
{
    bool zero = true;
    for (int i = 0; i < Parity; ++i) {
        const quint8 root = gf().pow(i + 1);
        quint8 v = 0;
        for (quint8 c : r)
            v = quint8(gf().mul(v, root) ^ c);
        s[i] = v;
        zero = zero && v == 0;
    }
    return zero;
}

} // namespace

bool correctErasures(std::array<quint8, N> &r, const std::vector<int> &erasures)
{
    std::array<quint8, Parity> s{};
    if (syndromes(r, s))
        return true;
    const int count = int(erasures.size());
    if (count == 0 || count > Parity)
        return false;

    // Erasure locator L(x) = prod(1 - X_j x), X_j = a^(254 - position).
    std::vector<quint8> locator(count + 1, 0);
    locator[0] = 1;
    for (int j = 0; j < count; ++j) {
        const quint8 x = gf().pow(N - 1 - erasures[j]);
        for (int i = j + 1; i > 0; --i)
            locator[i] ^= gf().mul(locator[i - 1], x);
    }

    // Evaluator O(x) = S(x) L(x) mod x^count.
    std::vector<quint8> omega(count, 0);
    for (int i = 0; i < count; ++i)
        for (int j = 0; j <= i; ++j)
            omega[i] ^= gf().mul(s[i - j], locator[j]);

    // Forney with first root a^1: e_j = O(X^-1) / L'(X^-1).
    for (int position : erasures) {
        const quint8 inv = gf().pow(-(N - 1 - position));
        quint8 num = 0;
        for (int i = count - 1; i >= 0; --i)
            num = quint8(gf().mul(num, inv) ^ omega[i]);
        quint8 den = 0;
        for (int i = 1; i <= count; i += 2)
            den ^= gf().mul(locator[i], gf().pow(gf().log[inv] * (i - 1)));
        if (den == 0)
            return false;
        r[position] ^= gf().div(num, den);
    }
    return syndromes(r, s);
}

} // namespace dcp::rs
