/** @file valid_selector_player_emblem_server_test.cpp
 *  @brief W21-16: Card,Emblem valid selector on Counter (normal resolve, undoResolve, automation off).
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
             "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 3\n"},
    {"stifle", "Name:Test Emblem Counter\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ Counter | TargetType$ Activated,Triggered | ValidTgts$ Card,Emblem\n"},
    {"card_counter", "Name:Test Card Counter\nManaCost:1 U\nTypes:Instant\n"
                     "A:SP$ Counter | TargetType$ Activated,Triggered | ValidTgts$ Card\n"},
    {"emblem_only_counter", "Name:Test Emblem Only Counter\nManaCost:1 U\nTypes:Instant\n"
                            "A:SP$ Counter | TargetType$ Activated,Triggered | ValidTgts$ Emblem\n"},
};

const char *kEmblemTokenScript = "Name:Test Emblem\nTypes:Emblem\n"
                                 "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1\n";

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Emblem Counter", "main");
        deck.addCard("Test Card Counter", "main");
        deck.addCard("Test Emblem Only Counter", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ValidSelectorPlayerEmblemServerTest : public ::testing::Test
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
        server.library.addTokenScript("test_emblem", kEmblemTokenScript);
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    Server_Card *makeTokenEmblem(Server_Player *player,
                                 const QString &scriptKey,
                                 const QStringList &manualTypes,
                                 const char *zoneName = ZoneNames::COMMAND)
    {
        Server_CardZone *targetZone = zone(player, zoneName);
        if (!targetZone) {
            return nullptr;
        }
        GameEventStorage ges;
        Server_Card *emblem = player->createTokenCard(targetZone, {QStringLiteral("Test Emblem"), QString()},
                                                      targetZone->getCards().size(), 0, QString(), true, ges);
        if (!scriptKey.isEmpty()) {
            emblem->setTokenScript(scriptKey);
        }
        if (!manualTypes.isEmpty()) {
            emblem->setManualTypes(manualTypes);
        }
        ges.sendToGame(game);
        return emblem;
    }

    Server_Card *putAbilityOnStack(Server_Player *player, Server_Card *source)
    {
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        if (!stack) {
            return nullptr;
        }
        GameEventStorage ges;
        Server_Card *ability = player->createTokenCard(stack, {source->getName(), source->getProviderId()},
                                                       stack->getCards().size(), 0, QString(), true, ges, false,
                                                       QString(), QString(), AbilityTokenMark{source, 0, -1});
        ges.sendToGame(game);
        return ability;
    }

    Server_Card *activate(Server_Player *player, Server_Card *source, int index = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        GameEventStorage ges;
        ResponseContainer rc(0);
        if (player->cmdActivateAbility(cmd, rc, ges) != Response::RespOk) {
            return nullptr;
        }
        ges.sendToGame(game);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    Response::ResponseCode arrow(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode code = from->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(ValidSelectorPlayerEmblemServerTest, CounterCardEmblemResolvesAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *ability = activate(players[1], bear);
    ASSERT_NE(ability, nullptr);

    Server_Card *counter = put(players[0], "Test Emblem Counter", ZoneNames::STACK);
    ASSERT_NE(counter, nullptr);
    ASSERT_EQ(arrow(players[0], counter, players[1], ability), Response::RespOk);

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], counter, resolveGes), Response::RespOk);
    resolveGes.sendToGame(game);
    EXPECT_TRUE(noticeText(resolveGes).isEmpty()) << noticeText(resolveGes).toStdString();
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(ValidSelectorPlayerEmblemServerTest, AutomationOffRefusesCounterCardEmblem)
{
    startGame(false, false);
    Server_Card *counter = put(players[0], "Test Emblem Counter", ZoneNames::STACK);
    ASSERT_NE(counter, nullptr);

    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], counter, ges), Response::RespOk);
}

TEST_F(ValidSelectorPlayerEmblemServerTest, FactsOfIdentifiesEmblemAndExcludesCardAndPermanent)
{
    startGame(true, true);
    Server_Card *scriptEmblem = makeTokenEmblem(players[0], QStringLiteral("test_emblem"), {}, ZoneNames::COMMAND);
    Server_Card *manualEmblem = makeTokenEmblem(players[0], {}, {QStringLiteral("Emblem")}, ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(scriptEmblem, nullptr);
    ASSERT_NE(manualEmblem, nullptr);
    ASSERT_NE(bear, nullptr);

    const rules::ValidSelector emblemSel = rules::ValidSelector::parse(QStringLiteral("Emblem"));
    const rules::ValidSelector emblemYouCtrlSel = rules::ValidSelector::parse(QStringLiteral("Emblem.YouCtrl"));
    const rules::ValidSelector cardOrEmblemSel = rules::ValidSelector::parse(QStringLiteral("Card,Emblem"));
    const rules::ValidSelector cardSel = rules::ValidSelector::parse(QStringLiteral("Card"));
    const rules::ValidSelector permSel = rules::ValidSelector::parse(QStringLiteral("Permanent"));
    const rules::ValidSelector creatureSel = rules::ValidSelector::parse(QStringLiteral("Creature"));

    for (Server_Card *emblem : {scriptEmblem, manualEmblem}) {
        const rules::CardFacts yourFacts = serverrules::factsOf(server.library, emblem, true);
        EXPECT_TRUE(yourFacts.isEmblem);
        EXPECT_EQ(emblemSel.matches(yourFacts), rules::Match::Yes);
        EXPECT_EQ(emblemYouCtrlSel.matches(yourFacts), rules::Match::Yes);
        EXPECT_EQ(cardOrEmblemSel.matches(yourFacts), rules::Match::Yes);
        // CR 114.5: an emblem is neither a card nor a permanent.
        EXPECT_EQ(cardSel.matches(yourFacts), rules::Match::No);
        EXPECT_EQ(permSel.matches(yourFacts), rules::Match::No);
        EXPECT_EQ(creatureSel.matches(yourFacts), rules::Match::No);

        const rules::CardFacts oppFacts = serverrules::factsOf(server.library, emblem, false);
        EXPECT_TRUE(oppFacts.isEmblem);
        EXPECT_EQ(emblemSel.matches(oppFacts), rules::Match::Yes);
        EXPECT_EQ(emblemYouCtrlSel.matches(oppFacts), rules::Match::No);
        EXPECT_EQ(cardSel.matches(oppFacts), rules::Match::No);
        EXPECT_EQ(permSel.matches(oppFacts), rules::Match::No);
    }

    const rules::CardFacts bearFacts = serverrules::factsOf(server.library, bear, false);
    EXPECT_FALSE(bearFacts.isEmblem);
    EXPECT_EQ(emblemSel.matches(bearFacts), rules::Match::No);
    EXPECT_EQ(cardSel.matches(bearFacts), rules::Match::Yes);
    EXPECT_EQ(permSel.matches(bearFacts), rules::Match::Yes);
}

TEST_F(ValidSelectorPlayerEmblemServerTest, CounterTargetsActualEmblemAndRejectsCardOnlySelector)
{
    startGame(true, true);
    Server_Card *scriptEmblem = makeTokenEmblem(players[1], QStringLiteral("test_emblem"), {}, ZoneNames::COMMAND);
    ASSERT_NE(scriptEmblem, nullptr);
    Server_Card *emblemAbility = putAbilityOnStack(players[1], scriptEmblem);
    ASSERT_NE(emblemAbility, nullptr);

    // ValidTgts$ Card must reject an emblem's ability (CR 114.5).
    Server_Card *cardOnlyCounter = put(players[0], "Test Card Counter", ZoneNames::STACK);
    ASSERT_NE(cardOnlyCounter, nullptr);
    ASSERT_EQ(arrow(players[0], cardOnlyCounter, players[1], emblemAbility), Response::RespOk);
    GameEventStorage rejectGes;
    EXPECT_NE(resolve(players[0], cardOnlyCounter, rejectGes), Response::RespOk);
    rejectGes.sendToGame(game);
    EXPECT_FALSE(noticeText(rejectGes).isEmpty());
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);

    // ValidTgts$ Emblem matches and counters the emblem's ability, and undoes cleanly.
    Server_Card *emblemOnlyCounter = put(players[0], "Test Emblem Only Counter", ZoneNames::STACK);
    ASSERT_NE(emblemOnlyCounter, nullptr);
    ASSERT_EQ(arrow(players[0], emblemOnlyCounter, players[1], emblemAbility), Response::RespOk);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], emblemOnlyCounter, resolveGes), Response::RespOk);
    resolveGes.sendToGame(game);
    EXPECT_TRUE(noticeText(resolveGes).isEmpty()) << noticeText(resolveGes).toStdString();
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 2);

    // ValidTgts$ Card,Emblem also counters an emblem with manualTypes containing "Emblem".
    Server_Card *manualEmblem = makeTokenEmblem(players[2], {}, {QStringLiteral("Emblem")});
    ASSERT_NE(manualEmblem, nullptr);
    Server_Card *manualAbility = putAbilityOnStack(players[2], manualEmblem);
    ASSERT_NE(manualAbility, nullptr);
    Server_Card *cardOrEmblemCounter = put(players[0], "Test Emblem Counter", ZoneNames::STACK);
    ASSERT_NE(cardOrEmblemCounter, nullptr);
    ASSERT_EQ(arrow(players[0], cardOrEmblemCounter, players[2], manualAbility), Response::RespOk);
    GameEventStorage manualGes;
    ASSERT_EQ(resolve(players[0], cardOrEmblemCounter, manualGes), Response::RespOk);
    manualGes.sendToGame(game);
    EXPECT_TRUE(noticeText(manualGes).isEmpty()) << noticeText(manualGes).toStdString();
    EXPECT_EQ(zone(players[2], ZoneNames::STACK)->getCards().size(), 0);
}

} // namespace
