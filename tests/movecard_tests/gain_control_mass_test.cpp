/** @file choose_direction_test.cpp
 *  @brief CHOOSE-DIRECTION and GAINCONTROL-DIRECTION: the support checks, the left/right pick, each player gaining
 *         the next player's matching permanents (attachments stay attached), and undo. GAINCONTROL-OWNER:
 *         `ChangeController$ CardOwner` gives them back. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"seize", "Name:Test Seize\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ GainControl | AllValid$ Creature.OppCtrl | NewController$ You\n"},
    {"threaten", "Name:Test Threaten All\nManaCost:1 U\nTypes:Sorcery\n"
                 "A:SP$ GainControl | AllValid$ Creature | Untap$ True | AddKWs$ Haste | LoseControl$ EOT\n"},
    {"gift", "Name:Test Gift\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ GainControl | ValidTgts$ Opponent | AllValid$ Creature | NewController$ TargetedPlayer | "
             "Untap$ True | AddKWs$ Haste | LoseControl$ EOT\n"},
    {"tyrant", "Name:Test Tyrant\nTypes:Enchantment\n"
               "T:Mode$ DamageDone | ValidTarget$ Player | TriggerZones$ Battlefield | Execute$ TrigTake\n"
               "SVar:TrigTake:DB$ GainControl | AllValid$ Artifact.ControlledBy TriggeredTarget | NewController$ You\n"},
    {"ping", "Name:Test Ping\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"bear", "Name:Test Bear\nManaCost:1 U\nTypes:Creature Bear\nPT:2/2\n"},
    {"field", "Name:Test Field\nManaCost:1 U\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Seize", "Test Threaten All", "Test Gift", "Test Bear", "Test Field", "Test Tyrant",
                                 "Test Ping", "Test Relic"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class GainControlMassTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 3; ++i) {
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

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// Whether @p card is on @p player's battlefield.
    static bool controls(Server_Player *player, Server_Card *card)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().contains(card);
    }
};

namespace
{
Server_CardZone *table(Server_Player *p)
{
    return p->getZones().value(ZoneNames::TABLE);
}

void aimAtPlayer(Server_Player *caster, Server_Card *spell, Server_Player *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(caster->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getPlayerId());
    cmd.set_target_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
}
} // namespace

TEST_F(GainControlMassTest, TheCasterTakesOnlyTheMatchingPermanentsOfEveryOpponentAndUndoReturnsThem)
{
    EXPECT_EQ(rules::checkAbilityLink(
                  rules::ScriptAbility::parse("SP$ GainControl | AllValid$ Creature.OppCtrl | NewController$ You")),
              QStringList{});
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *land = put(players[1], "Test Field", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Seize", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[0], bear1));
    EXPECT_TRUE(controls(players[0], bear2));
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_TRUE(controls(players[1], land)) << "a land is not a creature";
    EXPECT_FALSE(controls(players[1], bear1));
    EXPECT_FALSE(controls(players[2], bear2));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[1], bear1));
    EXPECT_TRUE(controls(players[2], bear2));
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_TRUE(controls(players[1], land));
}

TEST_F(GainControlMassTest, NothingMatchingChangesNothing)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *land = put(players[1], "Test Field", ZoneNames::TABLE);
    const int before = table(players[1])->getCards().size();
    Server_Card *spell = put(players[0], "Test Seize", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_TRUE(controls(players[1], land));
    EXPECT_EQ(table(players[1])->getCards().size(), before);
}

TEST_F(GainControlMassTest, UntilEndOfTurnUntapsTakesEveryCreatureAndGivesThemBack)
{
    startGame();
    Server_Card *bear1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = put(players[2], "Test Bear", ZoneNames::TABLE);
    bear1->setTapped(true);
    Server_Card *spell = put(players[0], "Test Threaten All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[0], bear1));
    EXPECT_TRUE(controls(players[0], bear2));
    EXPECT_FALSE(bear1->getTapped()) << "Untap$ True";
    effecthandlers::returnGainedControl(*game);
    EXPECT_TRUE(controls(players[1], bear1));
    EXPECT_TRUE(controls(players[2], bear2));
}

TEST_F(GainControlMassTest, UndoBeforeTheEndOfTurnTakesNothingBackTwice)
{
    startGame();
    Server_Card *bear1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear1->setTapped(true);
    Server_Card *spell = put(players[0], "Test Threaten All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[1], bear1));
    EXPECT_TRUE(bear1->getTapped()) << "undo taps it again";
    effecthandlers::returnGainedControl(*game);
    EXPECT_TRUE(controls(players[1], bear1));
    EXPECT_FALSE(controls(players[0], bear1));
}

TEST_F(GainControlMassTest, OwnTappedMatchingCreatureIsUntappedGetsHasteAndStaysPutUntilTheTurnEnds)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    mine->setTapped(true);
    theirs->setTapped(true);
    Server_Card *spell = put(players[0], "Test Threaten All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_FALSE(mine->getTapped()) << "Untap$ True also untaps the caster's own matching creature";
    EXPECT_TRUE(game->eotKeywordsOf(0, mine->getId()).contains("Haste"));
    EXPECT_TRUE(controls(players[0], theirs));
    EXPECT_FALSE(theirs->getTapped());
    EXPECT_TRUE(game->eotKeywordsOf(0, theirs->getId()).contains("Haste")) << "the taken creature has haste too";
    game->setActivePlayer(1);
    EXPECT_TRUE(controls(players[0], mine)) << "the caster's own creature never changes hands";
    EXPECT_TRUE(game->eotKeywordsOf(0, mine->getId()).isEmpty()) << "haste ends with the turn";
    EXPECT_TRUE(controls(players[1], theirs)) << "the taken creature is returned";
    EXPECT_TRUE(game->eotKeywordsOf(0, theirs->getId()).isEmpty());
    EXPECT_TRUE(game->eotKeywordsOf(1, theirs->getId()).isEmpty()) << "and has lost haste";
}

TEST_F(GainControlMassTest, OnlyTheCasterHavingMatchingCreaturesStillUntapsThem)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    mine->setTapped(true);
    Server_Card *spell = put(players[0], "Test Threaten All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_FALSE(mine->getTapped());
    EXPECT_TRUE(game->eotKeywordsOf(0, mine->getId()).contains("Haste"));
}

TEST_F(GainControlMassTest, OwnNonMatchingPermanentIsUntouched)
{
    startGame();
    Server_Card *land = put(players[0], "Test Field", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    land->setTapped(true);
    Server_Card *spell = put(players[0], "Test Threaten All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(land->getTapped()) << "a land is not a creature";
    EXPECT_TRUE(game->eotKeywordsOf(0, land->getId()).isEmpty());
    EXPECT_TRUE(controls(players[0], theirs));
}

TEST_F(GainControlMassTest, UndoRestoresTappedStateAndRemovesHasteForOwnAndTakenCreatures)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    mine->setTapped(true);
    theirs->setTapped(true);
    Server_Card *spell = put(players[0], "Test Threaten All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(mine->getTapped());
    EXPECT_TRUE(theirs->getTapped());
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_TRUE(controls(players[1], theirs));
    EXPECT_TRUE(game->eotKeywordsOf(0, mine->getId()).isEmpty());
    EXPECT_TRUE(game->eotKeywordsOf(0, theirs->getId()).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(GainControlMassTest, NewControllerTargetedPlayerTakesEveryMatchAndUndoReturnsEachToItsController)
{
    // #2306: `NewController$ TargetedPlayer` hands the mass matches to the targeted player, not to the caster.
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(
                  "SP$ GainControl | ValidTgts$ Opponent | AllValid$ Creature | NewController$ TargetedPlayer")),
              QStringList{});
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *targets = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Gift", ZoneNames::STACK);
    aimAtPlayer(players[0], spell, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[1], mine)) << "the targeted player takes the caster's creature";
    EXPECT_TRUE(controls(players[1], targets));
    EXPECT_TRUE(controls(players[1], other)) << "and the third player's";
    EXPECT_FALSE(controls(players[0], mine));
    EXPECT_FALSE(controls(players[2], other));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_TRUE(controls(players[1], targets));
    EXPECT_TRUE(controls(players[2], other));
}

TEST_F(GainControlMassTest, NewControllerTargetedPlayerUntapsAndHastesItsOwnCardsAndUndoRestoresThem)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *targets = put(players[1], "Test Bear", ZoneNames::TABLE);
    targets->setTapped(true);
    Server_Card *spell = put(players[0], "Test Gift", ZoneNames::STACK);
    aimAtPlayer(players[0], spell, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[1], targets)) << "already the taker's: it stays put";
    EXPECT_FALSE(targets->getTapped()) << "Untap$ True still applies";
    EXPECT_TRUE(game->eotKeywordsOf(1, targets->getId()).contains("Haste"));
    EXPECT_TRUE(controls(players[1], mine));
    EXPECT_TRUE(game->eotKeywordsOf(1, mine->getId()).contains("Haste"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[0], mine));
    EXPECT_TRUE(controls(players[1], targets));
    EXPECT_TRUE(targets->getTapped()) << "undo taps it again";
    EXPECT_TRUE(game->eotKeywordsOf(1, targets->getId()).isEmpty());
    EXPECT_TRUE(game->eotKeywordsOf(1, mine->getId()).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(GainControlMassTest, ControlledByTriggeredTargetTakesOnlyTheDamagedPlayersArtifacts)
{
    startGame();
    put(players[0], "Test Tyrant", ZoneNames::TABLE);
    Server_Card *hit = put(players[1], "Test Relic", ZoneNames::TABLE);
    Server_Card *spared = put(players[2], "Test Relic", ZoneNames::TABLE);
    Server_Card *ping = put(players[0], "Test Ping", ZoneNames::STACK);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(ping->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], ping, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage taken;
    ASSERT_EQ(resolve(players[0], offer, taken), Response::RespOk) << refusalOf(taken).toStdString();
    EXPECT_TRUE(controls(players[0], hit));
    EXPECT_TRUE(controls(players[2], spared));
}

} // namespace
