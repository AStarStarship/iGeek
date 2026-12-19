// Copyright AStarship <https://astarship.net>.
#include "../../Worlds/Cards/Card.hxx"
#include "../../Worlds/Cards/CardStack.hxx"
#include "../../Worlds/Cards/Deck.hxx"
#include "../../Worlds/Cards/Hand.hxx"
#include "../../Worlds/Cards/Player.hxx"
#include "../../Worlds/Cards/Dealer.hxx"
#include "../../Worlds/Cards/Blackjack.hxx"
#include "../../Worlds/Cards/BlackjackGym.hxx"
#include "../../Worlds/Cards/BlackjackEnv.hxx"
#include "01.Core.hxx"
/* 02..06 were never included, so the whole PPO/policy seam was dead code: the
   training path had no suite coverage and a red PPO check could not be seen. */
#include "05.PPO.hxx"
#include "07.Release.hxx"
namespace CardsWorldTest {
using namespace ::_;
using namespace iGeek;

inline const CHA* CardsWorld(const CHA* args) {
  #if _Seam == _iGeekCardsWorldRelease
    return Release(args);
  #else
    return TTestTree<Core>(args);
  #endif
}
}
