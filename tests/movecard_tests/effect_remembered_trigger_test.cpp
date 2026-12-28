/** @file effect_remembered_trigger_test.cpp
 *  @brief EFFECT-REMEMBERED: triggers of a resolved Effect that read `ValidCard$ ...IsRemembered`. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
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
    {"test guard", "Name:Test Guard\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | Triggers$ Lost "
                   "| RememberObjects$ Targeted | ExileOnMoved$ Battlefield\nSVar:Lost:Mode$ ChangesZone | ValidCard$ "
                   "Card.IsRemembered | Origin$ Battlefield | Destination$ Any | Execute$ Heal\nSVar:Heal:DB$ GainLife "
                   "| Defined$ You | LifeAmount$ 2\n"},
    {"test song", "Name:Test Song\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | Triggers$ Sung | "
                  "RememberObjects$ Targeted\nSVar:Sung:Mode$ Attacks | ValidCard$ Creature.IsRemembered | Execute$ "
                  "Heal\nSVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"test growth",
     "Name:Test Growth\nManaCost:1 G\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | Triggers$ Swing | "
     "RememberObjects$ Targeted\nSVar:Swing:Mode$ Attacks | ValidCard$ Creature.IsRemembered | Execute$ "
     "Grow\nSVar:Grow:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Guard", "main");
    deck.addCard("Test Song", "main");
    deck.addCard("Test Growth", "main");
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EffectRememberedTriggerTest : public ::testing::Test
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
};

int offersOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

Server_Card *firstOffer(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}

void moveTo(Server_Game *game, Server_Player *player, Server_Card *card, const char *zone)
{
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    Server_CardZone *from = card->getZone();
    EXPECT_EQ(qobject_cast<Server_Player *>(from->getPlayer())
                  ->moveCard(ges, from, {&move}, player->getZones().value(zone), 0, 0),
              Response::RespOk);
    game->offerTriggers(ges);
}

int cardsIn(Server_Player *player, const char *zone)
{
    return int(player->getZones().value(zone)->getCards().size());
}

TEST_F(EffectRememberedTriggerTest, SupportCheck)
{
    const QMap<QString, QString> svars{{"Heal", "DB$ GainLife | Defined$ You | LifeAmount$ 2"},
                                       {"Mine", "DB$ Destroy | Defined$ Remembered"}};
    const auto reasons = [&svars](const QString &trigger, const QString &extra = QString()) {
        QMap<QString, QString> all = svars;
        all.insert("T", trigger);
        return rules::EffectStaticSpec::parse(
                   rules::ScriptAbility::parse("DB$ Effect | Triggers$ T | RememberObjects$ Targeted | ValidTgts$ "
                                               "Creature" +
                                               extra),
                   all)
            .reasons;
    };
    const QString dies = "Mode$ ChangesZone | ValidCard$ Card.IsRemembered | Origin$ Battlefield | Destination$ "
                         "Graveyard | Execute$ ";
    EXPECT_TRUE(reasons(dies + "Heal").isEmpty()) << reasons(dies + "Heal").join(' ').toStdString();
    EXPECT_TRUE(reasons("Mode$ Attacks | ValidCard$ Creature.IsRemembered | Execute$ Heal").isEmpty());
    // P3c: the chain reads the set too (the server seeds the offer with it as `Remembered`).
    EXPECT_FALSE(reasons(dies + "Mine").contains("trigger:remembered"))
        << reasons(dies + "Mine").join(' ').toStdString();
    // F3-10: SpellCast and LandPlayed judge the remembered card now; damage events judge it as well (F3-10).
    EXPECT_TRUE(reasons("Mode$ SpellCast | ValidCard$ Card.IsRemembered | Execute$ Heal").isEmpty());
    EXPECT_TRUE(reasons("Mode$ DamageDone | ValidSource$ Creature.IsRemembered | Execute$ Heal").isEmpty());
    // A Phase trigger reads a remembered player, so a link that remembers a card still refuses it.
    EXPECT_TRUE(reasons("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.IsRemembered | Execute$ Heal")
                    .contains("trigger:remembered"));
}

TEST_F(EffectRememberedTriggerTest, LeavingTriggerSeesOnlyTheRememberedCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Guard", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    moveTo(game, players[0], other, ZoneNames::GRAVE);
    EXPECT_EQ(offersOn(players[0]), 0);
    moveTo(game, players[0], bear, ZoneNames::GRAVE);
    ASSERT_EQ(offersOn(players[0]), 1);
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
}

TEST_F(EffectRememberedTriggerTest, AttackTriggerSeesOnlyTheRememberedCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Song", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->setActivePhase(5);
    ResponseContainer rc(0);
    const auto attack = [&](const Server_Card *card) {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(players[1]->getPlayerId());
        cmd.set_defender_card_id(-1);
        GameEventStorage events;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, events), Response::RespOk);
        events.sendToGame(game);
    };
    attack(bear);
    attack(other);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage events;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, events), Response::RespOk);
    events.sendToGame(game);
    EXPECT_EQ(offersOn(players[0]), 1) << "only the remembered attacker";
}

TEST_F(EffectRememberedTriggerTest, AttackTriggerChainReadsTheRememberedCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Growth", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->setActivePhase(5);
    ResponseContainer rc(0);
    for (Server_Card *card : {bear, other}) {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(players[1]->getPlayerId());
        cmd.set_defender_card_id(-1);
        GameEventStorage events;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, events), Response::RespOk);
        events.sendToGame(game);
    }
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage events;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, events), Response::RespOk);
    events.sendToGame(game);
    ASSERT_EQ(offersOn(players[0]), 1) << "only the remembered attacker";
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("+1/+1")), 2);
    EXPECT_EQ(other->getCounter(other->counterIdForType("+1/+1")), 0);
    // Undo takes the counters back.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("+1/+1")), 0);
}

} // namespace
