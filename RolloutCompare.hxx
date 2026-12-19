// Copyright AStarship <https://astarship.net>.
#pragma once
#ifndef _iGeekRolloutCompareHXX
#define _iGeekRolloutCompareHXX
#include "RolloutCompare.h"
namespace iGeek {
using namespace ::_;

const CHA* RolloutClassText(RolloutClass cls) {
  switch (cls) {
    case RolloutIdentical: return "identical";
    case RolloutFlipped: return "flipped";
    case RolloutMissingA: return "missing_a";
    case RolloutMissingB: return "missing_b";
  }
  return "unknown";
}

BOL RolloutIsIdentical(const RolloutSummary* summary) {
  return summary && summary->identical;
}

/* Returns the Room's Floor value list, or nil when the Room is nil.
   Floor() is typed with the Room's own template params; the Dic's value
   list always uses the LST_ defaults, so TList<> names it exactly. */
static const TList<>* RolloutValues(const TRoom<ROM_D>* room) {
  if (!room) return _NilP;
  auto floor = room->Floor();
  if (!floor) return _NilP;
  return &floor->values;
}

IUD RolloutCount(const TRoom<ROM_D>* room) {
  const TList<>* values = RolloutValues(room);
  if (!values) return IUD(0);
  ISC count = ISC(values->map.count);
  // Index 0 is the Dic's keys Table, not a rollout entry.
  return count > ISC(1) ? IUD(count - ISC(1)) : IUD(0);
}

FPD RolloutRewardAt(const TRoom<ROM_D>* room, IUD index) {
  const TList<>* values = RolloutValues(room);
  if (!values) return FPD(0.0);
  ISC i = ISC(index) + ISC(1);  // skip the keys Table at index 0.
  if (i < ISC(1) || i >= ISC(values->map.count)) return FPD(0.0);
  DTB type = TListType<>(values, ISR(i));
  if (type == _FPD) {
    const FPD* p = TListValue<LST_D, FPD>(values, ISR(i));
    return p ? *p : FPD(0.0);
  }
  if (type == _FPC) {
    const FPC* p = TListValue<LST_D, FPC>(values, ISR(i));
    return p ? FPD(*p) : FPD(0.0);
  }
  if (type == _ISC) {
    const ISC* p = TListValue<LST_D, ISC>(values, ISR(i));
    return p ? FPD(*p) : FPD(0.0);
  }
  if (type == _IUD) {
    const IUD* p = TListValue<LST_D, IUD>(values, ISR(i));
    return p ? FPD(*p) : FPD(0.0);
  }
  return FPD(0.0);
}

BOL RolloutRecord(TRoom<ROM_D>* room, FPD reward) {
  if (!room) return false;
  auto floor = room->Floor();
  if (!floor) return false;
  return TListInsert<>(&floor->values, reward) >= ISR(0);
}

void RolloutClear(TRoom<ROM_D>* room) {
  if (!room) return;
  room->ClearFloor();
}

/* Sums every rollout entry recorded in a Room. */
static FPD RolloutRewardSum(const TRoom<ROM_D>* room) {
  FPD sum = FPD(0.0);
  IUD count = RolloutCount(room);
  for (IUD i = IUD(0); i < count; ++i) sum += RolloutRewardAt(room, i);
  return sum;
}

void CompareRollout(const TRoom<ROM_D>* a, const TRoom<ROM_D>* b,
                    RolloutSummary* summary) {
  if (!summary) return;
  summary->matched = IUD(0);
  summary->flipped = IUD(0);
  summary->missing_a = IUD(0);
  summary->missing_b = IUD(0);
  summary->reward_a = FPD(0.0);
  summary->reward_b = FPD(0.0);
  summary->reward_delta = FPD(0.0);
  summary->identical = false;

  /* Nothing on either side: no rollout was recorded at all. */
  if (!a && !b) return;

  /* One side absent: that side's rollout is entirely missing. */
  if (!a) {
    summary->missing_a = IUD(1);
    summary->reward_b = RolloutRewardSum(b);
    return;
  }
  if (!b) {
    summary->missing_b = IUD(1);
    summary->reward_a = RolloutRewardSum(a);
    return;
  }

  IUD count_a = RolloutCount(a);
  IUD count_b = RolloutCount(b);
  IUD min_count = count_a < count_b ? count_a : count_b;

  /* Walk the common prefix pairwise. */
  for (IUD i = IUD(0); i < min_count; ++i) {
    FPD ra = RolloutRewardAt(a, i);
    FPD rb = RolloutRewardAt(b, i);
    summary->reward_a += ra;
    summary->reward_b += rb;
    ++summary->matched;
    if (ra != rb) ++summary->flipped;
  }

  /* Sum the tail of the longer rollout so the totals are complete. */
  for (IUD i = min_count; i < count_a; ++i)
    summary->reward_a += RolloutRewardAt(a, i);
  for (IUD i = min_count; i < count_b; ++i)
    summary->reward_b += RolloutRewardAt(b, i);

  if (count_a > count_b)
    summary->missing_b = count_a - count_b;
  else
    summary->missing_a = count_b - count_a;

  summary->reward_delta = summary->reward_a > summary->reward_b
      ? summary->reward_a - summary->reward_b
      : summary->reward_b - summary->reward_a;

  summary->identical = summary->flipped == IUD(0) &&
                       summary->missing_a == IUD(0) &&
                       summary->missing_b == IUD(0);
}

}  //< namespace iGeek
#endif  //< _iGeekRolloutCompareHXX

