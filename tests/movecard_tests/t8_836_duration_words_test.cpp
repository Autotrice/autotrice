/** @file t8_836_duration_words_test.cpp
 *  @brief t8-836: effect duration words with a reader: `UntilTheEndOfYourNextUpkeep` (Animate) and
 *         `ThisTurnAndNextTurn` (Effect). Each registers one expiry event and undoes with its resolve. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/effect_duration.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"dusk", "Name:Test Dusk\nManaCost:2\nTypes:Artifact\nA:AB$ Animate | Cost$ 0 | Defined$ Self | Power$ 2 | "
             "Toughness$ 2 | Types$ Creature | Duration$ UntilTheEndOfYourNextUpkeep\n"},
    {"mask", "Name:Test Mask\nManaCost:2\nTypes:Artifact\nA:AB$ Animate | Cost$ 0 | ValidTgts$ Creature | "
             "Keywords$ Flying | Duration$ UntilAnimatedFaceup\n"},
    {"cloak", "Name:Test Cloak\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ TargetOnly | Cost$ 0 | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DBAnimate\n"
              "SVar:DBAnimate:DB$ Animate | Defined$ Remembered | Keywords$ Flying | Duration$ UntilAnimatedFaceup | "
              "SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"net", "Name:Test Net\nManaCost:2 U\nTypes:Artifact\n"
            "A:AB$ Tap | Cost$ 0 | ValidTgts$ Creature | SubAbility$ DBEffect\n"
            "SVar:DBEffect:DB$ Effect | RememberObjects$ Targeted | StaticAbilities$ CantActivate | "
            "ForgetOnMoved$ Battlefield | Duration$ UntilTargetedUntaps\n"
            "SVar:CantActivate:Mode$ CantBeActivated | ValidCard$ Card.IsRemembered | ValidSA$ Activated\n"},
    {"truce", "Name:Test Truce\nManaCost:2\nTypes:Artifact\nA:AB$ Effect | Cost$ 0 | Stackable$ False | "
              "StaticAbilities$ STCantAttack | Duration$ ThisTurnAndNextTurn\n"
              "SVar:STCantAttack:Mode$ CantAttack | ValidCard$ Creature | Description$ Creatures can't attack.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Dusk", "main");
        deck.addCard("Test Truce", "main");
        deck.addCard("Test Mask", "main");
        deck.addCard("Test Net", "main");
        deck.addCard("Test Cloak", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DurationWordsTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_Card *put(Server_Player *player, const QString &name, bool faceDown = false)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                move.set_face_down(faceDown);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Activates @p source's first ability and resolves it.
    void activate(Server_Card *source, Server_Card *target = nullptr, Server_Player *by = nullptr)
    {
        if (!by) {
            by = players[0];
        }
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage activated;
        ASSERT_EQ(by->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
        Server_Card *ability = by->getZones().value(ZoneNames::STACK)->getCards().last();
        if (target) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(by->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(ability->getId());
            arrow.set_target_player_id(0);
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(target->getId());
            GameEventStorage arrowEvents;
            ASSERT_EQ(by->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
        }
        Command_ResolveCard resolve;
        resolve.set_card_id(ability->getId());
        GameEventStorage ges;
        ASSERT_EQ(by->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    }

    Response::ResponseCode undoResolve()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    void advance(int turns)
    {
        for (int i = 0; i < turns; ++i) {
            game->nextTurn();
        }
    }
};

bool supported(const char *text)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(text)).faces[0]);
    return !s.abilities.isEmpty() && s.abilities[0].supported;
}

} // namespace

TEST(DurationWordsRules, TheCardsScriptsAreSupported)
{
    EXPECT_TRUE(
        supported("Name:Test Dusk\nManaCost:2\nTypes:Artifact\nA:AB$ Animate | Cost$ 0 | Defined$ Self | Power$ 2 | "
                  "Toughness$ 2 | Types$ Creature | Duration$ UntilTheEndOfYourNextUpkeep\n"));
    EXPECT_TRUE(supported(
        "Name:Test Truce\nManaCost:2\nTypes:Sorcery\nA:SP$ Effect | Stackable$ False | StaticAbilities$ STCantAttack | "
        "Duration$ ThisTurnAndNextTurn\nSVar:STCantAttack:Mode$ CantAttack | ValidCard$ Creature\n"));
}

TEST(DurationWordsRules, UpkeepEndAndTwoTurnDurationsExpireOnTheirOwnMoment)
{
    using serverrules::Duration;
    using serverrules::DurationMoment;
    const Duration upkeep = serverrules::durationFrom(serverrules::toVariant(Duration::untilUpkeepEndOf(2, 5)));
    EXPECT_EQ(upkeep.kind, Duration::Kind::UntilUpkeepEnd);
    EXPECT_TRUE(serverrules::expiredAt(upkeep, {DurationMoment::UpkeepEnd, 2, 6}));
    EXPECT_FALSE(serverrules::expiredAt(upkeep, {DurationMoment::UpkeepEnd, 2, 5})) << "the turn it was made in";
    EXPECT_FALSE(serverrules::expiredAt(upkeep, {DurationMoment::UpkeepEnd, 1, 6})) << "someone else's upkeep";
    EXPECT_FALSE(serverrules::expiredAt(upkeep, {DurationMoment::UpkeepStart, 2, 6}));

    const Duration two = serverrules::durationFrom(serverrules::toVariant(Duration::thisAndNextTurn(5)));
    EXPECT_EQ(two.kind, Duration::Kind::ThisAndNextTurn);
    EXPECT_FALSE(serverrules::expiredAt(two, {DurationMoment::TurnEnd, 0, 5}));
    EXPECT_TRUE(serverrules::expiredAt(two, {DurationMoment::TurnEnd, 1, 6}));
}

TEST_F(DurationWordsTest, AnimateLastsThroughTheNextUpkeepAndEndsWhenItIsOver)
{
    startGame();
    Server_Card *dusk = put(players[0], "Test Dusk");
    activate(dusk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    advance(3); // my next turn
    ASSERT_EQ(game->getActivePlayer(), 0);
    game->setActivePhase(1 /* upkeep */);
    EXPECT_EQ(game->getEotBuffs().size(), 1) << "still there during the upkeep";
    game->setActivePhase(2 /* draw */);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationWordsTest, AnimateUpkeepIgnoresAnOpponentsUpkeepAndUndoesAsOneUnit)
{
    startGame();
    Server_Card *dusk = put(players[0], "Test Dusk");
    activate(dusk);
    advance(1);
    game->setActivePhase(1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationWordsTest, TwoTurnEffectEndsWithTheNextTurnAndUndoesAsOneUnit)
{
    startGame();
    Server_Card *truce = put(players[0], "Test Truce");
    activate(truce);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    advance(1); // the end of this turn
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "still holds through the next turn";
    advance(1); // the end of the next turn
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DurationWordsTest, TwoTurnEffectUndoesWithItsResolve)
{
    startGame();
    Server_Card *truce = put(players[0], "Test Truce");
    activate(truce);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DurationWordsTest, AnimateLastsWhileFaceDownAndEndsWhenTurnedUp)
{
    startGame();
    Server_Card *mask = put(players[0], "Test Mask");
    Server_Card *down = put(players[0], "Test Bear", true);
    ASSERT_TRUE(down->getFaceDown());
    activate(mask, down);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    advance(1);
    EXPECT_EQ(game->getEotBuffs().size(), 1) << "kept past the turn while it stays face down";
    Command_FlipCard flip;
    flip.set_zone(ZoneNames::TABLE);
    flip.set_card_id(down->getId());
    flip.set_face_down(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdFlipCard(flip, rc, ges), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationWordsTest, AnimateFaceDownBuffUndoesAsOneUnitAndSkipsAFaceUpPermanent)
{
    startGame();
    Server_Card *mask = put(players[0], "Test Mask");
    Server_Card *down = put(players[0], "Test Bear", true);
    activate(mask, down);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());

    Server_Card *up = put(players[0], "Test Bear");
    activate(mask, up);
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "already face up: nothing to last";
}

TEST(DurationWordsRules, UntilTargetedUntapsNeedsRememberedCards)
{
    EXPECT_TRUE(
        supported("Name:Test Net\nManaCost:2\nTypes:Artifact\nA:AB$ Tap | Cost$ 0 | ValidTgts$ Creature | "
                  "SubAbility$ DBEffect\nSVar:DBEffect:DB$ Effect | RememberObjects$ Targeted | "
                  "StaticAbilities$ CantActivate | ForgetOnMoved$ Battlefield | Duration$ UntilTargetedUntaps\n"
                  "SVar:CantActivate:Mode$ CantBeActivated | ValidCard$ Card.IsRemembered | ValidSA$ Activated\n"));
    EXPECT_FALSE(supported("Name:Test Net\nManaCost:2\nTypes:Artifact\nA:AB$ Tap | Cost$ 0 | ValidTgts$ Creature | "
                           "SubAbility$ DBEffect\nSVar:DBEffect:DB$ Effect | StaticAbilities$ CantActivate | "
                           "Duration$ UntilTargetedUntaps\n"
                           "SVar:CantActivate:Mode$ CantBeActivated | ValidCard$ Creature | ValidSA$ Activated\n"));
}

TEST_F(DurationWordsTest, TappedTargetHoldsTheEffectUntilItUntaps)
{
    startGame();
    Server_Card *net = put(players[0], "Test Net");
    Server_Card *bear = put(players[0], "Test Bear");
    activate(net, bear);
    ASSERT_TRUE(bear->getTapped());
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    advance(1); // an opponent's turn: the bear stays tapped, the effect outlives the turn
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    advance(2); // my untap step untaps the bear
    ASSERT_EQ(game->getActivePlayer(), 0);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DurationWordsTest, TappedTargetEffectUndoesWithItsResolve)
{
    startGame();
    Server_Card *net = put(players[0], "Test Net");
    Server_Card *bear = put(players[0], "Test Bear");
    activate(net, bear);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(DurationWordsTest, RememberedAnimateLastsWhileFaceDownAndEndsWhenTurnedUp)
{
    startGame();
    Server_Card *cloak = put(players[0], "Test Cloak");
    Server_Card *down = put(players[0], "Test Bear", true);
    activate(cloak, down);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_TRUE(game->getEotBuffs().first().whileFaceDown);
    advance(1);
    EXPECT_EQ(game->getEotBuffs().size(), 1) << "kept past the turn while it stays face down";
    Command_FlipCard flip;
    flip.set_zone(ZoneNames::TABLE);
    flip.set_card_id(down->getId());
    flip.set_face_down(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdFlipCard(flip, rc, ges), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DurationWordsTest, RememberedAnimateFaceDownUndoesAndSkipsAFaceUpPermanent)
{
    startGame();
    Server_Card *cloak = put(players[0], "Test Cloak");
    Server_Card *down = put(players[0], "Test Bear", true);
    activate(cloak, down);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());

    Server_Card *up = put(players[0], "Test Bear");
    activate(cloak, up);
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "already face up: nothing to last";
}

TEST_F(DurationWordsTest, TappedTargetEffectEndsWhenTheTargetLeavesTheBattlefield)
{
    startGame();
    Server_Card *net = put(players[0], "Test Net");
    Server_Card *bear = put(players[0], "Test Bear");
    activate(net, bear);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, grave, 0, 0), Response::RespOk);
    game->nextTurn();
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "nothing left to hold: the effect must not linger";
}

TEST_F(DurationWordsTest, TwoTurnEffectIsNotCutShortByAConcededSeat)
{
    startGame();
    Server_Card *truce = put(players[0], "Test Truce");
    activate(truce);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    Command_Concede concede;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdConcede(concede, rc, ges), Response::RespOk);
    if (game->getActivePlayer() != 0) {
        GTEST_SKIP() << "conceding moved the turn";
    }
    advance(1); // the end of this turn: the conceded seat's turn is passed over, not played
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "the next real turn has not happened yet";
    advance(1);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DurationWordsTest, AnimateUpkeepFollowsTheAbilitysControllerNotTheOwner)
{
    startGame();
    Server_Card *dusk = put(players[0], "Test Dusk");
    Server_CardZone *from = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *to = players[1]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(dusk->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, from, {&move}, to, 0, 0), Response::RespOk);
    Server_Card *stolen = to->getCards().last();
    activate(stolen, nullptr, players[1]);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().duration.playerId, 1);
    advance(1); // the controller's turn
    ASSERT_EQ(game->getActivePlayer(), 1);
    game->setActivePhase(1);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePhase(2);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}
