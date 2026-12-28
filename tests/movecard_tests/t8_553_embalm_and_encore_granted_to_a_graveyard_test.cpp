/** @file t8_553_embalm_and_encore_granted_to_a_graveyard_test.cpp
 *  @brief Embalm and Encore granted to a creature card in a graveyard by a Pump (Cursecloth Wrappings, Araumi of the
 * Dead Tide): offered as the graveyard ability each keyword stands for. Made-up scripts in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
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
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"angel", "Name:Test Angel\nManaCost:3 W W\nTypes:Creature Angel\nPT:3/4\nK:Flying\nK:Embalm:5 W\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"wrappings", "Name:Yard Wrappings\nManaCost:W\nTypes:Sorcery\n"
                  "A:SP$ Pump | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | "
                  "KW$ Embalm:CardManaCost\n"},
    {"araumi", "Name:Yard Araumi\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ Pump | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | "
               "KW$ Encore:CardManaCost\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Angel", "Test Bear", "Yard Wrappings", "Yard Araumi"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GrantedKeywordTest : public ::testing::Test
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

    /// Puts @p name on the stack aimed at @p target and resolves it.
    void grantTo(const QString &name, Server_Card *target)
    {
        Server_Card *spell = take(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(arrow(spell, target), Response::RespOk);
        ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    }

    Response::ResponseCode activateGranted(Server_Card *card, const QString &key)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(ZoneNames::GRAVE);
        cmd->set_ability_key(key.toStdString());
        cmd->set_pay_cost(true);
        return send(players[0], command);
    }

    int onTable(const QString &name)
    {
        int n = 0;
        for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
            n += c->getName() == name ? 1 : 0;
        }
        return n;
    }
};

} // namespace

namespace
{
const QString kAngel = QStringLiteral("Test Angel");
const QString kBear = QStringLiteral("Test Bear");
const QString kEmbalmKey = QStringLiteral("K:Embalm:1 G");
const QString kEncoreKey = QStringLiteral("K:Encore:1 G");
} // namespace

TEST(GrantedKeywordSupport, EmbalmAndEncorePumpsAreRead)
{
    const QString base = "SP$ Pump | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | KW$ ";
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse(base + "Embalm:CardManaCost")).isEmpty());
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse(base + "Encore:CardManaCost")).isEmpty());
    EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse(base + "Eternalize:CardManaCost")).isEmpty());
    EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse(base + "Encore")).isEmpty()) << "no cost";
}

TEST(GrantedKeywordSupport, TheLineComesFromOneSource)
{
    QMap<QString, QString> svars;
    const QString line = rules::graveyardKeywordAbility(QStringLiteral("Encore"), QStringLiteral("2 R"), &svars);
    EXPECT_TRUE(line.contains(QStringLiteral("RepeatEach")));
    EXPECT_TRUE(svars.contains(QStringLiteral("DBEncoreCopy")));
    EXPECT_EQ(rules::graveyardKeywordAbility(QStringLiteral("Embalm"), QStringLiteral("W")),
              rules::graveyardTokenCopyAbility(QStringLiteral("Embalm"), QStringLiteral("W")));
    EXPECT_TRUE(rules::graveyardKeywordAbility(QStringLiteral("Unearth"), QStringLiteral("W")).isEmpty());
}

TEST_F(GrantedKeywordTest, GrantedEmbalmMakesAWhiteZombieCopyWithNoManaCostAndUndoRemovesIt)
{
    startGame();
    Server_Card *card = take(players[0], kBear, ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    mainPhase();
    grantTo(QStringLiteral("Yard Wrappings"), card);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(card->getId()), card);
    EXPECT_TRUE(grantedGraveyardKeywordsOf(game, server.library, card).keywords.contains(QStringLiteral("Embalm:1 G")));
    addPool("g", 2);
    ASSERT_EQ(activateGranted(card, kEmbalmKey), Response::RespOk);
    EXPECT_NE(find(players[0], ZoneNames::EXILE, kBear), nullptr);
    Server_Card *ability = stackTop();
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);

    Server_Card *token = find(players[0], ZoneNames::TABLE, kBear);
    ASSERT_NE(token, nullptr);
    const rules::CardFacts facts = serverrules::factsOf(server.library, token, true);
    EXPECT_EQ(facts.colors, QStringList{QStringLiteral("White")});
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Zombie")));
    ASSERT_TRUE(facts.cmcKnown);
    EXPECT_EQ(facts.cmc, 0);

    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, kBear), nullptr);
}

TEST_F(GrantedKeywordTest, UndoingTheGrantRemovesTheOffer)
{
    startGame();
    Server_Card *card = take(players[0], kBear, ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    mainPhase();
    grantTo(QStringLiteral("Yard Wrappings"), card);
    ASSERT_FALSE(grantedGraveyardKeywordsOf(game, server.library, card).keywords.isEmpty());
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_TRUE(game->getPlayBook().allCastKeywords().isEmpty());
    addPool("g", 2);
    EXPECT_NE(activateGranted(card, kEmbalmKey), Response::RespOk);
}

TEST_F(GrantedKeywordTest, GrantedEncoreMakesOneHastyTokenPerOpponentSacrificedAtTheEndStep)
{
    startGame();
    Server_Card *card = take(players[0], kBear, ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    mainPhase();
    grantTo(QStringLiteral("Yard Araumi"), card);
    addPool("g", 2);
    ASSERT_EQ(activateGranted(card, kEncoreKey), Response::RespOk);
    EXPECT_NE(find(players[0], ZoneNames::EXILE, kBear), nullptr);
    Server_Card *ability = stackTop();
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    EXPECT_EQ(onTable(kBear), 2);

    QList<Server_Card *> tokens;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (c->getName() == kBear) {
            tokens.append(c);
        }
    }
    ASSERT_EQ(tokens.size(), 2);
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
    EXPECT_NE(issuesOf(1, 2).isEmpty(), issuesOf(2, 1).isEmpty());
    EXPECT_FALSE(issuesOf(1, 1).isEmpty());
    ASSERT_EQ(phaseCmd(players[0], 10, true), Response::RespOk);
    EXPECT_EQ(onTable(kBear), 0);
}

TEST_F(GrantedKeywordTest, NotOfferedOnTheNextTurnNorAfterTheCardLeaves)
{
    startGame();
    Server_Card *card = take(players[0], kBear, ZoneNames::GRAVE);
    Server_Card *other = take(players[0], kAngel, ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    ASSERT_NE(other, nullptr);
    mainPhase();
    grantTo(QStringLiteral("Yard Wrappings"), card);
    grantTo(QStringLiteral("Yard Araumi"), other);
    {
        CardToMove move;
        move.set_card_id(other->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move},
                                       zone(players[0], ZoneNames::HAND), 0, 0),
                  Response::RespOk);
    }
    EXPECT_TRUE(grantedGraveyardKeywordsOf(game, server.library, other).keywords.isEmpty());
    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(send(players[0], next), Response::RespOk);
    EXPECT_TRUE(grantedGraveyardKeywordsOf(game, server.library, card).keywords.isEmpty());
    addPool("g", 2);
    EXPECT_NE(activateGranted(card, kEmbalmKey), Response::RespOk);
}

TEST_F(GrantedKeywordTest, APrintedEmbalmAndAGrantedOneAreBothOffered)
{
    startGame();
    Server_Card *card = take(players[0], kAngel, ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    mainPhase();
    grantTo(QStringLiteral("Yard Wrappings"), card);
    EXPECT_TRUE(
        grantedGraveyardKeywordsOf(game, server.library, card).keywords.contains(QStringLiteral("Embalm:3 W W")));
    addPool("w", 5);
    EXPECT_EQ(activateGranted(card, QStringLiteral("K:Embalm:3 W W")), Response::RespOk);
}
