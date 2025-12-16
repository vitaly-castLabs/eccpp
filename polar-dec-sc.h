#ifndef ECCPP_POLAR_DEC_SC_H
#define ECCPP_POLAR_DEC_SC_H

#include <vector>
#include <cmath>
#include <algorithm>
#include <stdexcept>

#include "minstar.h"
#include "sign.h"
#include "shuffle.h"

namespace eccpp {

// Successive Cancellation (SC) polar decoder
template <typename T>
class polar_dec_sc {
public:
    polar_dec_sc(size_t n, std::uint_fast32_t permutation_seed = 0)
        : n_(n), permutation_seed_(permutation_seed) {
        if (!n || (n & (n - 1)) != 0)
            throw std::invalid_argument("n must be a power of 2");
    }

    struct result {
        std::vector<int> msg;
        T confidence = 0;
    };

    // SC decoding algorithm
    result decode(const std::vector<T>& llr, const std::vector<size_t>& info_bits) const {
        if (llr.size() != n_)
            throw std::invalid_argument("LLR size must match transform size");

        if (info_bits.empty())
            throw std::invalid_argument("Info bits must not be empty");

        if (info_bits.size() > n_)
            throw std::invalid_argument("Info bits size greater than transform size");

        result dec_result;
        dec_result.msg.resize(info_bits.size());

        // Handle shuffling
        std::vector<T> llr_unshuffled_storage;
        if (permutation_seed_) {
            llr_unshuffled_storage = llr;
            eccpp::unshuffle(llr_unshuffled_storage, permutation_seed_);
        }
        const auto& llr_unshuffled = permutation_seed_ ? llr_unshuffled_storage : llr;

        // Create frozen bits mask
        std::vector<bool> is_frozen(n_, true);
        for (size_t bit_pos : info_bits) {
            is_frozen[bit_pos] = false;
        }

        // SC decoding
        std::vector<int> decoded_bits(n_, 0);
        T total_confidence = 0;
        sc_decode_node(llr_unshuffled, decoded_bits, is_frozen, 0, total_confidence);

        // Extract information bits
        size_t msg_idx = 0;
        for (size_t bit_pos : info_bits) {
            dec_result.msg[msg_idx++] = decoded_bits[bit_pos];
        }

        dec_result.confidence = total_confidence / info_bits.size();
        return dec_result;
    }

private:
    static void encode_subblock(std::vector<int>& bits) {
        for (size_t step = 1; step < bits.size(); step *= 2)
            for (size_t i = 0; i < bits.size(); i += step * 2)
                for (size_t j = 0; j < step; ++j)
                    bits[i + j] ^= bits[i + j + step];
    }

    void sc_decode_node(const std::vector<T>& llr, std::vector<int>& u,
                        const std::vector<bool>& is_frozen, size_t start,
                        T& total_confidence) const {
        const auto length = llr.size();
        if (length == 1) {
            // Leaf node
            if (is_frozen[start])
                u[start] = 0;
            else {
                u[start] = llr[0] < 0 ? 1 : 0;
                total_confidence += std::abs(llr[0]);
            }
            return;
        }

        size_t half = length / 2;

        // Compute LLRs for left subtree (f operation)
        std::vector<T> llr_left(half);
        for (size_t i = 0; i < half; ++i) {
            llr_left[i] = minstar(llr[i], llr[i + half], true);
        }

        // Decode left subtree
        sc_decode_node(llr_left, u, is_frozen, start, total_confidence);

        // Encode left subtree decisions to obtain partial sums for g()
        std::vector<int> partial_left(length / 2);
        for (size_t i = 0; i < partial_left.size(); ++i)
            partial_left[i] = u[start + i];
        encode_subblock(partial_left);

        // Compute LLRs for right subtree (g operation)
        std::vector<T> llr_right(half);
        for (size_t i = 0; i < half; ++i) {
            const int u_partial = partial_left[i];
            llr_right[i] = (1 - 2 * u_partial) * llr[i] + llr[i + half];
        }

        // Decode right subtree
        sc_decode_node(llr_right, u, is_frozen, start + half, total_confidence);
    }

    const size_t n_;
    const std::uint_fast32_t permutation_seed_;
};

} // namespace eccpp

#endif // ECCPP_POLAR_DEC_SC_H
