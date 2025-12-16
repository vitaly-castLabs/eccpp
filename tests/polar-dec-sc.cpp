#include <gtest/gtest.h>

#include <random>

#include "polar-dec.h"

using T = float;

static std::vector<T> bits_to_llr(const std::vector<int>& bits) {
    std::vector<T> llr(bits.size());
    for (size_t i = 0; i < bits.size(); ++i) {
        const auto bit = bits[i];
        // negative (-1 usually) value is utilized to represent erasure / unknown bit
        llr[i] = bit < 0 ? 0 : (bit ? -10 : 10);
    }
    return llr;
}

TEST(PolarDecScTest, ThrowOnWrongInput) {
    EXPECT_THROW(eccpp::polar_dec_sc<T>(0), std::invalid_argument);
    EXPECT_THROW(eccpp::polar_dec_sc<T>(3), std::invalid_argument);

    eccpp::polar_dec_sc<T> dec(4);
    EXPECT_THROW(dec.decode(bits_to_llr({1, 2, 3}), {0, 1}), std::invalid_argument);
    EXPECT_THROW(dec.decode(bits_to_llr({0, 0, 0, 0}), {}), std::invalid_argument);
    EXPECT_THROW(dec.decode(bits_to_llr({0, 0, 0, 0}), {0, 1, 2, 3, 4}), std::invalid_argument);
    EXPECT_THROW(dec.decode(bits_to_llr({0, 0, 0, 0}), {0, 5}), std::invalid_argument);
}

TEST(PolarDecScTest, DecodeNoiselessAllBits) {
    constexpr size_t N = 8;
    eccpp::polar_enc_butterfly enc(N);
    eccpp::polar_dec_sc<T> dec(N);

    std::vector<size_t> info_bits;
    for (size_t i = 0; i < N; ++i)
        info_bits.push_back(i);

    std::vector<int> u(N);
    for (size_t mask = 0; mask < (1u << N); ++mask) {
        for (size_t i = 0; i < N; ++i)
            u[i] = (mask >> i) & 1;

        const auto cw = enc.encode(u);
        const auto result = dec.decode(bits_to_llr(cw), info_bits);
        EXPECT_EQ(result.msg, u);
    }
}

TEST(PolarDecScTest, DecodeNoiselessFrozenBits) {
    constexpr size_t N = 32;
    const std::vector<size_t> info_bits = {15, 23, 27, 29, 30, 31};

    eccpp::polar_enc_butterfly enc(N);
    eccpp::polar_dec_sc<T> dec(N);

    std::vector<int> u(N);
    std::vector<int> msg(info_bits.size());
    for (size_t mask = 0; mask < (1u << info_bits.size()); ++mask) {
        std::fill(u.begin(), u.end(), 0);
        for (size_t i = 0; i < info_bits.size(); ++i) {
            msg[i] = (mask >> i) & 1;
            u[info_bits[i]] = msg[i];
        }

        const auto cw = enc.encode(u);
        const auto result = dec.decode(bits_to_llr(cw), info_bits);
        EXPECT_EQ(result.msg, msg);
    }
}

TEST(PolarDecScTest, DecodeWithPermutationSeed) {
    constexpr size_t N = 16;
    const std::uint_fast32_t permutation_seed = 301;
    const std::vector<size_t> info_bits = {15, 14, 13, 11};

    eccpp::polar_enc_butterfly enc(N, permutation_seed);
    eccpp::polar_dec_sc<T> dec(N, permutation_seed);

    std::vector<int> u(N);
    std::vector<int> msg(info_bits.size());

    std::minstd_rand rg;
    rg.seed(1234);

    for (int iter = 0; iter < 100; ++iter) {
        std::fill(u.begin(), u.end(), 0);
        for (size_t i = 0; i < info_bits.size(); ++i) {
            msg[i] = rg() & 1;
            u[info_bits[i]] = msg[i];
        }

        const auto cw = enc.encode(u);
        const auto result = dec.decode(bits_to_llr(cw), info_bits);
        EXPECT_EQ(result.msg, msg);
    }
}

