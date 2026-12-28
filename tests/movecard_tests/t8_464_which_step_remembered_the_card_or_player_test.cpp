/** @file t8_464_which_step_remembered_the_card_or_player_test.cpp
 *  @brief The step that paid a cost or targeted a player is the producer for a later `Remembered` read:
 *         Surtland Flinger's reflexive sacrifice feeds its gated damage steps, and Laquatus's Champion's
 *         entering life loss stores the targeted player the leaves trigger gives the life back to.
 *         Made-up scripts in Forge syntax. @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    // Surtland Flinger: the reflexive sacrifice is the memory its two gated damage steps read.
    {"flinger", "Name:Test Flinger\nManaCost:3 R R\nTypes:Creature Giant Berserker\nPT:4/6\n"
                "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigImmediate\n"
                "SVar:TrigImmediate:AB$ ImmediateTrigger | Cost$ Sac<1/Creature.Other> | RememberObjects$ "
                "Sacrificed | Execute$ TrigDamage\n"
                "SVar:TrigDamage:DB$ DealDamage | ConditionDefined$ DelayTriggerRememberedLKI | "
                "ConditionPresent$ Giant | ConditionCompare$ EQ0 | ValidTgts$ Any | NumDmg$ X | SubAbility$ "
                "DBGiantDamage\n"
                "SVar:DBGiantDamage:DB$ DealDamage | ConditionDefined$ DelayTriggerRememberedLKI | "
                "ConditionPresent$ Giant | ConditionCompare$ GE1 | Defined$ Targeted | NumDmg$ Y\n"
                "SVar:X:TriggerRemembered$CardPower\nSVar:Y:TriggerRemembered$CardPower/Times.2\n"},
    // Laquatus's Champion: the entering life loss remembers the targeted player; the leaves trigger gives it back.
    {"champion", "Name:Test Champion\nManaCost:4 B B\nTypes:Creature Nightmare Horror\nPT:6/3\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
                 "TrigLoseLife\n"
                 "SVar:TrigLoseLife:DB$ LoseLife | ValidTgts$ Player | LifeAmount$ 6 | RememberTargets$ True | "
                 "ForgetOtherTargets$ True\n"
                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ "
                 "TrigGainLife\n"
                 "SVar:TrigGainLife:DB$ GainLife | Defined$ Remembered | LifeAmount$ 6\n"},
    {"giant", "Name:Test Giant\nManaCost:3 R\nTypes:Creature Giant\nPT:3/3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Flinger", "Test Champion", "Test Giant"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class WhichStepRememberedTest : public ::testing::Test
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

    /// Moves the first card called @p name from hand or library to @p to (a bare move: no triggers).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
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

    /// Moves @p card to @p to as a client does, so the move's triggers are offered.
    static void moveByCommand(Server_Player *player, Server_Card *card, const char *to)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(card->getZone()->getName().toStdString());
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(to);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int life(Server_Player *player)
    {
        const Server_Counter *counter = player->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr);
        return counter ? counter->getCount() : 0;
    }

    /// Draws an arrow from the stack card @p spell to player @p target (no target zone: the player itself).
    static Response::ResponseCode arrowToPlayer(Server_Player *caster, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdCreateArrow(cmd, rc, ges);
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

    /// The offered triggers on player 0's stack, oldest first.
    QList<Server_Card *> offeredTriggers() const
    {
        QList<Server_Card *> out;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                out.append(card);
            }
        }
        return out;
    }
};

QStringList reasonsFor(const char *link)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(link)));
}

rules::FaceSupport supportOf(const char *script)
{
    const rules::CardScript parsed = rules::CardScript::parse(QString::fromLatin1(script));
    return rules::checkSupport(parsed.faces[0]);
}

// The Flinger's reflexive chain reads the card its cost sacrificed: the sacrifice step is the producer.
TEST_F(WhichStepRememberedTest, FlingerReflexChainSeesTheSacrificeAsItsProducer)
{
    const rules::FaceSupport support = supportOf(kScripts[0][1]);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_EQ(support.abilities[0].reasons, QStringList{});
    EXPECT_TRUE(support.abilities[0].supported);
}

// A LoseLife that remembers its targets may forget the others, exactly like Destroy.
TEST_F(WhichStepRememberedTest, SupportCheckLoseLifeRememberTargetsPair)
{
    EXPECT_EQ(reasonsFor("DB$ LoseLife | ValidTgts$ Player | LifeAmount$ 6 | RememberTargets$ True | "
                         "ForgetOtherTargets$ True"),
              QStringList{});
    EXPECT_EQ(reasonsFor("DB$ LoseLife | ValidTgts$ Player | LifeAmount$ 6 | RememberTargets$ True"), QStringList{});
    const QStringList blocked{QStringLiteral("param:LoseLife.ForgetOtherTargets")};
    EXPECT_EQ(reasonsFor("DB$ LoseLife | ValidTgts$ Player | LifeAmount$ 6 | ForgetOtherTargets$ True"), blocked);
    EXPECT_EQ(reasonsFor("DB$ LoseLife | ValidTgts$ Player | LifeAmount$ 6 | RememberTargets$ True | "
                         "ForgetOtherTargets$ False"),
              blocked);
    EXPECT_EQ(reasonsFor("DB$ LoseLife | ValidTgts$ Player | LifeAmount$ 6 | RememberTargets$ True | "
                         "ForgetOtherTargets$ Yes"),
              blocked);
}

// The leaves trigger reads the player the entering trigger stored on the same permanent.
TEST_F(WhichStepRememberedTest, SupportCheckChampionLeaveTriggerReadsTheStoredPlayer)
{
    const rules::FaceSupport support = supportOf(kScripts[1][1]);
    ASSERT_EQ(support.abilities.size(), 2);
    EXPECT_EQ(support.abilities[0].reasons, QStringList{});
    EXPECT_EQ(support.abilities[1].reasons, QStringList{});
    EXPECT_TRUE(support.abilities[1].supported) << support.abilities[1].reasons.join(",").toStdString();
}

// The memory survives the source leaving the battlefield, and the leaves resolve undoes as one unit.
TEST_F(WhichStepRememberedTest, TheEnteringLossRemembersThePlayerAndLeavingGivesItBack)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *champion = put(p0, "Test Champion", ZoneNames::HAND);
    ASSERT_NE(champion, nullptr);
    moveByCommand(p0, champion, ZoneNames::TABLE);
    QList<Server_Card *> offers = offeredTriggers();
    ASSERT_EQ(offers.size(), 1);
    ASSERT_EQ(arrowToPlayer(p0, offers.first(), p1), Response::RespOk);
    const int p1Before = life(p1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p0, offers.first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(p1), p1Before - 6);
    EXPECT_EQ(champion->getRememberedPlayers(), QList<int>{p1->getPlayerId()});

    moveByCommand(p0, champion, ZoneNames::GRAVE);
    EXPECT_TRUE(champion->getRememberedPlayers().isEmpty()); // the reset cleared the live memory
    offers = offeredTriggers();
    ASSERT_EQ(offers.size(), 1);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p0, offers.first(), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(p1), p1Before); // the departed memory gave the life back

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p0, undoGes), Response::RespOk);
    EXPECT_EQ(life(p1), p1Before - 6);
}

// A second entry replaces the remembered player; the first one is not given life again.
TEST_F(WhichStepRememberedTest, ASecondEntryReplacesTheRememberedPlayer)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Player *p2 = players[2];
    Server_Card *champion = put(p0, "Test Champion", ZoneNames::HAND);
    ASSERT_NE(champion, nullptr);
    moveByCommand(p0, champion, ZoneNames::TABLE);
    QList<Server_Card *> offers = offeredTriggers();
    ASSERT_EQ(offers.size(), 1);
    ASSERT_EQ(arrowToPlayer(p0, offers.first(), p1), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p0, offers.first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    const int p1AfterFirst = life(p1);
    moveByCommand(p0, champion, ZoneNames::GRAVE);
    offers = offeredTriggers();
    ASSERT_EQ(offers.size(), 1);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p0, offers.first(), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(p1), p1AfterFirst + 6);

    // The card re-enters as a new object and targets the other player.
    moveByCommand(p0, champion, ZoneNames::TABLE);
    offers = offeredTriggers();
    ASSERT_EQ(offers.size(), 1);
    ASSERT_EQ(arrowToPlayer(p0, offers.first(), p2), Response::RespOk);
    const int p2Before = life(p2);
    GameEventStorage ges3;
    ASSERT_EQ(resolve(p0, offers.first(), ges3), Response::RespOk) << refusalOf(ges3).toStdString();
    EXPECT_EQ(champion->getRememberedPlayers(), QList<int>{p2->getPlayerId()});
    const int p1BeforeLeave = life(p1);
    moveByCommand(p0, champion, ZoneNames::GRAVE);
    offers = offeredTriggers();
    ASSERT_EQ(offers.size(), 1);
    GameEventStorage ges4;
    ASSERT_EQ(resolve(p0, offers.first(), ges4), Response::RespOk) << refusalOf(ges4).toStdString();
    EXPECT_EQ(life(p2), p2Before);      // only the remembered player is given life
    EXPECT_EQ(life(p1), p1BeforeLeave); // the first player was replaced, not kept beside it
}

// Nobody was remembered (the entering trigger never resolved): the leaves trigger refuses instead of guessing.
TEST_F(WhichStepRememberedTest, ALeaveTriggerWithNoMemoryIsRefused)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Card *champion = put(p0, "Test Champion", ZoneNames::HAND);
    ASSERT_NE(champion, nullptr);
    moveByCommand(p0, champion, ZoneNames::TABLE); // the entering offer is left on the stack
    moveByCommand(p0, champion, ZoneNames::GRAVE);
    const QList<Server_Card *> offers = offeredTriggers();
    ASSERT_FALSE(offers.isEmpty());
    const int before = life(players[1]);
    GameEventStorage ges;
    EXPECT_NE(resolve(p0, offers.last(), ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
}

} // namespace