namespace iGeek {
/* --------------------------------------------------------------------------
   Paired comparison statistics (McNemar + bootstrap).

   A rollout comparison is paired data: the same episodes, run twice. Treating
   those pairs as independent samples inflates every significance claim, so the
   two tests here work only on the pairing structure -- McNemar on the
   discordant pairs, a paired bootstrap on the per-episode differences.
   -------------------------------------------------------------------------- */

/* Deterministic SplitMix64 step; the state carries the caller's seed. */
inline IUW PairedMix(IUW& state) {
  state += IUW(0x9E3779B97F4A7C15);
  IUW z = state;
  z = (z ^ (z >> 30)) * IUW(0xBF58476D1CE4E5B9);
  z = (z ^ (z >> 27)) * IUW(0x94D049BB133111EB);
  return z ^ (z >> 31);
}

McNemarResult McNemarExact(const IUA* a, const IUA* b, IUD n) {
  McNemarResult r;
  r.both_true = r.a_only = r.b_only = r.both_false = IUD(0);
  r.discordant = IUD(0);
  r.p_value = FPD(1);
  r.low_power = true;
  if (!a || !b) return r;
  for (IUD i = IUD(0); i < n; ++i) {
    const BOL ok_a = a[i] != IUA(0);
    const BOL ok_b = b[i] != IUA(0);
    if (ok_a && ok_b) ++r.both_true;
    else if (ok_a) ++r.a_only;
    else if (ok_b) ++r.b_only;
    else ++r.both_false;
  }
  r.discordant = r.a_only + r.b_only;
  r.low_power = r.discordant < IUD(10);

  /* Exact two-sided binomial tail, p = 1/2, at the smaller discordant count.
     The terms are accumulated unscaled (long double holds C(n, n/2) well past
     n = 10^4) and then halved n times, which is exact in binary floating
     point, so no log/exp is needed and no libm is pulled in. */
  if (r.discordant > IUD(0)) {
    IUD k = r.a_only < r.b_only ? r.a_only : r.b_only;
    const IUD m = r.discordant;
    if (k > m / IUD(2)) k = m - k;
    long double weight = 1.0L;
    long double sum = 1.0L;
    for (IUD i = IUD(1); i <= k; ++i) {
      weight *= (long double)(m - i + IUD(1)) / (long double)i;
      sum += weight;
    }
    for (IUD i = IUD(0); i < m; ++i) sum *= 0.5L;
    sum *= 2.0L;
    if (sum > 1.0L) sum = 1.0L;
    r.p_value = FPD(sum);
  }
  return r;
}

PairedDelta PairedBootstrap(const FPD* a, const FPD* b, IUD n,
                            IUD resamples, IUD seed) {
  PairedDelta d;
  d.n = n;
  d.mean = FPD(0);
  d.ci_low = FPD(0);
  d.ci_high = FPD(0);
  d.resamples = IUD(0);
  d.seed = seed;
  d.low_power = true;
  if (!a || !b || n == IUD(0)) return d;

  if (resamples < IUD(64)) resamples = IUD(64);
  if (resamples > IUD(PairedBootstrapCapacity))
    resamples = IUD(PairedBootstrapCapacity);

  FPD deltas[PairedBootstrapCapacity];
  BOL all_equal = true;
  FPD sum = FPD(0);
  for (IUD i = IUD(0); i < n; ++i) {
    deltas[i] = a[i] - b[i];
    sum += deltas[i];
    if (i && deltas[i] != deltas[0]) all_equal = false;
  }
  d.mean = sum / FPD(n);

  IUW state = IUW(seed) ^ IUW(0xD1B54A32D192ED03);
  FPD means[PairedBootstrapCapacity];
  for (IUD r = IUD(0); r < resamples; ++r) {
    FPD acc = FPD(0);
    for (IUD i = IUD(0); i < n; ++i) acc += deltas[PairedMix(state) % n];
    means[r] = acc / FPD(n);
  }
  d.resamples = resamples;

  /* Insertion sort: resamples is capped at PairedBootstrapCapacity, and this
     avoids a heap allocation on a code path that may run inside a receipt. */
  for (IUD i = IUD(1); i < resamples; ++i) {
    const FPD key = means[i];
    IUD j = i;
    while (j > IUD(0) && means[j - IUD(1)] > key) {
      means[j] = means[j - IUD(1)];
      --j;
    }
    means[j] = key;
  }
  const IUD lo = IUD(5) * resamples / IUD(200);    /* 2.5th percentile */
  const IUD hi = IUD(195) * resamples / IUD(200);  /* 97.5th percentile */
  d.ci_low = means[lo];
  d.ci_high = means[hi];
  d.low_power = all_equal || n < IUD(10);
  return d;
}

PairedDesign PairedDesignCheck(IUD paired_units, IUD independent_units) {
  PairedDesign design;
  design.paired_units = paired_units;
  design.independent_units = independent_units;
  design.pseudo_replication = independent_units < IUD(2);
  return design;
}
}  //< namespace iGeek
