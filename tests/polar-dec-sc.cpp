#include <gtest/gtest.h>
#include <random>

#include "polar-dec-sc.h"
#include "polar-enc.h"

using T = float;

static std::vector<T> bits_to_llr(const std::vector<int>& bits, T confidence = 10) {
    std::vector<T> llr(bits.size());
    for (size_t i = 0; i < bits.size(); ++i) {
        const auto bit = bits[i];
        llr[i] = bit < 0 ? 0 : (bit ? -confidence : confidence);
    }
    return llr;
}

TEST(PolarDecSCTest, ThrowOnWrongInput) {
    EXPECT_THROW(eccpp::polar_dec_sc<T>(0), std::invalid_argument);
    EXPECT_THROW(eccpp::polar_dec_sc<T>(3), std::invalid_argument);
    EXPECT_THROW(eccpp::polar_dec_sc<T>(5), std::invalid_argument);

    eccpp::polar_dec_sc<T> dec(4);
    EXPECT_THROW(dec.decode(bits_to_llr({1, 2, 3}), {0, 1}), std::invalid_argument);
    EXPECT_THROW(dec.decode(bits_to_llr({0, 0, 0, 0}), {}), std::invalid_argument);
    EXPECT_THROW(dec.decode(bits_to_llr({0, 0, 0, 0}), {0, 1, 2, 3, 4}), std::invalid_argument);
}

TEST(PolarDecSCTest, DecodeBasic4) {
    eccpp::polar_dec_sc<T> dec(4);
    const std::vector<size_t> info_bits({0, 1, 2, 3});

    // 0000 -> polar_enc -> 0000 -> polar_dec -> 0000
    std::vector<int> cw(4);
    auto msg = cw; // happen to be the same
    auto result = dec.decode(bits_to_llr(cw), info_bits);
    EXPECT_EQ(result.msg, msg);

    // 1111 -> polar_enc -> 0001 -> polar_dec -> 1111
    cw = {0, 0, 0, 1};
    msg = {1, 1, 1, 1};
    result = dec.decode(bits_to_llr(cw), info_bits);
    EXPECT_EQ(result.msg, msg);

    // 0110 -> 0110
    cw = {0, 1, 1, 0};
    msg = cw;
    result = dec.decode(bits_to_llr(cw), info_bits);
    EXPECT_EQ(result.msg, msg);
}

TEST(PolarDecSCTest, FrozenBits) {
    eccpp::polar_enc_butterfly enc(32);
    eccpp::polar_dec_sc<T> dec(32);

    std::vector<int> msg_with_frozen_bits(32);
    std::vector<int> msg = {1, 0, 1, 0, 1, 0};
    std::vector<size_t> info_bits = {15, 23, 27, 29, 30, 31};
    for (auto i = 0; i < static_cast<int>(info_bits.size()); ++i)
        msg_with_frozen_bits[info_bits[i]] = msg[i];

    auto cw = enc.encode(msg_with_frozen_bits);
    auto llr = bits_to_llr(cw);
    // simulate some erasures
    llr[1] = llr[2] = llr[4] = llr[8] = llr[16] = 0;
    auto result = dec.decode(llr, info_bits);
    EXPECT_EQ(result.msg, msg);

    // add a few bit flips
    llr[0] = -llr[0], llr[7] = -llr[7], llr[31] = -llr[31];
    result = dec.decode(llr, info_bits);
    EXPECT_EQ(result.msg, msg);
}

TEST(PolarDecSCTest, PermutationSupport) {
    const std::uint_fast32_t permutation_seed = 2024;
    eccpp::polar_enc_butterfly enc(16, permutation_seed);
    eccpp::polar_dec_sc<T> dec(16, permutation_seed);

    std::vector<int> msg_with_frozen_bits(16);
    const std::vector<size_t> info_bits = {3, 5, 9, 13, 15};
    const std::vector<int> msg = {1, 0, 1, 1, 0};
    for (size_t i = 0; i < info_bits.size(); ++i)
        msg_with_frozen_bits[info_bits[i]] = msg[i];

    auto cw = enc.encode(msg_with_frozen_bits);
    const auto llr = bits_to_llr(cw);
    const auto result = dec.decode(llr, info_bits);
    EXPECT_EQ(result.msg, msg);
}

TEST(PolarDecSCTest, ConfidenceDropsWithNoise) {
    // deterministic LCG for reproducible results
    std::minstd_rand rg;
    rg.seed(777);

    eccpp::polar_enc_butterfly enc(32);
    eccpp::polar_dec_sc<T> dec(32);
    std::vector<int> msg_with_frozen_bits(32);
    const std::vector<size_t> info_bits({16, 24, 28, 30, 31});

    for (auto i = 0; i < static_cast<int>(info_bits.size()); ++i)
        msg_with_frozen_bits[info_bits[i]] = rg() & 1;

    auto cw = enc.encode(msg_with_frozen_bits);
    auto llr = bits_to_llr(cw, 8);
    const auto result_clean = dec.decode(llr, info_bits);

    // introduce sign flips and scale LLRs down
    for (auto& v : llr) {
        if ((rg() & 3) == 0)
            v = -v;
        v *= static_cast<T>(0.25);
    }
    const auto result_noisy = dec.decode(llr, info_bits);
    EXPECT_LT(result_noisy.confidence, result_clean.confidence);
}
