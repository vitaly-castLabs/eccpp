#ifndef ECCPP_POLAR_DEC_H
#define ECCPP_POLAR_DEC_H

#include <vector>
#include <limits>

#include "polar-enc.h"
#include "minstar.h"

namespace eccpp {

// brute-force ML (maximum likelihood) decoder
template <typename T>
class polar_dec {
public:
    polar_dec(size_t n, std::uint_fast32_t permutation_seed = 0) : n_(n), permutation_seed_(permutation_seed) {
        if (!n || (n & (n - 1)) != 0)
            throw std::invalid_argument("n must be a power of 2");
    }

    struct result {
        std::vector<int> msg;
        T confidence = 0;
    };

    // llr is a vector of Log-Likelihood Ratios for soft decoding: log(p(0)/p(1)). I.e. a negative LLR
    // value means that the bit is more likely to be 1, while a positive value means that the bit is
    // more likely to be 0. Zero LLR stands for "no idea" / "erasure" / "the bit was punctured" / etc.
    result decode(const std::vector<T>& llr, const std::vector<size_t>& info_bits) const {
        if (llr.size() != n_)
            throw std::invalid_argument("LLR size must match transform size");

        if (info_bits.empty())
            throw std::invalid_argument("Info bits must not be empty");

        if (info_bits.size() > n_)
            throw std::invalid_argument("Info bits size greater than transform size");

        result dec_result;
        dec_result.msg.resize(info_bits.size());

        // if shuffling is enabled (permutation_seed_ is non-zero), we need to make a copy of the input data and
        // unshuffle it. This is much more efficient than shuffling each codeword on the encoder side.
        std::vector<T> llr_unshuffled_storage;
        if (permutation_seed_) {
            llr_unshuffled_storage = llr;
            eccpp::unshuffle(llr_unshuffled_storage, permutation_seed_);
        }
        auto& llr_unshuffled = permutation_seed_ ? llr_unshuffled_storage : llr;

        // encode all possible messages and pick the best match
        T best_match = std::numeric_limits<T>::lowest();
        T second_best_match = best_match;
        polar_enc_butterfly enc(n_);
        std::vector<int> msg_with_frozen_bits(n_);
        while (true) {
            const auto codeword = enc.encode(msg_with_frozen_bits);
            T match = 0;
            for (size_t i = 0; i < n_; ++i)
                match += codeword[i] ? -llr_unshuffled[i] : llr_unshuffled[i];

            if (match > best_match) {
                second_best_match = best_match;
                best_match = match;
                extract_message(dec_result.msg, msg_with_frozen_bits, info_bits);
            }
            else if (match > second_best_match)
                second_best_match = match;

            if (!next_message(msg_with_frozen_bits, info_bits))
                break;
        }

        T llr_sum = 0;
        for (auto v: llr)
            llr_sum += std::abs(v);

        // ideally the best match should be close to sum(abs(llr)) and the runner-up should be
        // significantly lower - if both are true, then we can be confident we didn't pick up
        // a random value
        dec_result.confidence = best_match * (best_match - second_best_match) / (llr_sum * llr_sum);
        return dec_result;
    }

    // same as before, but we have only partial LLR array and we don't know the offset/position,
    // so we need to conduct correlation search as well
    result decode_unaligned(const std::vector<T>& llr, const std::vector<size_t>& info_bits) const {
        if (llr.size() > n_)
            throw std::invalid_argument("LLR size must not exceed transform size");

        if (info_bits.empty())
            throw std::invalid_argument("Info bits must not be empty");

        if (info_bits.size() > n_)
            throw std::invalid_argument("Info bits size greater than transform size");

        result dec_result;
        dec_result.msg.resize(info_bits.size());

        // we can't do unshuffling here because the exact position of the LLR span is unknown

        // encode all possible messages and pick the best match
        T best_match = std::numeric_limits<T>::lowest();
        T second_best_match = best_match;
        polar_enc_butterfly enc(n_, permutation_seed_);
        std::vector<int> msg_with_frozen_bits(n_);
        const auto max_offset = n_ - llr.size();
        while (true) {
            const auto codeword = enc.encode(msg_with_frozen_bits);
            for (auto off = 0; off <= max_offset; ++off) {
                T match = 0;
                for (size_t i = 0; i < llr.size(); ++i)
                    match += codeword[i + off] ? -llr[i] : llr[i];

                if (match > best_match) {
                    second_best_match = best_match;
                    best_match = match;
                    extract_message(dec_result.msg, msg_with_frozen_bits, info_bits);
                }
                else if (match > second_best_match)
                    second_best_match = match;
            }

            if (!next_message(msg_with_frozen_bits, info_bits))
                break;
        }

        T llr_sum = 0;
        for (auto v: llr)
            llr_sum += std::abs(v);

        // ideally the best match should be close to sum(abs(llr)) and the runner-up should be
        // significantly lower - if both are true, then we can be confident we didn't pick up
        // a random value
        dec_result.confidence = best_match * (best_match - second_best_match) / (llr_sum * llr_sum);
        return dec_result;
    }


private:
    // increment message bits (f are frozen bits): ff0f0 -> ff0f1 -> ff1f0 -> ff1f1. Returns
    // false (no more messages) at 11..1 -> 00..0 roll-over.
    static bool next_message(std::vector<int>& msg_with_frozen_bits, const std::vector<size_t>& info_bits) {
        for (size_t i = 0; i < info_bits.size(); ++i) {
            auto& bit = msg_with_frozen_bits[info_bits[i]];
            bit ^= 1;

            if (bit) {
                for (size_t j = 0; j < i; ++j)
                    msg_with_frozen_bits[info_bits[j]] = 0;

                return true;
            }
        }
        return false;
    }

