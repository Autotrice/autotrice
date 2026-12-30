/** @file t8_479_gate_counted_for_the_card_that_entered_test.cpp
 *  @brief T8-479: `CheckOnTriggeredCard$` on an entering trigger is counted for the card that entered (the land), so
 *         its gate reads `CardController` as that card's controller. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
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
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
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

// The host's trigger mirrors Tunnel Ignus / Confounding Conundrum: whenever a land enters under an opponent's control,
// if that player had another land enter this turn, the effect hits that player. `CardController` in the count means
// the controller of the entering land.
const char *kScripts[][2] = {
    {"gate_host", "Name:Gate Host\nManaCost:1\nTypes:Enchantment\n"
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.OppCtrl | "
                  "CheckOnTriggeredCard$ X GT1 | TriggerZones$ Battlefield | Execute$ TrigDamage | "
                  "TriggerDescription$ Whenever a land enters under an opponent's control, if that player had another "
                  "land enter this turn, CARDNAME deals 3 damage to that player.\n"
                  "SVar:TrigDamage:DB$ DealDamage | Defined$ TriggeredCardController | NumDmg$ 3\n"
                  "SVar:X:Count$ThisTurnEntered_Battlefield_Land.ControlledBy CardController\n"},
    {"test_land", "Name:Test Land\nManaCost:0\nTypes:Land\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Gate Host", "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Land", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8479GateCountedForTheCardThatEnteredTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// One client command moving @p cards together from @p from to the same player's @p to.
    Response::ResponseCode
    moveCards(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        return send(player, command);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The triggers offered to @p player (tokens on their stack that are not abilities).
    static QList<Server_Card *> triggerOffers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Puts a Test Land into @p player's hand and plays it onto the battlefield (the offer path a real land play uses).
    Server_Card *enterLand(Server_Player *player)
    {
        Server_Card *land = put(player, "Test Land", ZoneNames::HAND);
        if (!land) {
            return nullptr;
        }
        EXPECT_EQ(moveCards(player, {land}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        return land;
    }

    /// The triggers @p player's offers stand for: identical triggers from one batch share one token.
    static int memberCount(Server_Player *player)
    {
        int members = 0;
        for (const Server_Card *offer : triggerOffers(player)) {
            members += offer->getOfferCount();
        }
        return members;
    }

    static int lifeOf(Server_Player *player)
    {
        const Server_Counter *life = player->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr);
        return life ? life->getCount() : 0;
    }
};

// The trigger itself: an entering trigger reads the gate, and the gate is marked as counted for the event card.
TEST(T8479TriggerSpec, EnteringTriggerReadsTheGateForTheEventCard)
{
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.OppCtrl | "
                       "CheckOnTriggeredCard$ X GT1 | Execute$ Y")));
    EXPECT_TRUE(spec.gate.hasSVarCheck);
    EXPECT_EQ(spec.gate.svarName, QStringLiteral("X"));
    EXPECT_TRUE(spec.gate.eventCardSource);
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(QStringLiteral(", ")).toStdString();
}

// A move that neither enters nor leaves the battlefield has no card to judge the gate on: manual.
TEST(T8479TriggerSpec, OtherMovesKeepTheGateManual)
{
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ ChangesZone | Origin$ Graveyard | Destination$ Exile | ValidCard$ Card.Self | "
                       "CheckOnTriggeredCard$ X GE4 | Execute$ Y")));
    EXPECT_FALSE(spec.gate.hasSVarCheck);
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-param:ChangesZone.CheckOnTriggeredCard")))
        << spec.unsupported.join(QStringLiteral(", ")).toStdString();
}

// The made-up host is fully automated, gate included: no reason may keep it manual.
TEST(T8479TriggerSpec, HostTriggerIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[0][1]));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ": "
                                       << ability.reasons.join(QStringLiteral(", ")).toStdString();
    }
}

// The count sees both entered lands for the entering land's controller, and the gate holds when read for the second
// land (the entering land is already in the count).
TEST_F(T8479GateCountedForTheCardThatEnteredTest, GateSeesTheEnteringLandInTheCount)
{
    startGame();
    Server_Card *host = put(players[0], "Gate Host");
    Server_Card *land1 = enterLand(players[1]);
    Server_Card *land2 = enterLand(players[1]);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(land1, nullptr);
    ASSERT_NE(land2, nullptr);
    const auto lookup = server.library.find(QStringLiteral("Gate Host"));
    ASSERT_TRUE(lookup);
    const rules::CardFace &face = lookup.script->faces[lookup.face];
    rules::BoardView board;
    board.turnHistory = game->getTurnHistory();
    board.viewerId = players[1]->getPlayerId();
    const rules::CountExpr expr = rules::CountExpr::parseAmount(QStringLiteral("X"), face.svars);
    EXPECT_TRUE(expr.isSupported()) << expr.unsupported.join(QStringLiteral(", ")).toStdString();
    EXPECT_EQ(expr.evaluate(board), std::optional<int>(2));
    // The gate itself, with the same source and event card the offer passes.
    const rules::TriggerSpec spec = rules::cachedTriggerSpec(face, face.triggers.first());
    EXPECT_EQ(serverrules::phaseGateHolds(game, server.library, spec, face, players[0], host, land2, nullptr),
              rules::Match::Yes);
}

// The first land of the turn is not "another land": X is 1, GT1 is false.
TEST_F(T8479GateCountedForTheCardThatEnteredTest, FirstOpponentLandDoesNotTrigger)
{
    startGame();
    ASSERT_NE(put(players[0], "Gate Host"), nullptr);
    ASSERT_NE(enterLand(players[1]), nullptr);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

// The second land under the same opponent: X counts the entering land too, so it is 2 and the trigger is offered.
TEST_F(T8479GateCountedForTheCardThatEnteredTest, SecondLandOfTheSameOpponentTriggers)
{
    startGame();
    ASSERT_NE(put(players[0], "Gate Host"), nullptr);
    ASSERT_NE(enterLand(players[1]), nullptr);
    ASSERT_NE(enterLand(players[1]), nullptr);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
}

// One land each from two different opponents is one land per player, not two.
TEST_F(T8479GateCountedForTheCardThatEnteredTest, OneLandFromEachOpponentDoesNotTrigger)
{
    startGame();
    ASSERT_NE(put(players[0], "Gate Host"), nullptr);
    ASSERT_NE(enterLand(players[1]), nullptr);
    ASSERT_NE(enterLand(players[2]), nullptr);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

// Your own lands are not "under an opponent's control".
TEST_F(T8479GateCountedForTheCardThatEnteredTest, YourOwnLandsDoNotTrigger)
{
    startGame();
    ASSERT_NE(put(players[0], "Gate Host"), nullptr);
    ASSERT_NE(enterLand(players[0]), nullptr);
    ASSERT_NE(enterLand(players[0]), nullptr);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());
}

// Two lands moved together under one opponent: both are in the turn history when the gate is read, so both triggers
// are made (identical ones share one offer token, which counts both).
TEST_F(T8479GateCountedForTheCardThatEnteredTest, TwoLandsAtOnceTriggerTwice)
{
    startGame();
    ASSERT_NE(put(players[0], "Gate Host"), nullptr);
    Server_Card *a = put(players[1], "Test Land", ZoneNames::HAND);
    Server_Card *b = put(players[1], "Test Land", ZoneNames::HAND);
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    ASSERT_EQ(moveCards(players[1], {a, b}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 2);
}

// The offered trigger resolves its effect for the player who controlled the entering land, and the gate holds again
// at resolution (the land is still there).
TEST_F(T8479GateCountedForTheCardThatEnteredTest, OfferedTriggerResolvesTheEffect)
{
    startGame();
    ASSERT_NE(put(players[0], "Gate Host"), nullptr);
    ASSERT_NE(enterLand(players[1]), nullptr);
    ASSERT_NE(enterLand(players[1]), nullptr);
    const QList<Server_Card *> offers = triggerOffers(players[0]);
    ASSERT_EQ(offers.size(), 1);
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], offers.first(), ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before - 3);
}

} // namespace
