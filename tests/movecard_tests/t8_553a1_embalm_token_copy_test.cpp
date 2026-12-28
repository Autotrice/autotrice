/** @file t8_553a1_embalm_token_copy_test.cpp
 *  @brief Embalm (CR 702.128a): a graveyard ability that exiles the card and makes a white Zombie token copy with no
 * mana cost. Made-up scripts in Forge syntax.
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
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Angel", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EmbalmTest : public ::testing::Test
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

    Response::ResponseCode phaseCmd(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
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
const QString kAngel = QStringLiteral("Test Angel");
}

TEST(EmbalmParse, ExpandsIntoAGraveyardCopyPermanentWithNoManaCost)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[0][1]));
    ASSERT_EQ(script.faces.size(), 1);
    ASSERT_EQ(script.faces[0].abilities.size(), 1);
    const rules::ScriptAbility &ability = script.faces[0].abilities[0];
    EXPECT_EQ(ability.api, QStringLiteral("CopyPermanent"));
    EXPECT_EQ(ability.param(QStringLiteral("ActivationZone")), QStringLiteral("Graveyard"));
    EXPECT_EQ(ability.param(QStringLiteral("SetManaCost")), QStringLiteral("None"));
    EXPECT_TRUE(ability.has(QStringLiteral("SorcerySpeed")));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].reasons.isEmpty()) << support.abilities[0].reasons.join(",").toStdString();
    EXPECT_TRUE(rules::graveyardTokenCopyAbility(QStringLiteral("Embalm"), QStringLiteral("1 | W")).isEmpty());
}

TEST(EmbalmParse, TheKeywordLineIsReadOnlyWhenItsAbilityWasWritten)
{
    const auto readLines = [](const char *keywords) {
        const rules::CardScript script = rules::CardScript::parse(
            QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Creature Cat\nPT:1/1\n") + QString::fromLatin1(keywords));
        int read = 0;
        for (const rules::KeywordSupport &line : rules::checkSupport(script.faces[0]).keywordLines) {
            EXPECT_TRUE(line.recognised);
            read += line.parsed ? 1 : 0;
        }
        return read;
    };
    EXPECT_EQ(readLines("K:Embalm:W\n"), 1);
    EXPECT_EQ(readLines("K:Embalm:W Discard<1/Card>\n"), 0) << "a cost the ability can't carry";
    EXPECT_EQ(readLines("K:Embalm\n"), 0) << "no cost";
    EXPECT_EQ(readLines("K:Embalm:W\nK:Embalm:3 U\n"), 0) << "only the first line becomes an ability";
}

TEST_F(EmbalmTest, TheTokenIsAWhiteZombieAngelWithNoManaCostAndUndoRestoresTheCard)
{
    startGame();
    Server_Card *card = take(players[0], kAngel, ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    const int id = card->getId();
    mainPhase();
    addPool("w", 6);
    ASSERT_EQ(activate(card, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_NE(find(players[0], ZoneNames::EXILE, kAngel), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
    Server_Card *ability = stackTop();
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);

    Server_Card *token = find(players[0], ZoneNames::TABLE, kAngel);
    ASSERT_NE(token, nullptr);
    const rules::CardFacts facts = serverrules::factsOf(server.library, token, true);
    EXPECT_EQ(facts.colors, QStringList{QStringLiteral("White")});
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Zombie")));
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Angel")));
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Creature")));
    ASSERT_TRUE(facts.cmcKnown);
    EXPECT_EQ(facts.cmc, 0);

    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, kAngel), nullptr);
}

TEST_F(EmbalmTest, ItIsSorcerySpeedOnly)
{
    startGame();
    Server_Card *card = take(players[0], kAngel, ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 4), Response::RespOk);
    addPool("w", 6);
    EXPECT_NE(activate(card, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(card->getId()), nullptr);
}
