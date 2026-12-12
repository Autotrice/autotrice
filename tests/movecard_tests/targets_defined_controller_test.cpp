/** @file targets_defined_controller_test.cpp
 *  @brief TargetsWithDefinedController$ on targeted effects (the named player read from the offered trigger), the
 *         ParentTarget form on ChangeZone, and TargetsForEachPlayer$ (one target per player). Made-up cards, four
 *         players.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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

constexpr int kPlayers = 4;

const char *kScripts[][2] = {
    // Attacks trigger: destroy a creature controlled by the player the attacker is attacking.
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigKill\n"
                "SVar:TrigKill:DB$ Destroy | ValidTgts$ Creature | TargetsWithDefinedController$ "
                "TriggeredDefendingPlayer\n"},
    // A spell: one creature per opponent, none required.
    {"sweep", "Name:Test Sweep\nManaCost:2 B\nTypes:Sorcery\n"
              "A:SP$ Destroy | ValidTgts$ Creature.OppCtrl | TargetMin$ 0 | TargetMax$ OneEach | "
              "TargetsForEachPlayer$ True\n"
              "SVar:OneEach:PlayerCountOpponents$Amount\n"},
    // A spell: pick a player, then a card in that player's graveyard.
    {"recall", "Name:Test Recall\nManaCost:2 U\nTypes:Sorcery\n"
               "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBMove\n"
               "SVar:DBMove:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Card | "
               "TargetsWithDefinedController$ ParentTarget\n"},
    // A spell with a player form it can't resolve (no trigger).
    {"nowatch", "Name:Test No Watch\nManaCost:2\nTypes:Sorcery\n"
                "A:SP$ Destroy | ValidTgts$ Creature | TargetsWithDefinedController$ TriggeredDefendingPlayer\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Test Watcher", "Test Sweep", "Test Recall", "Test No Watch"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TargetsDefinedControllerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[kPlayers];
    QuietUserInterface *uis[kPlayers] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kPlayers] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < kPlayers; ++i) {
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
                          .maxPlayers = kPlayers,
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
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < kPlayers; ++i) {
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer response(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, response, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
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

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Player 0 attacks @p defender with a Bear and confirms; returns the offered trigger.
    Server_Card *attackWatcher(int defender)
    {
        put(players[0], "Test Watcher", ZoneNames::TABLE);
        game->setActivePhase(5);
        Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(defender);
        declare.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges2;
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges2), Response::RespOk);
        return offerOn(players[0]);
    }
};

TEST_F(TargetsDefinedControllerTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Destroy | ValidTgts$ Creature.OppCtrl | TargetMin$ 0 | "
                                                    "TargetMax$ 2 | TargetsForEachPlayer$ True")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Destroy | ValidTgts$ Creature | TargetMax$ 2 | "
                                                       "TargetsForEachPlayer$ False"))
                     .isEmpty());
    // A form that needs a trigger record is manual where the chain has none; ParentTargetedController has no form.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Destroy | ValidTgts$ Creature | "
                                                       "TargetsWithDefinedController$ TriggeredDefendingPlayer"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Destroy | ValidTgts$ Creature | "
                                                       "TargetsWithDefinedController$ ParentTargetedController"))
                     .isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                                    "ValidTgts$ Card | TargetsWithDefinedController$ ParentTarget")),
              QStringList{});
}

TEST_F(TargetsDefinedControllerTest, TheScriptsAreAutomated)
{
    for (const char *name : {"Test Sweep", "Test Recall", "Test Watcher"}) {
        const auto lookup = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(lookup) << name;
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            EXPECT_TRUE(ability.supported) << name << ": " << ability.reasons.join(',').toStdString();
        }
    }
}

TEST_F(TargetsDefinedControllerTest, TriggeredDefendingPlayerAcceptsOnlyTheirCreature)
{
    startGame();
    Server_Card *wrong = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *right = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *offer = attackWatcher(2);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, wrong), Response::RespOk);
    GameEventStorage refused;
    EXPECT_EQ(resolve(players[0], offer, refused), Response::RespContextError);
    EXPECT_TRUE(refusalOf(refused).contains("controlled by the player")) << refusalOf(refused).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_NE(offerOn(players[0]), nullptr) << "refused: the trigger stays on the stack";
}

TEST_F(TargetsDefinedControllerTest, TriggeredDefendingPlayerAcceptsTheirCreature)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *right = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *offer = attackWatcher(2);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(arrow(players[0], offer, right), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(TargetsDefinedControllerTest, SpellWithATriggerOnlyFormIsManual)
{
    startGame();
    const auto lookup = server.library.find(QStringLiteral("Test No Watch"));
    ASSERT_TRUE(lookup);
    EXPECT_FALSE(rules::checkSupport(lookup.script->faces[lookup.face]).abilities.first().supported);
}

TEST_F(TargetsDefinedControllerTest, ParentTargetGraveyardMove)
{
    startGame();
    Server_Card *dead = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *other = put(players[2], "Test Bear", ZoneNames::GRAVE);
    const int handBears = count(players[1], ZoneNames::HAND, "Test Bear");
    // The card in the named player's graveyard is moved.
    {
        Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
        ASSERT_EQ(arrow(players[0], spell, dead), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
        EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), handBears + 1);
    }
    // A card in another player's graveyard is refused.
    {
        Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
        ASSERT_EQ(arrow(players[0], spell, other), Response::RespOk);
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
        EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Bear"), 1);
    }
}

TEST_F(TargetsDefinedControllerTest, TwoTargetsFromOneOpponentAreRefused)
{
    startGame();
    Server_Card *a1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *a2 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Sweep", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, a1), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, a2), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("different controllers")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 2);
}

TEST_F(TargetsDefinedControllerTest, OneTargetPerOpponentIsAccepted)
{
    startGame();
    Server_Card *a1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *c = put(players[3], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Sweep", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, a1), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, b), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, c), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[3], ZoneNames::TABLE, "Test Bear"), 0);
}

TEST_F(TargetsDefinedControllerTest, FewerTargetsThanOpponentsIsAccepted)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Sweep", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, b), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 0);
}

} // namespace
