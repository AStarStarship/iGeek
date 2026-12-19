// Copyright AStarship <https://astarship.net>.
namespace iGeekTest {
using namespace ::_;
using namespace iGeek;

inline const CHA* iGeekRelease(const CHA* args) {
  // The release seam is the final sown test pass: it runs the complete
  // tree of every world's checks in one pass.
  return TTestTree<Core, MazeWorldTest::MazeWorld, Arm2DTest::Arm2D,
    BikeWorldTest::BikeWorld, CarWorldTest::CarWorld,
    ArmTest::Arm,
    CardsWorldTest::CardsWorld, ClassicalTest::Classical,
    PacWorldTest::PacWorld,
    PolygonWorldTest::PolygonWorld,
    PrisonerWorldTest::PrisonerWorld, SpaceWorldTest::SpaceWorld,
    SudokuWorldTest::SudokuWorld, TileWorldTest::TileWorld,
    TypingWorldTest::TypingWorld,
    iGeekGymTest::Gym,
    BoatWorldTest::BoatWorld,
    DroneWorld2DTest::DroneWorld2D,
    TerminalWorldTest::TerminalWorld,
    BodyWorldTest::BodyWorld>(args);
}

}  //< namespace iGeekTest
