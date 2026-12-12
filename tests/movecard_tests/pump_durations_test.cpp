/** @file pump_durations_test.cpp
 *  @brief PUMP-DURATIONS: `Duration$ UntilUntaps`, `AsLongAsControl` and `UntilEndOfCombat` on a Pump. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"charm", "Name:Test Charm\nManaCost:2\nTypes:Artifact\nA:AB$ Pump | Cost$ T | ValidTgts$ Creature | NumAtt$ +2 | "
              "Duration$ UntilUntaps\n"},
    {"seal", "Name:Test Seal\nManaCost:2\nTypes:Artifact\nA:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ +1 | "
             "Duration$ AsLongAsControl\n"},
    {"charge", "Name:Test Charge\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | Duration$ "
               "UntilEndOfCombat\n"},
    {"hosteot", "Name:Test Host EOT\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ +2 | Duration$ UntilHostLeavesPlayOrEOT\n"},
    {"upkeep", "Name:Test Upkeep\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | Duration$ UntilYourNextUpkeep\n"},
    {"pumpalldouble", "Name:Test PumpAll Double\nManaCost:2 G\nTypes:Instant\n"
                      "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ Double | NumDef$ Double\n"},
    {"pumpallkw", "Name:Test PumpAll KW\nManaCost:2 G\nTypes:Sorcery\n"
                  "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | KWChoice$ Flying,Trample\n"},
    {"beast", "Name:Test Beast\nManaCost:1 G\nTypes:Creature Beast\nPT:1/3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Charm", "Test Seal", "Test Charge", "Test Host EOT", "Test Host EOT", "Test Upkeep",
                             "Test PumpAll Double", "Test PumpAll KW", "Test Beast", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PumpDurationsTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Activates @p source's pump at @p bear and resolves it.
    void activateAt(Server_Card *source, Server_Card *bear, bool untapFirst = false)
    {
        GameEventStorage tap; // the {T} cost, paid by hand
        players[0]->setCardAttrHelper(tap, players[0]->getPlayerId(), ZoneNames::TABLE, source->getId(), AttrTapped,
                                      "1");
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage activated;
        ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
        Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
        if (untapFirst) {
            untap(source);
        }
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }

    void untap(Server_Card *card)
    {
        GameEventStorage ges;
        players[0]->setCardAttrHelper(ges, players[0]->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrTapped, "0");
        game->recomputeStatics(ges);
    }
};

} // namespace

TEST_F(PumpDurationsTest, SupportCheck)
{
    for (const char *duration : {"UntilUntaps", "AsLongAsControl", "AsLongAsInPlay", "UntilEndOfCombat"}) {
        const QString line =
            QStringLiteral("AB$ Pump | Cost$ T | Defined$ Self | NumAtt$ 1 | Duration$ %1").arg(duration);
        EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse(line)).isEmpty()) << duration;
    }
    EXPECT_TRUE(rules::checkAbilityLink(
                    rules::ScriptAbility::parse("DB$ Pump | Defined$ Self | NumAtt$ 1 | Duration$ UntilNextEndStep"))
                    .contains("param:Pump.Duration"));
}

TEST_F(PumpDurationsTest, UntilUntapsSurvivesTheTurnAndEndsOnUntap)
{
    startGame();
    Server_Card *charm = put(players[0], "Test Charm", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    activateAt(charm, bear);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePlayer(1);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    untap(charm);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpDurationsTest, UntilUntapsDoesNothingIfUntappedBeforeResolving)
{
    startGame();
    Server_Card *charm = put(players[0], "Test Charm", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    activateAt(charm, bear, true);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpDurationsTest, AsLongAsControlEndsWhenTheSourceLeavesAndUndoRemovesIt)
{
    startGame();
    Server_Card *seal = put(players[0], "Test Seal", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    activateAt(seal, bear);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    activateAt(seal, bear);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    CardToMove move;
    move.set_card_id(seal->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpDurationsTest, UntilEndOfCombatEndsWithCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(5);
    Server_Card *spell = put(players[0], "Test Charge", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePhase(7);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePhase(9);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpDurationsTest, UntilHostLeavesPlayOrEotEndsOnLeaveOrTurnEndAndUndoes)
{
    startGame();
    Server_Card *host = put(players[0], "Test Host EOT", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    activateAt(host, bear);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());

    activateAt(host, bear);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    CardToMove move;
    move.set_card_id(host->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());

    Server_Card *host2 = put(players[0], "Test Host EOT", ZoneNames::TABLE);
    activateAt(host2, bear);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpDurationsTest, UntilYourNextUpkeepSurvivesOpponentTurnAndLapsesOnOwnNextTurn)
{
    startGame();
    game->setActivePlayer(0);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Upkeep", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);

    game->setActivePlayer(1);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePlayer(0);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpDurationsTest, PumpAllDoubleAppliesPerCreatureAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *beast = put(players[0], "Test Beast", ZoneNames::TABLE);

    Server_Card *dbl = put(players[0], "Test PumpAll Double", ZoneNames::STACK);
    GameEventStorage dblGes;
    ASSERT_EQ(resolve(players[0], dbl, dblGes), Response::RespOk) << refusalOf(dblGes).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 2);
    for (const EndOfTurnBuff &b : game->getEotBuffs()) {
        if (b.targetCardId == bear->getId()) {
            EXPECT_EQ(b.addPower, 2);
            EXPECT_EQ(b.addToughness, 2);
        } else if (b.targetCardId == beast->getId()) {
            EXPECT_EQ(b.addPower, 1);
            EXPECT_EQ(b.addToughness, 3);
        }
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpDurationsTest, PumpAllKwChoiceAsksAppliesPerCreatureAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *beast = put(players[0], "Test Beast", ZoneNames::TABLE);

    Server_Card *kw = put(players[0], "Test PumpAll KW", ZoneNames::STACK);
    GameEventStorage kwGes;
    ASSERT_EQ(resolve(players[0], kw, kwGes), Response::RespOk) << refusalOf(kwGes).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
    {
        Command_PromptResponse ans;
        ans.set_prompt_id(game->getPendingResolve()->promptId);
        ans.add_option(1);
        ResponseContainer rc(0);
        GameEventStorage pges;
        ASSERT_EQ(players[0]->cmdPromptResponse(ans, rc, pges), Response::RespOk);
    }
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).contains(QStringLiteral("Trample")));
    EXPECT_TRUE(game->eotKeywordsOf(0, beast->getId()).contains(QStringLiteral("Trample")));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}
