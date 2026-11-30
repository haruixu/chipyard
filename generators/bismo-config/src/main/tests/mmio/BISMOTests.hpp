// Copyright (c) 2018 Norwegian University of Science and Technology (NTNU)
//
// BSD v3 License
//
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// * Redistributions of source code must retain the above copyright notice, this
//   list of conditions and the following disclaimer.
//
// * Redistributions in binary form must reproduce the above copyright notice,
//   this list of conditions and the following disclaimer in the documentation
//   and/or other materials provided with the distribution.
//
// * Neither the name of [project] nor the names of its
//   contributors may be used to endorse or promote products derived from
//   this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.

#include <cstring>
#include <iostream>
#include <string>
#include <vector>
using namespace std;
#include "BitSerialMatMulAccelDriver.hpp"
#include "BitSerialMatMulExecutor.hpp"
#include "gemmbitserial/test/testhelpers.hpp"

using namespace gemmbitserial;

// build with -DBISMO_VERBOSE=1 to get perf summaries for passing tests too
#ifndef BISMO_VERBOSE
#define BISMO_VERBOSE 0
#endif

// BISMO top-level tests

// Fast xorshift64 PRNG: a handful of instructions per 64 random bits, much
// cheaper than rand() on the simulated core.
static uint64_t g_xorshift_state = 0x9E3779B97F4A7C15ull;
static inline uint64_t xorshift64() {
  uint64_t x = g_xorshift_state;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  g_xorshift_state = x;
  return x;
}

// Fill an unsigned BitSerialMatrix directly in its packed layout, one random
// 64-bit word per storage word and bit plane, skipping the byte-per-element
// generate + importRegular path. Every element ends up uniform in
// [0, 2^nbits). Padding rows/columns are zeroed, as importRegular would leave
// them. Draw order (bit plane, row, word) must match gen_testdata.py.
static void fillRandomUnsigned(BitSerialMatrix &m) {
  assert(!m.issigned);
  const uint64_t wpr = m.wordsPerRow();
  const uint64_t full_words = m.ncols / 64;
  const uint64_t rem_bits = m.ncols % 64;
  for (uint64_t b = 0; b < m.nbits; b++) {
    for (uint64_t r = 0; r < m.nrows_a; r++) {
      uint64_t *row = m.rowptr(b, r);
      for (uint64_t w = 0; w < wpr; w++) {
        if (r >= m.nrows || w > full_words) {
          row[w] = 0;
        } else if (w < full_words) {
          row[w] = xorshift64();
        } else { // w == full_words: partially used last word (or padding)
          row[w] = rem_bits ? (xorshift64() & ((1ull << rem_bits) - 1)) : 0;
        }
      }
    }
  }
}

// Each test reseeds the PRNG from its name so gen_testdata.py can reproduce
// the exact same matrices on the host.
static uint64_t seedFromName(const string &name) {
  uint64_t h = 0xCBF29CE484222325ull; // FNV-1a 64
  for (unsigned char c : name) {
    h ^= c;
    h *= 0x100000001B3ull;
  }
  return h ? h : 0x9E3779B97F4A7C15ull; // xorshift state must be non-zero
}

// Golden results precomputed on the host by gen_testdata.py (optional).
#if __has_include("testdata.hpp")
#include "testdata.hpp"
static const int32_t *findPrecomputed(const string &name, size_t nl, size_t nr,
                                      size_t nc, size_t lb, size_t rb) {
  for (const auto &p : g_precomputed)
    if (name == p.name && p.nrows_lhs == nl && p.nrows_rhs == nr &&
        p.ncols == nc && p.nbits_lhs == lb && p.nbits_rhs == rb)
      return p.res;
  return nullptr;
}
#else
static const int32_t *findPrecomputed(const string &, size_t, size_t, size_t,
                                      size_t, size_t) {
  return nullptr;
}
#endif

