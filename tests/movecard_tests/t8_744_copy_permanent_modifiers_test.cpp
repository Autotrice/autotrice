/** @file t8_744_copy_permanent_modifiers_test.cpp
 *  @brief CopyPermanent DoesntHaveThisAbility$ and SetLoyalty$.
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
    {"twin", "Name:Test Twin\nManaCost:2\nTypes:Artifact Creature Insect\nPT:1/1\n"
             "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | Execute$ TrigCopy\n"
             "SVar:TrigCopy:DB$ CopyPermanent | Defined$ Self | DoesntHaveThisAbility$ True\n"},
    {"walker",
     "Name:Test Walker\nManaCost:1 U U\nTypes:Legendary Planeswalker Jace\nLoyalty:4\n"
     "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | Execute$ TrigCopy\n"
     "SVar:TrigCopy:DB$ CopyPermanent | Defined$ Self | NonLegendary$ True | SetLoyalty$ 1\n"},
    {"yenna", "Name:Test Yenna\nManaCost:2 G W\nTypes:Legendary Creature Elf Noble\nPT:4/4\n"
              "A:AB$ CopyPermanent | Cost$ 2 T | Defined$ Targeted | RememberTokens$ True | NonLegendary$ True | "
              "ValidTgts$ Enchantment.YouCtrl+doesNotShareNameWith OtherYourBattlefield | SubAbility$ DBUntap\n"
              "SVar:DBUntap:DB$ Untap | Defined$ Self | ConditionDefined$ Remembered | ConditionPresent$ Card.Aura | "
              "SubAbility$ DBScry\n"
              "SVar:DBScry:DB$ Scry | ScryNum$ 2 | ConditionDefined$ Remembered | ConditionPresent$ Card.Aura | "
              "SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"auraench", "Name:Test Legend Aura\nManaCost:1 W\nTypes:Legendary Enchantment Aura\nK:Enchant creature\n"},
    {"typer", "Name:Test Typer\nManaCost:1 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | EffectZone$ Battlefield | Affected$ Enchantment.YouCtrl+Legendary | AddType$ Aura "
              "| Description$ Legendary enchantments are Auras.\n"},
    {"plainench", "Name:Test Legend Shrine\nManaCost:1 W\nTypes:Legendary Enchantment\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Twin", "main");
        deck.addCard("Test Walker", "main");
        deck.addCard("Test Yenna", "main");
        deck.addCard("Test Legend Aura", "main");
        deck.addCard("Test Legend Shrine", "main");
        deck.addCard("Test Typer", "main");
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

/// t8-927: activates Yenna's ability (index 0) aimed at @p target and resolves it.
#define YENNA_RESOLVE(target, ges)                                                                                     \
    do {                                                                                                               \
        Command_ActivateAbility act;                                                                                   \
        act.set_card_id(yenna->getId());                                                                               \
        act.set_ability_index(0);                                                                                      \
        ResponseContainer actRc(0);                                                                                    \
        GameEventStorage actGes;                                                                                       \
        ASSERT_EQ(players[0]->cmdActivateAbility(act, actRc, actGes), Response::RespOk);                               \
        Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();                      \
        ASSERT_EQ(arrow(players[0], ability, target), Response::RespOk);                                               \
        ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();                \
    } while (false)

TEST_F(CopyTest, YennaSupportCheck)
{
    const rules::CardFace *face = nullptr;
    const rules::ScriptAbility ability = rules::ScriptAbility::parse(
        "AB$ CopyPermanent | Cost$ 2 T | Defined$ Targeted | RememberTokens$ True | NonLegendary$ True | "
        "ValidTgts$ Enchantment.YouCtrl+doesNotShareNameWith OtherYourBattlefield | SubAbility$ DBUntap");
    const QMap<QString, QString> svars{
        {"DBUntap", "DB$ Untap | Defined$ Self | ConditionDefined$ Remembered | ConditionPresent$ Card.Aura | "
                    "SubAbility$ DBScry"},
        {"DBScry", "DB$ Scry | ScryNum$ 2 | ConditionDefined$ Remembered | ConditionPresent$ Card.Aura | "
                   "SubAbility$ DBCleanup"},
        {"DBCleanup", "DB$ Cleanup | ClearRemembered$ True"}};
    Q_UNUSED(face)
    EXPECT_TRUE(rules::checkAbilityLink(ability, false, &svars).isEmpty())
        << rules::checkAbilityLink(ability, false, &svars).join(',').toStdString();
    // A reader that does more than gate on the tokens stays manual.
    const QMap<QString, QString> other{{"DBUntap", "DB$ Draw | Defined$ Remembered | NumCards$ 1"}};
    EXPECT_FALSE(rules::checkAbilityLink(ability, false, &other).isEmpty());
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
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Legend Shrine"), 1);
    EXPECT_TRUE(yenna->getTapped());
}

TEST_F(CopyTest, SupportCheck)
{
    const auto reasons = [](const char *line, const QMap<QString, QString> &svars) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &svars);
    };
    const QMap<QString, QString> svars{
        {"TrigCopy", "DB$ CopyPermanent | Defined$ Self | DoesntHaveThisAbility$ True"},
        {"Loose", "DB$ CopyPermanent | Defined$ Self | DoesntHaveThisAbility$ True | NumCopies$ 2"},
        {"Other", "DB$ CopyPermanent | Defined$ Self | DoesntHaveThisAbility$ False"}};
    EXPECT_TRUE(reasons(svars.value("TrigCopy").toUtf8().constData(), svars).isEmpty());
    // A line no SVar holds has no ability to remove, and False is not read.
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Defined$ Self | DoesntHaveThisAbility$ True", {})
                    .contains(QStringLiteral("param:CopyPermanent.DoesntHaveThisAbility")));
    EXPECT_TRUE(reasons(svars.value("Other").toUtf8().constData(), svars)
                    .contains(QStringLiteral("param:CopyPermanent.DoesntHaveThisAbility")));
    // A copy line reached only through another SVar's SubAbility$ is not removed by the face edit: stays manual.
    const QMap<QString, QString> chained{{"Outer", "DB$ Draw | SubAbility$ Inner"},
                                         {"Inner", "DB$ CopyPermanent | Defined$ Self | DoesntHaveThisAbility$ True"}};
    EXPECT_TRUE(reasons(chained.value("Inner").toUtf8().constData(), chained)
                    .contains(QStringLiteral("param:CopyPermanent.DoesntHaveThisAbility")));
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Defined$ Self | NonLegendary$ True | SetLoyalty$ 1", {}).isEmpty());
    EXPECT_FALSE(reasons("DB$ CopyPermanent | Defined$ Self | SetLoyalty$ X", {}).isEmpty());
    EXPECT_FALSE(reasons("DB$ CopyPermanent | Defined$ Self | SetLoyalty$ 0", {}).isEmpty());
}

TEST_F(CopyTest, TokenCopyLacksTheAbilityThatMadeIt)
{
    startGame();
    Server_Card *twin = put(players[0], "Test Twin", ZoneNames::TABLE);
    ASSERT_NE(twin, nullptr);
    Server_Card *trigger = players[0]->getZones().value(ZoneNames::STACK)->getCards().value(0);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Twin"), 2);
    Server_Card *token = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        token = card != twin ? card : token;
    }
    ASSERT_NE(token, nullptr);
    const rules::CardFace *face = serverrules::printedFaceOf(server.library, token);
    ASSERT_NE(face, nullptr);
    EXPECT_TRUE(face->triggers.isEmpty());
    const rules::CardFace *host = serverrules::printedFaceOf(server.library, twin);
    ASSERT_NE(host, nullptr);
    EXPECT_EQ(host->triggers.size(), 1);
    // Undo takes the token and the face change back together.
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Twin"), 1);
}

TEST_F(CopyTest, TokenCopyDoesNotTriggerTheRemovedAbility)
{
    startGame();
    Server_Card *twin = put(players[0], "Test Twin", ZoneNames::TABLE);
    ASSERT_NE(twin, nullptr);
    Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
    Server_Card *trigger = stack->getCards().value(0);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Twin"), 2);
    // The token entered; its copy of the trigger was removed, so nothing is offered for it.
    game->offerTriggers(ges);
    EXPECT_EQ(stack->getCards().size(), 0);
}

TEST_F(CopyTest, TokenCopyNoteDoesNotClaimAGrantedAbility)
{
    startGame();
    Server_Card *twin = put(players[0], "Test Twin", ZoneNames::TABLE);
    ASSERT_NE(twin, nullptr);
    Server_Card *trigger = players[0]->getZones().value(ZoneNames::STACK)->getCards().value(0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk);
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card != twin) {
            EXPECT_FALSE(card->getAnnotation().contains(QStringLiteral("has this ability"))) << "note";
        }
    }
}

TEST_F(CopyTest, TokenCopyStartsWithTheSetLoyalty)
{
    startGame();
    // Cast and resolved, so the planeswalker enters with its printed loyalty like any spell would.
    Server_Card *walker = put(players[0], "Test Walker", ZoneNames::STACK);
    ASSERT_NE(walker, nullptr);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], walker, cast), Response::RespOk) << refusalOf(cast).toStdString();
    game->applyEnterReplacements(cast);
    game->offerTriggers(cast);
    Server_Card *trigger = players[0]->getZones().value(ZoneNames::STACK)->getCards().value(0);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->applyEnterReplacements(ges); // the entering token's starting loyalty is added once, here
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Walker"), 2);
    Server_Card *token = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        token = card != walker ? card : token;
    }
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getCounter(token->counterIdForType(QStringLiteral("loyalty"))), 1) << "tok";
    EXPECT_EQ(walker->getCounter(walker->counterIdForType(QStringLiteral("loyalty"))), 4) << "walker";
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Walker"), 1);
}

} // namespace
