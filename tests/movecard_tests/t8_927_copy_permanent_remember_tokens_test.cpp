/** @file t8_927_copy_permanent_remember_tokens_test.cpp
 *  @brief CopyPermanent RememberTokens$ read by later links that gate on the remembered tokens (Yenna).
 *         Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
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
    {"yenna", "Name:Test Yenna\nManaCost:2 G W\nTypes:Legendary Creature Elf Noble\nPT:4/4\n"
              "A:AB$ CopyPermanent | Cost$ 2 T | SorcerySpeed$ True | Defined$ Targeted | RememberTokens$ True | "
              "NonLegendary$ True | "
              "ValidTgts$ Enchantment.YouCtrl+doesNotShareNameWith OtherYourBattlefield | SubAbility$ DBUntap\n"
              "SVar:DBUntap:DB$ Untap | Defined$ Self | ConditionDefined$ Remembered | ConditionPresent$ Card.Aura | "
              "SubAbility$ DBScry\n"
              "SVar:DBScry:DB$ Scry | ScryNum$ 2 | ConditionDefined$ Remembered | ConditionPresent$ Card.Aura | "
              "SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"gateyes", "Name:Test Gate Yes\nManaCost:2 G W\nTypes:Legendary Creature Elf Noble\nPT:4/4\n"
                "A:AB$ CopyPermanent | Cost$ 2 T | SorcerySpeed$ True | Defined$ Targeted | RememberTokens$ True | "
                "NonLegendary$ True | ValidTgts$ Enchantment.YouCtrl | SubAbility$ DBUntap\n"
                "SVar:DBUntap:DB$ Untap | Defined$ Self | ConditionDefined$ Remembered | "
                "ConditionPresent$ Card.Enchantment | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"gateno", "Name:Test Gate No\nManaCost:2 G W\nTypes:Legendary Creature Elf Noble\nPT:4/4\n"
               "A:AB$ CopyPermanent | Cost$ 2 T | SorcerySpeed$ True | Defined$ Targeted | RememberTokens$ True | "
               "NonLegendary$ True | ValidTgts$ Enchantment.YouCtrl | SubAbility$ DBUntap\n"
               "SVar:DBUntap:DB$ Untap | Defined$ Self | ConditionDefined$ Remembered | "
               "ConditionPresent$ Card.Creature | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"auraench", "Name:Test Legend Aura\nManaCost:1 W\nTypes:Legendary Enchantment Aura\nK:Enchant creature\n"},
    {"typer", "Name:Test Typer\nManaCost:1 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | EffectZone$ Battlefield | Affected$ Enchantment.YouCtrl+Legendary | AddType$ Aura "
              "| Description$ Legendary enchantments are Auras.\n"},
    {"typer2", "Name:Test Typer Two\nManaCost:1 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | EffectZone$ Battlefield | Affected$ Card.YouCtrl+Legendary | AddType$ Aura "
               "| Description$ Legendary permanents are Auras.\n"},
    {"plainench", "Name:Test Legend Shrine\nManaCost:1 W\nTypes:Legendary Enchantment\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Yenna", "main");
        deck.addCard("Test Gate Yes", "main");
        deck.addCard("Test Gate No", "main");
        deck.addCard("Test Legend Aura", "main");
        deck.addCard("Test Legend Shrine", "main");
        deck.addCard("Test Typer", "main");
        deck.addCard("Test Typer Two", "main");
    }
    return deck.writeToString_Native().toStdString();
}
class CopyTest : public ::testing::Test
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
                player->getGame()->offerTriggers(ges);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

/// t8-927: activates Yenna's ability (index 0) aimed at @p target and resolves it.
#define YENNA_RESOLVE(target, ges) SOURCE_RESOLVE(yenna, target, ges)
#define SOURCE_RESOLVE(source, target, ges)                                                                            \
    do {                                                                                                               \
        Command_ActivateAbility act;                                                                                   \
        act.set_card_id(source->getId());                                                                              \
        act.set_ability_index(0);                                                                                      \
        ResponseContainer actRc(0);                                                                                    \
        GameEventStorage actGes;                                                                                       \
        ASSERT_EQ(players[0]->cmdActivateAbility(act, actRc, actGes), Response::RespOk);                               \
        Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();                      \
        ASSERT_EQ(arrow(players[0], ability, target), Response::RespOk);                                               \
        ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();                \
    } while (false)

/// The reasons the coverage dump would give the first face of @p text.
static QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}

static const QString kYennaHead =
    "Name:Yenna\nManaCost:2 G W\nTypes:Legendary Creature Elf Noble\nPT:4/4\n"
    "A:AB$ CopyPermanent | Cost$ 2 T | SorcerySpeed$ True | Defined$ Targeted | RememberTokens$ True | "
    "NonLegendary$ True | ValidTgts$ Enchantment.YouCtrl+doesNotShareNameWith OtherYourBattlefield | "
    "SubAbility$ DBUntap\n";
static const QString kYennaTail =
    "SVar:DBUntap:DB$ Untap | Defined$ Self | ConditionDefined$ Remembered | ConditionPresent$ Card.Aura | "
    "SubAbility$ DBScry\n"
    "SVar:DBScry:DB$ Scry | ScryNum$ 2 | ConditionDefined$ Remembered | ConditionPresent$ Card.Aura | "
    "SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

TEST_F(CopyTest, YennaSupportCheck)
{
    EXPECT_TRUE(faceReasons(kYennaHead + kYennaTail).isEmpty())
        << faceReasons(kYennaHead + kYennaTail).join(",").toStdString();
    // A reader that does more than gate on the tokens stays manual.
    EXPECT_FALSE(faceReasons(kYennaHead + "SVar:DBUntap:DB$ Draw | Defined$ Remembered | NumCards$ 1\n").isEmpty());
    // An optional or zero-minimum target may leave no token to judge: stays manual.
    QString optional = kYennaHead;
    optional.replace("SorcerySpeed$ True", "SorcerySpeed$ True | Optional$ True");
    EXPECT_FALSE(faceReasons(optional + kYennaTail).isEmpty());
    QString zeroMin = kYennaHead;
    zeroMin.replace("SorcerySpeed$ True", "SorcerySpeed$ True | TargetMin$ 0 | TargetMax$ 1");
    EXPECT_FALSE(faceReasons(zeroMin + kYennaTail).isEmpty());
}

/// CR 303.4f / 303.4g: a token copy of an Aura needs something to enchant; the server does not pick it, so the whole
/// resolve is refused: no token, no untap, no scry.
TEST_F(CopyTest, YennaAuraCopyIsRefusedNotUnattached)
{
    startGame();
    Server_Card *yenna = put(players[0], "Test Yenna", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Legend Aura", ZoneNames::TABLE);
    ASSERT_NE(yenna, nullptr);
    ASSERT_NE(aura, nullptr);
    yenna->setTapped(true);
    Command_ActivateAbility act;
    act.set_card_id(yenna->getId());
    act.set_ability_index(0);
    ResponseContainer actRc(0);
    GameEventStorage actGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, actRc, actGes), Response::RespOk);
    Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], ability, aura), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], ability, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Aura"), 1);
    EXPECT_TRUE(yenna->getTapped());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

/// CR 707.2: the tokens copy the copiable values, not what a static changes: a plain enchantment another permanent
/// makes an Aura is still a plain enchantment copy, so the gate on Aura tokens can't be judged from the target's
/// current types and the resolve is left to the players.
TEST_F(CopyTest, YennaGateIgnoresTypesAStaticGivesTheTarget)
{
    startGame();
    Server_Card *yenna = put(players[0], "Test Yenna", ZoneNames::TABLE);
    Server_Card *shrine = put(players[0], "Test Legend Shrine", ZoneNames::TABLE);
    put(players[0], "Test Typer", ZoneNames::TABLE);
    ASSERT_NE(yenna, nullptr);
    ASSERT_NE(shrine, nullptr);
    yenna->setTapped(true);
    Command_ActivateAbility act;
    act.set_card_id(yenna->getId());
    act.set_ability_index(0);
    ResponseContainer actRc(0);
    GameEventStorage actGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, actRc, actGes), Response::RespOk);
    Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], ability, shrine), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], ability, ges);
    EXPECT_TRUE(yenna->getTapped()) << "a granted Aura type must not untap Yenna";
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "a granted Aura type must not scry";
    // The gated links are left to the players; the copy itself is made, once.
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 2);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 1);
    EXPECT_TRUE(yenna->getTapped());
}

/// The same for a grant decided in layer order (a selector that reads no card type).
TEST_F(CopyTest, YennaGateIgnoresLayerOrderTypeGrant)
{
    startGame();
    Server_Card *yenna = put(players[0], "Test Yenna", ZoneNames::TABLE);
    Server_Card *shrine = put(players[0], "Test Legend Shrine", ZoneNames::TABLE);
    put(players[0], "Test Typer Two", ZoneNames::TABLE);
    ASSERT_NE(yenna, nullptr);
    ASSERT_NE(shrine, nullptr);
    yenna->setTapped(true);
    Command_ActivateAbility act;
    act.set_card_id(yenna->getId());
    act.set_ability_index(0);
    ResponseContainer actRc(0);
    GameEventStorage actGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, actRc, actGes), Response::RespOk);
    Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], ability, shrine), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], ability, ges);
    EXPECT_TRUE(yenna->getTapped()) << "a granted Aura type must not untap Yenna";
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "a granted Aura type must not scry";
    // The gated links are left to the players; the copy itself is made, once.
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 2);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 1);
    EXPECT_TRUE(yenna->getTapped());
}

/// `doesNotShareNameWith OtherYourBattlefield`: a target whose name another permanent of yours has is illegal.
TEST_F(CopyTest, YennaTargetCannotShareNameWithAnotherOfYours)
{
    startGame();
    Server_Card *yenna = put(players[0], "Test Yenna", ZoneNames::TABLE);
    Server_Card *shrine = put(players[0], "Test Legend Shrine", ZoneNames::TABLE);
    put(players[0], "Test Legend Shrine", ZoneNames::TABLE);
    ASSERT_NE(yenna, nullptr);
    ASSERT_NE(shrine, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(yenna->getId());
    act.set_ability_index(0);
    ResponseContainer actRc(0);
    GameEventStorage actGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, actRc, actGes), Response::RespOk);
    Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], ability, shrine), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], ability, ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 2) << "an illegal target makes no copy";
}

TEST_F(CopyTest, YennaPlainEnchantmentCopyDoesNothingElse)
{
    startGame();
    Server_Card *yenna = put(players[0], "Test Yenna", ZoneNames::TABLE);
    Server_Card *shrine = put(players[0], "Test Legend Shrine", ZoneNames::TABLE);
    ASSERT_NE(yenna, nullptr);
    ASSERT_NE(shrine, nullptr);
    yenna->setTapped(true);
    GameEventStorage ges;
    YENNA_RESOLVE(shrine, ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 2);
    EXPECT_TRUE(yenna->getTapped());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    int legendary = 0;
    int nonLegendary = 0;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Legend Shrine") {
            (card->getCopyMods().nonLegendary ? nonLegendary : legendary)++;
        }
    }
    EXPECT_EQ(legendary, 1);
    EXPECT_EQ(nonLegendary, 1);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 1);
    EXPECT_TRUE(yenna->getTapped());
}

TEST_F(CopyTest, GatePassingTokenUntapsAndUndoRestores)
{
    startGame();
    Server_Card *src = put(players[0], "Test Gate Yes", ZoneNames::TABLE);
    Server_Card *shrine = put(players[0], "Test Legend Shrine", ZoneNames::TABLE);
    ASSERT_NE(src, nullptr);
    ASSERT_NE(shrine, nullptr);
    src->setTapped(true);
    GameEventStorage ges;
    SOURCE_RESOLVE(src, shrine, ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 2);
    EXPECT_FALSE(src->getTapped()) << "the token is an Enchantment: the gated untap runs";
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 1);
    EXPECT_TRUE(src->getTapped());
}

TEST_F(CopyTest, GateFailingTokenSkipsTheGatedLink)
{
    startGame();
    Server_Card *src = put(players[0], "Test Gate No", ZoneNames::TABLE);
    Server_Card *shrine = put(players[0], "Test Legend Shrine", ZoneNames::TABLE);
    ASSERT_NE(src, nullptr);
    ASSERT_NE(shrine, nullptr);
    src->setTapped(true);
    GameEventStorage ges;
    SOURCE_RESOLVE(src, shrine, ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 2);
    EXPECT_TRUE(src->getTapped());
}

} // namespace