// Fill a BitSerialMatrix with random values of its bit width. Unsigned
// matrices take the fast path; signed ones fall back to the generic one.
static void fillRandom(BitSerialMatrix &m) {
  if (!m.issigned) {
    fillRandomUnsigned(m);
    return;
  }
  uint8_t *tmp = new uint8_t[m.nrows * m.ncols];
  generateRandomVector(m.nbits, m.nrows * m.ncols, tmp);
  m.importRegular(tmp);
  delete[] tmp;
}

bool test(string testName, BitSerialMatMulAccelDriver *acc, size_t nrows_lhs,
          size_t nrows_rhs, size_t ncols, size_t nbits_lhs = 1,
          size_t nbits_rhs = 1, bool sgn_lhs = false, bool sgn_rhs = false) {
  GEMMContext ctx = acc->allocGEMMContext(
      nrows_lhs, ncols, nrows_rhs, nbits_lhs, nbits_rhs, sgn_lhs, sgn_rhs);
  g_xorshift_state = seedFromName(testName);
  fillRandom(ctx.lhs);
  fillRandom(ctx.rhs);
  const bool unsgn = !sgn_lhs && !sgn_rhs;
  const int32_t *pre =
      unsgn ? findPrecomputed(testName, nrows_lhs, nrows_rhs, ncols,
                                      nbits_lhs, nbits_rhs) : nullptr;
  static_assert(sizeof(ResultType) == sizeof(int32_t), "golden result type");
  if (pre) {
    memcpy(ctx.res, pre, nrows_lhs * nrows_rhs * sizeof(ResultType));
  } else {
    gemmBitSerial(ctx); // slow on the simulated core
  }
  int32_t *accel_res = new int32_t[nrows_lhs * nrows_rhs];

#if BISMO_VERBOSE
  cout << "setting up test: " << testName << " with shape (" << nrows_lhs
       << ", " << ncols << ", " << nrows_rhs << ")" << endl;
#endif
  BitSerialMatMulExecutor *runner =
      new BitSerialMatMulExecutor(testName, ctx, acc);
  runner->setLHS(ctx.lhs);
  runner->setRHS(ctx.rhs);
  runner->run();
  runner->getRes(accel_res);

  int res =
      memcmp(ctx.res, accel_res, nrows_lhs * nrows_rhs * sizeof(ResultType));
  // one line per test; every cout goes host-side through pk, so keep it short
  cout << (res == 0 ? "PASS " : "FAIL ") << testName
       << (pre ? "" : " (golden computed on-core)")
       << " cycles=" << (uint32_t)runner->getLastRuntimeCycles() << '\n';
  if (res == 0) {
    runner->write_json();
#if BISMO_VERBOSE
    runner->printPerfSummary();
    runner->printPerfDetails();
#endif
  } else {
    // full details only when something went wrong
    runner->printPerfSummary();
    runner->printPerfDetails();
    cout << "Expected: " << endl;
    printmatrix(ctx.res, nrows_rhs, nrows_lhs);
    cout << "Produced: " << endl;
    printmatrix(accel_res, nrows_rhs, nrows_lhs);
  }
  delete runner;
  delete[] accel_res;
  return res == 0;
}

bool test_binary_onchip_onetile(BitSerialMatMulAccelDriver *acc) {
  bool all_OK = true;
  vector<size_t> cols_div_factor{2, 4, 8};
  // vector<size_t> cols_div_factor{2, 4};
  for (auto &col_div : cols_div_factor) {
    all_OK &= test("binary_onchip_onetile_coldiv" + to_string(col_div), acc,
                   acc->hwcfg().dpaDimLHS, acc->hwcfg().dpaDimRHS,
                   acc->hwcfg().dpaDimCommon * acc->hwcfg().lhsEntriesPerMem /
                       col_div);
  }
  return all_OK;
}

