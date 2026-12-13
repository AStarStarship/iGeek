// Copyright AStarship <https://astarship.net>.
// Included by the generated single-TU BoatWorldChecks target. Runs the same
// RunAllTests suite the seam rollup runs, but in a standalone TU so the world
// can be verified independently of the full seam rollup.
#include "../../../ASCIICrabs/_Debug.h"
#include "../../Worlds/Boat/Tests.hxx"
#include <cstdio>

int main() {
  ::_::RefOut() << "BoatWorld standalone checks...\n";
  const ISC failures = BoatWorldTest::RunAllTests();
  printf("boatworld failures=%d\n", failures);
  return failures ? 1 : 0;
}
