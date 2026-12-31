/** @file repl_moved_2_test.cpp
 *  @brief REPLACE-MOVED-2: global "enter tapped" lines and the other Moved/Untap/DamageDone/CreateToken replacement
 * shapes. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/effect_support_move_verdict.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is defined by the grouped movecard test target; defining it here would be a duplicate symbol.

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"kismet",
     "Name:Test Kismet\nManaCost:3 W\nTypes:Enchantment\n"
     "R:Event$ Moved | ValidCard$ Artifact.OppCtrl,Creature.OppCtrl,Land.OppCtrl | Destination$ Battlefield | "
     "ReplaceWith$ ETBTapped | "
     "ReplacementResult$ Updated | ActiveZones$ Battlefield | Description$ Opponents' permanents enter tapped.\n"
     "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"orb", "Name:Test Orb\nManaCost:2\nTypes:Artifact\n"
            "R:Event$ Moved | ValidCard$ Permanent | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
            "ReplacementResult$ Updated | "
            "ActiveZones$ Battlefield | Description$ Permanents enter tapped.\n"
            "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"cause", "Name:Test Cause\nManaCost:2\nTypes:Artifact\n"
              "R:Event$ Moved | ValidCard$ Creature | ValidCause$ LandAbility.OppCtrl | Destination$ Battlefield | "
              "ReplaceWith$ ETBTapped | "
              "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
              "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"stunner", "Name:Test Stunner\nManaCost:3\nTypes:Creature Golem\nPT:3/3\n"
                "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
                "ReplacementResult$ Updated | Description$ Enters tapped with two stun counters.\n"
                "SVar:ETBTapped:DB$ Tap | Defined$ Self | ETB$ True | SubAbility$ DBAddCounter\n"
                "SVar:DBAddCounter:DB$ PutCounter | Defined$ Self | ETB$ True | CounterType$ STUN | CounterNum$ 2\n"},
    {"outpost", "Name:Test Outpost\nManaCost:0\nTypes:Land\n"
                "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ PayBeforeETB | "
                "Description$ If CARDNAME would enter, sacrifice a Forest instead.\n"
                "SVar:PayBeforeETB:DB$ Sacrifice | SacValid$ Forest | Defined$ You | RememberSacrificed$ True | "
                "SubAbility$ MoveToGraveyard\n"
                "SVar:MoveToGraveyard:DB$ ChangeZone | Defined$ Self | Origin$ Stack | Destination$ Graveyard\n"},
    // S5c: standing BeginPhase skips.
    {"slow", "Name:Test Slow\nManaCost:2\nTypes:Enchantment\n"
             "R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Upkeep | Skip$ True | "
             "Description$ Skip your upkeep step.\n"},
    {"hub", "Name:Test Hub\nManaCost:2\nTypes:Artifact\n"
            "R:Event$ BeginPhase | ActiveZones$ Battlefield | Phase$ Upkeep | Skip$ True | "
            "Description$ Players skip their upkeep steps.\n"},
    {"stasis", "Name:Test Stasis\nManaCost:2 U\nTypes:Enchantment\n"
               "R:Event$ BeginPhase | ActiveZones$ Battlefield | Phase$ Untap | Skip$ True | "
               "Description$ Players skip their untap steps.\n"},
    {"slayer", "Name:Test Slayer\nManaCost:2\nTypes:Artifact\n"
               "R:Event$ Moved | ValidLKI$ Creature.DamagedBy | Destination$ Graveyard | ActiveZones$ Battlefield | "
               "ReplaceWith$ DBExile\n"
               "SVar:DBExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Battlefield | Destination$ Exile\n"},
    {"booster", "Name:Test Booster\nManaCost:2\nTypes:Enchantment\n"
                "R:Event$ Moved | ValidCard$ Creature.IsRemembered | Destination$ Battlefield | "
                "ReplaceWith$ DBPutP1P1 | ReplacementResult$ Updated\n"
                "SVar:DBPutP1P1:DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | "
                "CounterNum$ 2 | SubAbility$ DBExile\n"
                "SVar:DBExile:DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Exile\n"},
    // Wheel of Sun and Moon's line (#2304).
    {"wheel", "Name:Test Wheel\nManaCost:G W\nTypes:Enchantment\n"
              "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card.!token+OwnedBy "
              "Player.EnchantedBy | ReplaceWith$ Reveal\n"
              "SVar:Reveal:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Library | "
              "Defined$ ReplacedCard | LibraryPosition$ -1 | Reveal$ True | Shuffle$ False\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Rock", "Test Kismet", "Test Orb", "Test Cause",
                             "Test Stunner", "Test Slow", "Test Hub", "Test Stasis", "Test Slayer", "Test Wheel"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplaceMoved2Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library onto the battlefield. With @p endCommand false the
    /// move stays part of the command in progress, so the next put enters simultaneously with it.
    Server_Card *put(Server_Player *player, const QString &name, bool endCommand = true)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    if (endCommand) {
                        game->applyEnterReplacements(ges);
                        game->clearTriggerEvents(); // the command ends: later moves are not simultaneous with it
                    }
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

} // namespace

TEST_F(ReplaceMoved2Test, AGlobalEntersTappedLineTapsOnlyTheMatchingOpponentPermanents)
{
    startGame();
    put(players[0], "Test Kismet");
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *theirRock = put(players[1], "Test Rock");
    Server_Card *theirLand = put(players[1], "Forest");
    EXPECT_FALSE(mine->getTapped());
    EXPECT_TRUE(theirs->getTapped());
    EXPECT_TRUE(theirRock->getTapped());
    EXPECT_TRUE(theirLand->getTapped());
}

TEST_F(ReplaceMoved2Test, TheLineBelongsToItsHoldersController)
{
    startGame();
    put(players[1], "Test Kismet"); // player 1 holds it: player 0's permanents enter tapped
    EXPECT_TRUE(put(players[0], "Test Bear")->getTapped());
    EXPECT_FALSE(put(players[1], "Test Bear")->getTapped());
}

TEST_F(ReplaceMoved2Test, AnUnrestrictedLineTapsEveryOtherPermanentButNotItsOwnHolder)
{
    startGame();
    Server_Card *orb = put(players[0], "Test Orb");
    // MTG 614.12: a line covering a general set of permanents doesn't apply to its own card as it enters.
    EXPECT_FALSE(orb->getTapped());
    EXPECT_TRUE(put(players[0], "Test Bear")->getTapped());
    EXPECT_TRUE(put(players[1], "Forest")->getTapped());
}

TEST_F(ReplaceMoved2Test, APermanentEnteringWithTheHolderIsNotTapped)
{
    startGame();
    Server_Card *orb = put(players[0], "Test Orb", false);
    Server_Card *bear = put(players[0], "Test Bear"); // MTG 614.12: entered together with the Orb
    EXPECT_FALSE(orb->getTapped());
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(ReplaceMoved2Test, TheLineIsGoneOnceItsHolderLeavesTheBattlefield)
{
    startGame();
    Server_Card *kismet = put(players[0], "Test Kismet");
    CardToMove move;
    move.set_card_id(kismet->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_FALSE(put(players[1], "Test Bear")->getTapped());
}

TEST_F(ReplaceMoved2Test, NothingIsTappedWithAutomationOff)
{
    startGame(false);
    put(players[0], "Test Kismet");
    EXPECT_FALSE(put(players[1], "Test Bear")->getTapped());
}

TEST_F(ReplaceMoved2Test, ACauseFilteredLineIsRead)
{
    const auto lookup = server.library.find(QStringLiteral("Test Cause"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces.at(0);
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements.first());
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::EntersTappedLine);
    EXPECT_EQ(spec.enterTapped.causes, QStringList{"LandAbility.OppCtrl"});
    // The cause is judged from the move: an opponent's land play matches, the holder's own does not.
    EXPECT_EQ(rules::ReplacementSpec::matchEnterCause(spec.enterTapped.causes, QStringLiteral("Hand"), true, false),
              rules::Match::Yes);
    EXPECT_EQ(rules::ReplacementSpec::matchEnterCause(spec.enterTapped.causes, QStringLiteral("Hand"), true, true),
              rules::Match::No);
    // A cause the server does not track keeps the line manual.
    EXPECT_EQ(rules::ReplacementSpec::matchEnterCause({QStringLiteral("LandAbility.MayPlaySource")},
                                                      QStringLiteral("Exile"), true, true),
              rules::Match::Unknown);
}

TEST_F(ReplaceMoved2Test, AnEntersTappedWithStunCountersLineIsAppliedNotRefused)
{
    const auto lookup = server.library.find(QStringLiteral("Test Stunner"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces.at(0);
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements.first());
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(spec.enterTapped.counterType, QStringLiteral("STUN"));
    EXPECT_EQ(spec.enterTapped.counterCount, 2);
}

TEST_F(ReplaceMoved2Test, StunCountersEnterTappedAndHoldThePermanentThroughOneUntapStepEach)
{
    startGame();
    const int stun = Server_Card::canonicalCounterId(QStringLiteral("stun"));
    Server_Card *golem = put(players[0], "Test Stunner");
    ASSERT_NE(golem, nullptr);
    EXPECT_TRUE(golem->getTapped());
    EXPECT_EQ(golem->getCounter(stun), 2);

    game->setActivePlayer(1);
    EXPECT_EQ(golem->getCounter(stun), 2); // not its controller's untap step
    game->setActivePlayer(0);
    EXPECT_TRUE(golem->getDoesntUntap());
    EXPECT_EQ(golem->getCounter(stun), 1);
    game->setActivePhase(1);
    EXPECT_FALSE(golem->getDoesntUntap()); // the hold lasts only through the untap step
    EXPECT_TRUE(golem->getTapped());

    game->setActivePlayer(1);
    game->setActivePlayer(0);
    EXPECT_TRUE(golem->getDoesntUntap());
    EXPECT_EQ(golem->getCounter(stun), 0);
    game->setActivePhase(1);

    // No stun counter left: the third untap step is the ordinary one.
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    EXPECT_FALSE(golem->getDoesntUntap());
    EXPECT_EQ(golem->getCounter(stun), 0);
}

TEST_F(ReplaceMoved2Test, StunCountersDoNothingWithAutomationOff)
{
    startGame(false);
    const int stun = Server_Card::canonicalCounterId(QStringLiteral("stun"));
    Server_Card *golem = put(players[0], "Test Stunner");
    ASSERT_NE(golem, nullptr);
    golem->setTapped(true);
    golem->setCounter(stun, 2);
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    EXPECT_FALSE(golem->getDoesntUntap());
    EXPECT_EQ(golem->getCounter(stun), 2);
}

// S5c: a standing BeginPhase skip is applied for any step, by the line's controller or for every player.
TEST_F(ReplaceMoved2Test, AStandingUpkeepSkipSkipsTheStep)
{
    startGame();
    put(players[0], "Test Slow");
    game->setActivePlayer(0);
    game->setActivePhase(0);
    game->setActivePhase(1);
    EXPECT_EQ(game->getActivePhase(), 2);
}

TEST_F(ReplaceMoved2Test, AGlobalUpkeepSkipAppliesToAnyPlayersStep)
{
    startGame();
    put(players[1], "Test Hub");
    game->setActivePlayer(0);
    game->setActivePhase(0);
    game->setActivePhase(1);
    EXPECT_EQ(game->getActivePhase(), 2);
}

TEST_F(ReplaceMoved2Test, ASkipOfAnotherStepLeavesThisOne)
{
    startGame();
    put(players[0], "Test Slow");
    game->setActivePlayer(0);
    game->setActivePhase(0);
    game->setActivePhase(3);
    EXPECT_EQ(game->getActivePhase(), 3);
}

TEST_F(ReplaceMoved2Test, AnUntapStepSkipLeavesPermanentsTapped)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    bear->setTapped(true);
    put(players[0], "Test Stasis");
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    EXPECT_TRUE(bear->getTapped());
}

// T5B: `Creature.DamagedBy` is read from this turn's damage record when the card would die.
TEST_F(ReplaceMoved2Test, ADyingCreatureDamagedByTheHolderIsExiled)
{
    startGame();
    Server_Card *slayer = put(players[0], "Test Slayer");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(slayer, nullptr);
    ASSERT_NE(bear, nullptr);
    const QList<Server_Player *> all = {players[0], players[1]};
    const auto verdict = [&]() {
        return effectsupport::moveVerdict(server.library, all, bear, players[1], players[1],
                                          QStringLiteral("Battlefield"), QStringLiteral("Graveyard"));
    };
    EXPECT_TRUE(verdict().zone.isEmpty()); // no damage this turn: nothing replaces the move
    game->noteDamagedBy({bear->getSerial(), bear->getZoneChanges()}, {slayer->getSerial(), slayer->getZoneChanges()});
    const effectsupport::MoveVerdict redirected = verdict();
    EXPECT_EQ(redirected.blocker, nullptr);
    EXPECT_EQ(redirected.zone, QString(ZoneNames::EXILE));
}

TEST_F(ReplaceMoved2Test, ADyingCreatureDamagedByAnotherSourceIsNotExiled)
{
    startGame();
    Server_Card *slayer = put(players[0], "Test Slayer");
    Server_Card *other = put(players[0], "Test Rock");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(slayer, nullptr);
    ASSERT_NE(other, nullptr);
    ASSERT_NE(bear, nullptr);
    game->noteDamagedBy({bear->getSerial(), bear->getZoneChanges()}, {other->getSerial(), other->getZoneChanges()});
    const effectsupport::MoveVerdict verdict =
        effectsupport::moveVerdict(server.library, {players[0], players[1]}, bear, players[1], players[1],
                                   QStringLiteral("Battlefield"), QStringLiteral("Graveyard"));
    EXPECT_EQ(verdict.blocker, nullptr);
    EXPECT_TRUE(verdict.zone.isEmpty());
}

// #2304: `OwnedBy Player.EnchantedBy` reads the player the line's holder enchants: that player's cards go to the
// bottom of their library, and nobody else's move is replaced (or left to the player).
TEST_F(ReplaceMoved2Test, TheEnchantedPlayersDyingCardsGoToTheLibraryBottom)
{
    startGame();
    Server_Card *wheel = put(players[0], "Test Wheel");
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_NE(wheel, nullptr);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    wheel->setEnchantedPlayerId(players[1]->getPlayerId());
    const QList<Server_Player *> all = {players[0], players[1]};
    const effectsupport::MoveVerdict redirected =
        effectsupport::moveVerdict(server.library, all, theirs, players[1], players[1], QStringLiteral("Battlefield"),
                                   QStringLiteral("Graveyard"));
    EXPECT_EQ(redirected.blocker, nullptr);
    EXPECT_EQ(redirected.redirector, wheel);
    EXPECT_EQ(redirected.zone, QString(ZoneNames::DECK));
    EXPECT_EQ(redirected.libraryPosition, -1);
    const effectsupport::MoveVerdict untouched = effectsupport::moveVerdict(
        server.library, all, mine, players[0], players[0], QStringLiteral("Battlefield"), QStringLiteral("Graveyard"));
    EXPECT_EQ(untouched.blocker, nullptr);
    EXPECT_TRUE(untouched.zone.isEmpty());
}

// The two forms below are backlog (8 cards each by body, under the ten that earns a slice): they must stay refused.
TEST_F(ReplaceMoved2Test, PayBeforeEtbStaysManual)
{
    const auto lookup = server.library.find(QStringLiteral("Test Outpost"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces.at(0);
    EXPECT_EQ(rules::ReplacementSpec::parse(face, face.replacements.first()).kind, rules::ReplacementSpec::Unsupported);
}

TEST_F(ReplaceMoved2Test, ACounterBodyWithAFollowUpStaysManual)
{
    const auto lookup = server.library.find(QStringLiteral("Test Booster"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces.at(0);
    EXPECT_EQ(rules::ReplacementSpec::parse(face, face.replacements.first()).kind, rules::ReplacementSpec::Unsupported);
}
