// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekRolloutCompareH
#define _iGeekRolloutCompareH
#include <_Config.h>
#if _Seam >= _iGeekEnvironmentRolloutCompare
#include "Room.hpp"
#include "AType.hpp"
namespace iGeek {
using namespace ::_;

/* Rollout comparison: compare two Rooms that ran the same environment.
The Room IS the sandbox and the Room IS the rollout record, so comparing
two Rooms is comparing two rollouts. There is no separate script or ring
type; the rollout lives in the Room's contiguous Floor memory.

Record convention: a rollout is recorded on the Room's Floor as a sequence
of numeric values, one per episode, starting at values index 1 — index 0 is
the Dic's keys Table. FPC, FPD, ISC and IUD values all read back as rewards.

CompareRollout(a, b, summary):
- Both nil         -> nothing matched, not identical.
- One nil          -> the other is reported missing.
- Equal length     -> walk pairwise; a differing reward counts as flipped.
- Different length -> compare the shorter prefix; the tail is missing.
Aggregate: matched, flipped, missing_a, missing_b, reward_a, reward_b,
reward_delta, identical. */

enum RolloutClass {
  RolloutIdentical = 0,
  RolloutFlipped = 1,
  RolloutMissingA = 2,
  RolloutMissingB = 3,
};

struct RolloutSummary {
  IUD matched;       //< Reward pairs compared.
  IUD flipped;       //< Pairs whose rewards differ.
  IUD missing_a;     //< Entries b has that a does not.
  IUD missing_b;     //< Entries a has that b does not.
  FPD reward_a;      //< Sum of a's rewards.
  FPD reward_b;      //< Sum of b's rewards.
  FPD reward_delta;  //< Absolute difference of the two sums.
  BOL identical;     //< No flips and no missing entries.
};

/* Number of rollout entries recorded on the Room's Floor.
   @param room  The Room holding the rollout; may be nil.
   @return      The entry count, 0 if the Room is nil or empty. */
IUD RolloutCount(const TRoom<ROM_D>* room);

/* Reads the rollout entry at the given index as a reward value.
   @param room   The Room holding the rollout; may be nil.
   @param index  Zero-based rollout entry index.
   @return       The reward, 0.0 if missing or not numeric. */
FPD RolloutRewardAt(const TRoom<ROM_D>* room, IUD index);

/* Appends one reward entry to the Room's rollout.
   @param room    The Room to append to; nil is ignored.
   @param reward  The reward value to record.
   @return        True on success, false if the Floor is full. */
BOL RolloutRecord(TRoom<ROM_D>* room, FPD reward);

/* Clears the Room's rollout, leaving the keys Table in place.
   @param room  The Room to clear; nil is ignored. */
void RolloutClear(TRoom<ROM_D>* room);

/* Compares two Room rollouts and fills the summary.
   @param a        First Room; may be nil.
   @param b        Second Room; may be nil.
   @param summary  Output summary; nil is ignored. */
void CompareRollout(const TRoom<ROM_D>* a, const TRoom<ROM_D>* b,
                    RolloutSummary* summary);

/* @return True when nothing flipped and nothing was missing. */
BOL RolloutIsIdentical(const RolloutSummary* summary);

/* Exact McNemar test on paired binary outcomes.

Two rollouts of the same seeds are paired observations, not two independent
samples, so the correct test is McNemar's: only the discordant pairs carry
information. p_value is the exact two-sided binomial tail with p = 1/2,
computed in long double (powers of two are exact; the binomial weights carry
long-double rounding). low_power is set when the discordant pair count is below
10, where no McNemar variant can distinguish a real effect from noise. */
struct McNemarResult {
  IUD both_true;    //< Both rollouts reported success.
  IUD a_only;       //< Discordant: a success, b failure.
  IUD b_only;       //< Discordant: a failure, b success.
  IUD both_false;   //< Both reported failure.
  IUD discordant;   //< a_only + b_only; the only informative pairs.
  FPD p_value;      //< Exact two-sided binomial p, clamped to 1.
  BOL low_power;    //< True when discordant < 10.
};

/* Compares two equally long arrays of binary outcomes (0 = failure, non-zero =
   success). @param a @param b Paired outcome arrays; nil yields an empty test.
   @param n Number of paired observations. */
McNemarResult McNemarExact(const IUA* a, const IUA* b, IUD n);

/* Paired bootstrap 95% percentile CI for the mean difference a - b.

The resampling is deterministic: the same seed yields the same interval, so a
receipt can record the seed and be replayed. resamples is clamped to
[64, PairedBootstrapCapacity]; the percentile method is used because it needs
no distributional assumption about the reward deltas. */
struct PairedDelta {
  IUD n;             //< Paired episode count (NOT independent replicates).
  FPD mean;          //< Mean of a[i] - b[i].
  FPD ci_low;        //< 2.5th percentile of the resampled means.
  FPD ci_high;       //< 97.5th percentile of the resampled means.
  IUD resamples;     //< Resamples actually drawn.
  IUD seed;          //< Seed used; record this in the receipt.
  BOL low_power;     //< True when n < 10 or every delta is identical.
};

enum { PairedBootstrapCapacity = 2048 };

/* @param a @param b Paired metric arrays; nil yields an empty result.
   @param n Paired count. @param resamples Requested resamples (clamped).
   @param seed Deterministic resampling seed. */
PairedDelta PairedBootstrap(const FPD* a, const FPD* b, IUD n,
                            IUD resamples, IUD seed);

/* Pseudo-replication guard.

500 episodes from one policy seed are 500 paired units but ONE independent
replicate. This reports the distinction explicitly so a receipt cannot present
episode count as sample size. */
struct PairedDesign {
  IUD paired_units;       //< Episodes compared pairwise.
  IUD independent_units;  //< Policy seeds actually run.
  BOL pseudo_replication; //< True when a single seed backs every unit.
};
PairedDesign PairedDesignCheck(IUD paired_units, IUD independent_units);

/* @return The canonical lower-case text for a class. */
const CHA* RolloutClassText(RolloutClass cls);

}       //< namespace iGeek
#endif  //< _Seam >= _iGeekEnvironmentRolloutCompare
#endif  //< _iGeekRolloutCompareH