bool test_multibit_onchip_onetile(BitSerialMatMulAccelDriver *acc) {
  bool all_OK = true;
  vector<size_t> bits{2, 4};
  // unsigned only for now; gen_testdata.py mirrors this list
  const size_t memsize =
      min(acc->hwcfg().lhsEntriesPerMem, acc->hwcfg().rhsEntriesPerMem);
  for (auto &lbits : bits) {
    for (auto &rbits : bits) {
      const size_t maxbits = max(lbits, rbits);
      all_OK &= test("multibit_onchip_onetile_" + to_string(lbits) + "bx" +
                         to_string(rbits) + "b",
                     acc, acc->hwcfg().dpaDimLHS, acc->hwcfg().dpaDimRHS,
                     (acc->hwcfg().dpaDimCommon * memsize) / (maxbits * 8),
                     lbits, rbits);
    }
  }
  return all_OK;
}

bool test_binary_size_independent(BitSerialMatMulAccelDriver *acc) {
  bool all_OK = true;
  all_OK &= test("binary_size_independent_", acc, 17, 7, 11);

  return all_OK;
}

bool test_binary_onchip_multitile(BitSerialMatMulAccelDriver *acc) {
  bool all_OK = true;
  vector<size_t> stripes{2, /*3,*/ 4};
  for (auto &lhs_stripes : stripes) {
    for (auto &rhs_stripes : stripes) {
      size_t ncols = acc->hwcfg().dpaDimCommon * acc->hwcfg().lhsEntriesPerMem /
                     (lhs_stripes * rhs_stripes);
      size_t nrows_lhs = lhs_stripes * acc->hwcfg().dpaDimLHS;
      size_t nrows_rhs = rhs_stripes * acc->hwcfg().dpaDimRHS;
      all_OK &= test("binary_onchip_multitile_" + to_string(nrows_lhs) + "x" +
                         to_string(ncols) + "x" + to_string(nrows_rhs),
                     acc, nrows_lhs, nrows_rhs, ncols);
    }
  }
  return all_OK;
}

bool test_binary_offchip_multitile(BitSerialMatMulAccelDriver *acc) {
  bool all_OK = true;
  vector<size_t> stripes{2, /*3,*/ 4};
  for (auto &lhs_stripes : stripes) {
    for (auto &rhs_stripes : stripes) {
      size_t ncols = acc->hwcfg().dpaDimCommon * acc->hwcfg().lhsEntriesPerMem;
      size_t nrows_lhs = lhs_stripes * acc->hwcfg().dpaDimLHS;
      size_t nrows_rhs = rhs_stripes * acc->hwcfg().dpaDimRHS;
      all_OK &= test("binary_offchip_multitile_" + to_string(nrows_lhs) + "x" +
                         to_string(ncols) + "x" + to_string(nrows_rhs),
                     acc, nrows_lhs, nrows_rhs, ncols);
    }
  }
  return all_OK;
}

bool test_binary_offchip_widerows_multitile(BitSerialMatMulAccelDriver *acc) {
  bool all_OK = true;
  vector<size_t> lr_stripes{1, 2, 4};
  vector<size_t> z_stripes{2, 4};
  for (auto &lhs_stripe : lr_stripes) {
    for (auto &rhs_stripe : lr_stripes) {
      for (auto &z_stripe : z_stripes) {
        size_t ncols = acc->hwcfg().dpaDimCommon *
                       acc->hwcfg().lhsEntriesPerMem * z_stripe;
        size_t nrows_lhs = lhs_stripe * acc->hwcfg().dpaDimLHS;
        size_t nrows_rhs = rhs_stripe * acc->hwcfg().dpaDimRHS;
        all_OK &= test("test_binary_offchip_widerows_multitile_" +
                           to_string(nrows_lhs) + "x" + to_string(ncols) + "x" +
                           to_string(nrows_rhs),
                       acc, nrows_lhs, nrows_rhs, ncols);
      }
    }
  }
  return all_OK;
}
