/** @file train_t8_488_follow_up_when_a_regeneration_shield_is_test.cpp
 *  @brief Regenerate | RegenerationAbility$: the shield runs its follow-up once it is used, after the destroy
 *         finishes, with ReplacedCard bound to the regenerated creature. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"doomplain", "Name:Test Doom Plain\nManaCost:1 B\nTypes:Instant\n"
                  "A:SP$ Destroy | ValidTgts$ Creature | NoRegen$ True\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"gainshield", "Name:Test Gain Shield\nManaCost:G\nTypes:Instant\n"
                   "A:SP$ Regenerate | ValidTgts$ Creature | RegenerationAbility$ TrigGain\n"
                   "SVar:TrigGain:DB$ GainControl | Defined$ ReplacedCard | NewController$ You\n"},
    {"rivalshield", "Name:Test Rival Shield\nManaCost:G\nTypes:Instant\n"
                    "A:SP$ Regenerate | ValidTgts$ Creature | RegenerationAbility$ TrigGain\n"
                    "SVar:TrigGain:DB$ GainControl | Defined$ ReplacedCard | NewController$ You\n"},
    {"countshield", "Name:Test Counter Shield\nManaCost:G\nTypes:Instant\n"
                    "A:SP$ Regenerate | ValidTgts$ Creature | RegenerationAbility$ DBImmediate\n"
                    "SVar:DBImmediate:DB$ ImmediateTrigger | Execute$ TrigCounter\n"
                    "SVar:TrigCounter:DB$ PutCounter | Defined$ EffectSource | CounterType$ P1P1 | CounterNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Doom", "main");
        deck.addCard("Test Doom Plain", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Gain Shield", "main");
        deck.addCard("Test Rival Shield", "main");
        deck.addCard("Test Counter Shield", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RegenerateFollowUpTest : public ::testing::Test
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

    /// The reason an undo was refused, or empty.
    static QString undoFailureOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::UNDO_RESOLVE_FAILED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode aim(Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return qobject_cast<Server_Player *>(spell->getZone()->getPlayer())->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p name at @p target and resolves it.
    void castAt(Server_Player *caster, Server_Card *target, const QString &name, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(aim(spell, target), Response::RespOk);
        ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    }

    /// Casts a Destroy at @p target and resolves it.
    void destroy(Server_Player *caster, Server_Card *target, const QString &name, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(aim(spell, target), Response::RespOk);
        ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    }

    static bool refused(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return true;
            }
        }
        return false;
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

    static int controllerOf(const Server_Card *card)
    {
        return card->getZone() ? card->getZone()->getPlayer()->getPlayerId() : -1;
    }

    static Server_Card *offeredTriggerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

TEST_F(RegenerateFollowUpTest, SupportCheckAcceptsAReadableRegenerationAbility)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars{{"TrigGain", "DB$ GainControl | Defined$ ReplacedCard | NewController$ You"}};
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Regenerate | ValidTgts$ Creature"), false, &svars),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("SP$ Regenerate | ValidTgts$ Creature | RegenerationAbility$ TrigGain"),
                         false, &svars),
        QStringList{});
    // The SVar the follow-up names has to exist on the card.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ Regenerate | ValidTgts$ Creature | RegenerationAbility$ Missing"),
                         false, &svars)
            .isEmpty());
}

TEST_F(RegenerateFollowUpTest, DestroyRunsTheFollowUpAfterTheShieldIsUsed)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    GameEventStorage granted;
    castAt(players[0], bear, "Test Gain Shield", granted);
    ASSERT_EQ(game->regenShieldsOf(1, bear->getId()), 1);

    GameEventStorage ges;
    destroy(players[0], bear, "Test Doom", ges);
    ASSERT_FALSE(refused(ges));
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(controllerOf(bear), players[0]->getPlayerId());
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 0);
}

TEST_F(RegenerateFollowUpTest, TwoShieldsOnlyTheUsedOneRuns)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    GameEventStorage first;
    castAt(players[0], bear, "Test Gain Shield", first);
    GameEventStorage second;
    castAt(players[2], bear, "Test Rival Shield", second);
    ASSERT_EQ(game->regenShieldsOf(1, bear->getId()), 2);

    GameEventStorage ges;
    destroy(players[0], bear, "Test Doom", ges);
    ASSERT_FALSE(refused(ges));
    // The first shield granted is the one used: its follow-up gives the bear to player 0, not to player 2.
    EXPECT_EQ(controllerOf(bear), players[0]->getPlayerId());
}

TEST_F(RegenerateFollowUpTest, LethalDamageRunsTheFollowUp)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    GameEventStorage granted;
    castAt(players[0], bear, "Test Gain Shield", granted);
    ASSERT_EQ(game->regenShieldsOf(1, bear->getId()), 1);

    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(aim(bolt, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk);
    ASSERT_FALSE(refused(ges));
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(controllerOf(bear), players[0]->getPlayerId());
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 0);
}

TEST_F(RegenerateFollowUpTest, ReflexiveFollowUpTokenPutsItsCounterOnTheRegeneratedCreature)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    GameEventStorage granted;
    castAt(players[0], bear, "Test Counter Shield", granted);
    ASSERT_EQ(game->regenShieldsOf(1, bear->getId()), 1);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().sourceName, QStringLiteral("Test Counter Shield"));
    EXPECT_EQ(game->getEotBuffs().first().regenFollowUpSvar, QStringLiteral("DBImmediate"));

    GameEventStorage ges;
    destroy(players[0], bear, "Test Doom", ges);
    ASSERT_FALSE(refused(ges));
    Server_Card *token = offeredTriggerOn(players[0]);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getName(), QStringLiteral("Test Counter Shield"));
    EXPECT_EQ(token->getOfferedTriggerSvar(), QStringLiteral("TrigCounter"));

    GameEventStorage tokenGes;
    ASSERT_EQ(resolve(players[0], token, tokenGes), Response::RespOk) << refusalOf(tokenGes).toStdString();
    EXPECT_EQ(bear->getCounters().value(bear->counterIdForType(QStringLiteral("P1P1")), 0), 1);
}

TEST_F(RegenerateFollowUpTest, UndoRestoresTheShieldAndTheControl)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    GameEventStorage granted;
    castAt(players[0], bear, "Test Gain Shield", granted);
    GameEventStorage ges;
    destroy(players[0], bear, "Test Doom", ges);
    ASSERT_EQ(controllerOf(bear), players[0]->getPlayerId());

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk) << undoFailureOf(undoGes).toStdString();
    EXPECT_EQ(controllerOf(bear), players[1]->getPlayerId());
    QString buffs;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        buffs += QStringLiteral("[%1/%2 svar=%3]")
                     .arg(buff.targetPlayerId)
                     .arg(buff.targetCardId)
                     .arg(buff.regenFollowUpSvar);
    }
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 1) << buffs.toStdString() << " bear=" << bear->getId();
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(RegenerateFollowUpTest, NoFollowUpWhenTheShieldIsNotUsed)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    GameEventStorage granted;
    castAt(players[0], bear, "Test Gain Shield", granted);

    GameEventStorage ges;
    destroy(players[0], bear, "Test Doom Plain", ges);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(controllerOf(bear), players[1]->getPlayerId());
}

} // namespace
