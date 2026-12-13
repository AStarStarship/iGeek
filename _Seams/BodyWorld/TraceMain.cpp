#define _CrabsCore			1
#define _CrabsIToS			2
#define _CrabsFToS			3
#define _CrabsUniprinter			4
#define _CrabsClock			5
#define _CrabsArray			6
#define _CrabsStack			7
#define _CrabsString			8
#define _CrabsRegEx			9
#define _CrabsLoom			10
#define _CrabsList			11
#define _CrabsBook			12
#define _CrabsMap			13
#define _CrabsTable			14
#define _CrabsDictionary			15
#define _CrabsOp			16
#define _CrabsRoom			17
#define _CrabsMathCore			18
#define _CrabsRandom			19
#define _CrabsFile			20
#define _CrabsPromise			21
#define _CrabsScript			22
#define _CrabsPassword			23
#define _CrabsRelease			24
#define _iGeekCore			25
#define _iGeekMazeWorldCore			27
#define _iGeekMazeWorldRelease			28
#define _iGeekArmWorld2DCore			29
#define _iGeekArmWorld2DRelease			30
#define _iGeekBikeWorldCore			31
#define _iGeekBikeWorldRelease			32
#define _iGeekCarWorldCore			33
#define _iGeekCarWorldRelease			34
#define _iGeekPsiArmWorldCore			35
#define _iGeekPsiArmWorldRelease			36
#define _iGeekClassicalCore			37
#define _iGeekClassicalRelease			38
#define _iGeekClassicalSearch			39
#define _iGeekClassicalCSPH			40
#define _iGeekClassicalMdp			41
#define _iGeekClassicalSat			42
#define _iGeekClassicalGame			43
#define _iGeekPolygonWorldCore			46
#define _iGeekPolygonWorldRelease			47
#define _iGeekPacWorldCore			44
#define _iGeekPacWorldRelease			45
#define _iGeekPrisonerWorldCore			48
#define _iGeekPrisonerWorldRelease			49
#define _iGeekSpaceWorldCore			50
#define _iGeekSpaceWorldRelease			51
#define _iGeekSudokuWorldCore			52
#define _iGeekSudokuWorldRelease			53
#define _iGeekTileWorldCore			54
#define _iGeekTileWorldRelease			55
#define _iGeekTypingWorldCore			56
#define _iGeekTypingWorldRelease		57
#define _iGeekCardsWorldCore			58
#define _iGeekCardsWorldBlackjack			59
#define _iGeekCardsWorldRelease			60
#define _iGeekEnvironmentCore			61
#define _iGeekEnvironmentRolloutCompare			62
#define _iGeekEnvironmentJobQueue      63
#define _iGeekEnvironmentRelease _iGeekEnvironmentJobQueue
#define _iGeekTerminalWorldCore			66
#define _iGeekTerminalWorldRelease			67
#define _iGeekBoatWorldCore			64
#define _iGeekBoatWorldRelease			65
#define _iGeekBodyWorldCore			68
#define _iGeekBodyWorldRelease			69
#define _iGeekRelease			70
#define _SeamN _iGeekRelease
#define _Seam _SeamN

#include <ASCIICrabs/_Config.h>
#include <ASCIICrabs/Math.hxx>
#define _Seam _SeamN
#include <ASCIICrabs/_Package.hxx>
#include <CrabsTK/Exo/_Package.hxx>
#include "../../EnvironmentManifest.hxx"
#include "../../Environment.hxx"

// Trace dumper: steps BodyWorld with the PD stand controller and writes a
// JSON pose track for the viewer.
#include "../../Worlds/BodyWorld/BodyWorld.hxx"
#include <cstdio>
#include <cstdlib>
using namespace iGeek;

int main(int argc, char** argv) {
  const int frames = argc > 1 ? atoi(argv[1]) : 600;
  const char* path = argc > 2 ? argv[2] : "/tmp/bodyworld_trace.json";
  ABodyEnv env;
  env.ResetSeed(11);
  FILE* f = fopen(path, "w");
  if (!f) { printf("cannot open %s\n", path); return 1; }
  fprintf(f, "{\"dt\":%.6f,\"frames\":[", (double)env.Params().dt);
  FPD torque[BodyJoints];
  for (int i = 0; i < frames; ++i) {
    if (env.Status() != BodyRunning) break;
    env.HoldTorque(torque);
    BodyState& s = env.State();
    BodyParams& p = env.Params();
    FPD pts[9][2], ang[BodyBodies];
    BodyFk(s, p, pts, ang);
    fprintf(f, "%s[%.6f,%.6f,%.6f", i ? "," : "", (double)s.q[0], (double)s.q[1], (double)s.q[2]);
    for (int k = 0; k < BodyJoints; ++k) fprintf(f, ",%.6f", (double)s.q[3 + k]);
    const int slot[6] = {2, 3, 4, 6, 7, 8};
    for (int k = 0; k < 6; ++k) fprintf(f, ",%.6f,%.6f", (double)pts[slot[k]][0], (double)pts[slot[k]][1]);
    fprintf(f, ",%d]", (int)env.Metrics().contact_steps);
    env.StepControl(torque);
  }
  fprintf(f, "],\"status\":%d,\"frames_run\":%u,\"contact_steps\":%u,\"min_z\":%.6f}",
          (int)env.Status(), (unsigned)env.Metrics().frames,
          (unsigned)env.Metrics().contact_steps, (double)env.Metrics().min_z);
  fclose(f);
  printf("wrote %s frames=%u status=%d\n", path, (unsigned)env.Metrics().frames, (int)env.Status());
  return 0;
}