    static void extract_message(std::vector<int>& msg, const std::vector<int>& msg_with_frozen_bits, const std::vector<size_t>& info_bits) {
        for (size_t i = 0; i < info_bits.size(); ++i)
            msg[i] = msg_with_frozen_bits[info_bits[i]];
    }

    const size_t n_;
    const std::uint_fast32_t permutation_seed_;
};

// successive-cancellation (SC) polar decoder (O(N log N))
template <typename T>
class polar_dec_sc {
public:
    // permutation_seed must match the encoder's permutation_seed (0 means no shuffling)
    // approx selects between min-sum approximation (true) and exact f() update (false)
    polar_dec_sc(size_t n, std::uint_fast32_t permutation_seed = 0, bool approx = true)
        : n_(n),
          permutation_seed_(permutation_seed),
          approx_(approx) {
        if (!n_ || (n_ & (n_ - 1)) != 0)
            throw std::invalid_argument("n must be a power of 2");

        // log2(n) for n being a power of 2
        size_t t = n_;
        while (t > 1) {
            ++levels_;
            t >>= 1;
        }

        llr_work_.resize(levels_);
        for (size_t d = 0; d < levels_; ++d)
            llr_work_[d].resize(n_ >> (d + 1));

        u_hat_.resize(n_);
        enc_hat_.resize(n_);
        decision_llr_.resize(n_);
        is_info_.resize(n_);
    }

    struct result {
        std::vector<int> msg;
        T confidence = 0;
    };

    // llr is a vector of Log-Likelihood Ratios for soft decoding: log(p(0)/p(1)).
    result decode(const std::vector<T>& llr, const std::vector<size_t>& info_bits) const {
        if (llr.size() != n_)
            throw std::invalid_argument("LLR size must match transform size");

        if (info_bits.empty())
            throw std::invalid_argument("Info bits must not be empty");

        if (info_bits.size() > n_)
            throw std::invalid_argument("Info bits size greater than transform size");

        result dec_result;
        dec_result.msg.resize(info_bits.size());

        // clear and rebuild the frozen/info mask
        std::fill(is_info_.begin(), is_info_.end(), 0);
        for (auto idx : info_bits) {
            if (idx >= n_)
                throw std::invalid_argument("Info bit index out of range");
            is_info_[idx] = 1;
        }

        // unshuffle codeword LLRs if needed
        std::vector<T> llr_unshuffled_storage;
        if (permutation_seed_) {
            llr_unshuffled_storage = llr;
            eccpp::unshuffle(llr_unshuffled_storage, permutation_seed_);
        }
        const auto& llr_unshuffled = permutation_seed_ ? llr_unshuffled_storage : llr;

        decode_node(llr_unshuffled.data(), n_, 0, 0);

        for (size_t i = 0; i < info_bits.size(); ++i)
            dec_result.msg[i] = u_hat_[info_bits[i]];

        // basic confidence heuristic: how "strong" were the LLRs of the decided info bits
        T info_abs_sum = 0;
        for (auto idx : info_bits)
            info_abs_sum += std::abs(decision_llr_[idx]);

        T llr_abs_sum = 0;
        for (auto v : llr_unshuffled)
            llr_abs_sum += std::abs(v);

        dec_result.confidence = llr_abs_sum > 0 ? info_abs_sum / llr_abs_sum : 0;
        return dec_result;
    }

private:
    static T g(T a, T b, int u) {
        // g(a,b,u) = b + (-1)^u * a
        return b + (u ? -a : a);
    }

    void decode_node(const T* llr, size_t len, size_t offset, size_t depth) const {
        if (len == 1) {
            decision_llr_[offset] = llr[0];
            const int bit = is_info_[offset] ? (llr[0] < 0 ? 1 : 0) : 0;
            u_hat_[offset] = bit;
            enc_hat_[offset] = bit;
            return;
        }

        const size_t half = len / 2;
        auto* child_llr = llr_work_[depth].data(); // size == half

        // left child: f() update
        for (size_t i = 0; i < half; ++i)
            child_llr[i] = eccpp::minstar(llr[i], llr[half + i], approx_);
        decode_node(child_llr, half, offset, depth + 1);

        // right child: g() update, uses partial sums (encoded left output)
        for (size_t i = 0; i < half; ++i)
            child_llr[i] = g(llr[i], llr[half + i], enc_hat_[offset + i]);
        decode_node(child_llr, half, offset + half, depth + 1);

        // combine partial sums to build this node's encoded output
        for (size_t i = 0; i < half; ++i)
            enc_hat_[offset + i] ^= enc_hat_[offset + half + i];
    }

    const size_t n_;
    const std::uint_fast32_t permutation_seed_;
    const bool approx_;
    size_t levels_ = 0;

    // Scratch buffers reused between decode() calls (not thread-safe).
    mutable std::vector<std::vector<T>> llr_work_;
    mutable std::vector<int> u_hat_;
    mutable std::vector<int> enc_hat_;
    mutable std::vector<T> decision_llr_;
    mutable std::vector<char> is_info_;
};

} // namespace eccpp

#endif // ECCPP_POLAR_DEC_H
