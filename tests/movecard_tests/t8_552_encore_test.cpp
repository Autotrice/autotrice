/** @file t8_552_encore_test.cpp
 *  @brief Encore: a graveyard ability that makes one hasty token copy per opponent, each bound to attack that
 * opponent, sacrificed at the end step. Made-up scripts in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

// The server code's RNG entry point. Grouped movecard tests share movecard_rng.cpp; a standard test defines it here.
RNG_Abstract *rng = nullptr;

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"pilferer", "Name:Test Pilferer\nManaCost:R\nTypes:Creature Goblin Pirate\nPT:1/1\nK:Encore:3 R\n"},
    {"colossus", "Name:Test Colossus\nManaCost:6\nTypes:Artifact Creature Golem\nPT:5/5\nK:Encore:12\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Pilferer", "Test Colossus", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EncoreTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves @p card to @p toZone with a client's Command_MoveCard, as the server sees a played card.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i); // hidden zones address a card by position
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int newPhase, bool force = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetActivePhase::ext);
        cmd->set_phase(newPhase);
        cmd->set_force(force);
        return send(player, command);
    }

    static int countersOf(const Server_Card *card, const char *type)
    {
        const int id = card ? card->counterIdForType(QString::fromLatin1(type)) : -1;
        return id >= 0 ? card->getCounter(id) : 0;
    }

    Response::ResponseCode undoMana()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return send(players[0], command);
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *c : zone(player, zoneName)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    /// Moves the first card called @p name from the library to @p to (hand, battlefield or graveyard).
    Server_Card *take(Server_Player *player, const QString &name, const char *to)
    {
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                const int id = deck[i]->getId();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove}, zone(player, to), 0, 0),
                          Response::RespOk);
                return zone(player, to)->getCard(id);
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void addPool(const char *counter, int n)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                (void)c->setCount(c->getCount() + n);
            }
        }
    }

    int poolOf(const char *counter)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                return c->getCount();
            }
        }
        return -1;
    }

    Response::ResponseCode activate(Server_Card *card, const char *zoneName, int x = 0, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(zoneName);
        cmd->set_ability_index(index);
        cmd->set_pay_cost(true);
        cmd->set_x(x);
        return send(players[0], command);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Response::ResponseCode arrow(Server_Card *from, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(from->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(target->getZone()->getName().toStdString());
        cmd->set_target_card_id(target->getId());
        return send(players[0], command);
    }

    void mainPhase()
    {
        ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk);
    }
};

} // namespace

namespace
{
const QString kPilferer = QStringLiteral("Test Pilferer");
}

TEST(EncoreParse, ExpandsIntoARepeatEachOverOpponentsFromTheGraveyard)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[0][1]));
    ASSERT_EQ(script.faces.size(), 1);
    ASSERT_EQ(script.faces[0].abilities.size(), 1);
    const rules::ScriptAbility &ability = script.faces[0].abilities[0];
    EXPECT_EQ(ability.api, QStringLiteral("RepeatEach"));
    EXPECT_EQ(ability.param(QStringLiteral("ActivationZone")), QStringLiteral("Graveyard"));
    EXPECT_TRUE(ability.has(QStringLiteral("SorcerySpeed")));
    EXPECT_EQ(ability.param(QStringLiteral("RepeatPlayers")), QStringLiteral("Opponent"));
    EXPECT_TRUE(ability.param(QStringLiteral("Cost")).contains(QLatin1String("ExileFromGrave<1/CARDNAME>")));
}

TEST(EncoreParse, TheExpandedAbilityIsSupported)
{
    for (int i = 0; i < 2; ++i) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[i][1]));
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        ASSERT_EQ(support.abilities.size(), 1);
        EXPECT_TRUE(support.abilities[0].reasons.isEmpty()) << support.abilities[0].reasons.join(",").toStdString();
        for (const auto &line : support.keywordLines) {
            EXPECT_TRUE(line.reasons.isEmpty()) << line.reasons.join(",").toStdString();
        }
    }
}

TEST_F(EncoreTest, ThreePlayersGetOneHastyTokenPerOpponentEachBoundToItsPlayer)
{
    startGame();
    Server_Card *card = take(players[0], kPilferer, ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    mainPhase();
    for (int i = 0; i < 3; ++i) {
        addPool("r", 1);
    }
    addPool("r", 1);
    ASSERT_EQ(activate(card, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_NE(find(players[0], ZoneNames::EXILE, kPilferer), nullptr);
    Server_Card *ability = stackTop();
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);

    QList<Server_Card *> tokens;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (c->getName() == kPilferer) {
            tokens.append(c);
        }
    }
    ASSERT_EQ(tokens.size(), 2);
    // Each token must attack its own opponent: attacking the other one is reported, attacking its own is not.
    const auto attack = [&](Server_Card *token, int defender) {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = token->getId();
        result.defenderPlayerId = defender;
        return result;
    };
    const auto issuesOf = [&](int first, int second) {
        return combatRestrictionIssues(game, server.library, {attack(tokens[0], first), attack(tokens[1], second)},
                                       false);
    };
    // One token per opponent: exactly one pairing of tokens to players is clean, the other pairing and a pairing
    // that sends both at one player each report the token that goes to the wrong player.
    const bool straight = issuesOf(1, 2).isEmpty();
    const bool crossed = issuesOf(2, 1).isEmpty();
    EXPECT_NE(straight, crossed);
    EXPECT_FALSE(issuesOf(1, 1).isEmpty());
    EXPECT_FALSE(issuesOf(2, 2).isEmpty());
    // A token that stays home is reported too.
    EXPECT_FALSE(combatRestrictionIssues(game, server.library, {attack(tokens[0], 1)}, false).isEmpty());
    // Attacking a planeswalker or battle that player controls is not attacking the player (CR 508.1d).
    {
        const int firstPlayer = straight ? 1 : 2;
        const int secondPlayer = straight ? 2 : 1;
        CombatAttack atCard = attack(tokens[0], firstPlayer);
        atCard.defenderCardId = 0;
        EXPECT_FALSE(
            combatRestrictionIssues(game, server.library, {atCard, attack(tokens[1], secondPlayer)}, false).isEmpty());
    }
    // CR 702.141: they are sacrificed at the next end step.
    ASSERT_EQ(phaseCmd(players[0], 10, true), Response::RespOk); // force past the must-attack requirement
    int left = 0;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        left += c->getName() == kPilferer ? 1 : 0;
    }
    EXPECT_EQ(left, 0);
    EXPECT_NE(find(players[0], ZoneNames::EXILE, kPilferer), nullptr);
}

TEST_F(EncoreTest, ItIsSorcerySpeedAndPaysItsManaCostFromThePool)
{
    startGame();
    Server_Card *card = take(players[0], kPilferer, ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    const int id = card->getId();
    // CR 702.141a: only as a sorcery. Not in a main phase: refused, nothing is paid, the card stays.
    ASSERT_EQ(phaseCmd(players[0], 4), Response::RespOk);
    for (int i = 0; i < 5; ++i) {
        addPool("r", 1);
    }
    EXPECT_NE(activate(card, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_EQ(poolOf("r"), 5);
    mainPhase(); // the pool empties between phases
    for (int i = 0; i < 5; ++i) {
        addPool("r", 1);
    }
    ASSERT_EQ(activate(card, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(poolOf("r"), 1); // {3}{R} is four mana
    EXPECT_NE(find(players[0], ZoneNames::EXILE, kPilferer), nullptr);
}

TEST_F(EncoreTest, AGenericTwelveCostChargesTwelveNotTheManaCost)
{
    startGame();
    Server_Card *card = take(players[0], QStringLiteral("Test Colossus"), ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    mainPhase();
    for (int i = 0; i < 14; ++i) {
        addPool("r", 1);
    }
    ASSERT_EQ(activate(card, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(poolOf("r"), 2); // the card's own mana cost is 6; Encore:12 charges 12
    EXPECT_NE(find(players[0], ZoneNames::EXILE, QStringLiteral("Test Colossus")), nullptr);
}
