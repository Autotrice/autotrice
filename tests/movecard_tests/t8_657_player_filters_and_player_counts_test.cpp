/** @file t8_657_player_filters_and_player_counts_test.cpp
 *  @brief Tests for T8-657 (player filters and player counts), on the real Forge scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include "game/server_cant_target.h"
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // this test builds standalone, so it defines the global itself
namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0;
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"all_search", "Name:Test Everyone Searches\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                   "Destination$ Hand | ChangeType$ Card | ChangeNum$ 1 | DefinedPlayer$ Player\n"},
};

const char *kRealScripts[][2] = {
    {"s/serras_emissary.txt", "Serra's Emissary"},
    {"l/lightning_bolt.txt", "Lightning Bolt"},
    {"m/mindlock_orb.txt", "Mindlock Orb"},
    {"a/aven_mindcensor.txt", "Aven Mindcensor"},
    {"a/ashiok_dream_render.txt", "Ashiok, Dream Render"},
    {"s/stranglehold.txt", "Stranglehold"},
    {"d/demonic_tutor.txt", "Demonic Tutor"},
    {"a/archivist_of_oghma.txt", "Archivist of Oghma"},
};

/// The real script of @p file ("r/rakdos_charm.txt"), or an empty string (FORGE_CARDSFOLDER unset).
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[file, name] : kRealScripts) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Everyone Searches", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerFilterTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

QStringList deckNames(Server_Player *player)
{
    QStringList names;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        names.append(card->getName() + QLatin1Char('#') + QString::number(card->getId()));
    }
    return names;
}

int offeredTriggers(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

class SearchRestrictionTest : public PlayerFilterTest
{
protected:
    void SetUp() override
    {
        PlayerFilterTest::SetUp();
        if (realScript("m/mindlock_orb.txt").isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER unset";
        }
    }

    /// A resolves Demonic Tutor; returns the number of cards the search offers (0: it asked nothing).
    int tutorOptions(GameEventStorage &ges)
    {
        Server_Card *spell = put(players[0], "Demonic Tutor", ZoneNames::STACK);
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        return requestOf(ges).prompt().options_size();
    }
};

TEST(T8657Support, SearchRestrictionScriptsAreRead)
{
    for (const char *file : {"m/mindlock_orb.txt", "a/aven_mindcensor.txt", "a/ashiok_dream_render.txt",
                             "s/stranglehold.txt"}) {
        const QString text = realScript(file);
        if (text.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER unset";
        }
        const rules::CardScript script = rules::CardScript::parse(text);
        const rules::FaceSupport support = rules::checkSupport(script.faces.first());
        EXPECT_EQ(support.vetoReasons.filter(QStringLiteral("valid:")), QStringList()) << file;
        EXPECT_EQ(support.vetoReasons.filter(QStringLiteral("keyword:")), QStringList()) << file;
    }
}

TEST_F(SearchRestrictionTest, MindlockOrbStopsTheSearchButNotTheShuffleAndUndoes)
{
    startGame();
    ASSERT_NE(put(players[1], "Mindlock Orb"), nullptr);
    Server_Card *spell = put(players[0], "Demonic Tutor", ZoneNames::STACK);
    const QStringList before = deckNames(players[0]);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0) << "a player who can't search is offered nothing";
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(deckNames(players[0]).size(), before.size());
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(deckNames(players[0]), before) << "the shuffle is undone";
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(SearchRestrictionTest, AvenMindcensorLimitsOpponentsToTheTopFour)
{
    startGame();
    ASSERT_NE(put(players[1], "Aven Mindcensor"), nullptr);
    Server_Card *spell = put(players[0], "Demonic Tutor", ZoneNames::STACK);
    QList<int> topFour;
    for (const Server_Card *card : zone(players[0], ZoneNames::DECK)->getCards().mid(0, 4)) {
        topFour.append(card->getId());
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const auto request = requestOf(ges);
    ASSERT_EQ(request.prompt().options_size(), 4);
    for (int i = 0; i < 4; ++i) {
        EXPECT_TRUE(topFour.contains(request.prompt().options(i).card().id()))
            << request.prompt().options(i).card().id() << " top: " << topFour.value(0) << topFour.value(1)
            << topFour.value(2) << topFour.value(3);
    }
    GameEventStorage done;
    const int hand = handSize(players[0]);
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {3}, done), Response::RespOk);
    ASSERT_EQ(handSize(players[0]), hand + 1);
    EXPECT_TRUE(topFour.contains(zone(players[0], ZoneNames::HAND)->getCards().last()->getId()));
}

TEST_F(SearchRestrictionTest, AvenMindcensorLeavesItsControllerAlone)
{
    startGame();
    ASSERT_NE(put(players[0], "Aven Mindcensor"), nullptr);
    GameEventStorage ges;
    EXPECT_GT(tutorOptions(ges), 4);
}

TEST_F(SearchRestrictionTest, AshiokStopsAnOpponentsOwnSpell)
{
    startGame();
    ASSERT_NE(put(players[1], "Ashiok, Dream Render"), nullptr);
    GameEventStorage ges;
    EXPECT_EQ(tutorOptions(ges), 0);
}

TEST_F(SearchRestrictionTest, AshiokLeavesItsControllersSpellsAlone)
{
    startGame();
    ASSERT_NE(put(players[0], "Ashiok, Dream Render"), nullptr);
    GameEventStorage ges;
    EXPECT_GT(tutorOptions(ges), 4);
}

TEST_F(SearchRestrictionTest, AshiokLetsAnotherPlayersSpellMakeItsControllerSearch)
{
    // B controls Ashiok; A's spell makes everyone search. A can't (A's own spell); B can.
    startGame();
    ASSERT_NE(put(players[1], "Ashiok, Dream Render"), nullptr);
    Server_Card *spell = put(players[0], "Test Everyone Searches", ZoneNames::STACK);
    const int handA = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_GT(requestOf(ges).prompt().options_size(), 4) << "the only prompt is B's whole library";
    GameEventStorage other;
    Server_Player *b = players[1];
    ASSERT_TRUE(game->getPendingResolve());
    EXPECT_EQ(game->getPendingResolve()->responderId, b->getPlayerId());
    EXPECT_EQ(handSize(players[0]), handA);
}

TEST_F(SearchRestrictionTest, StrangleholdStopsOpponentsSearching)
{
    startGame();
    ASSERT_NE(put(players[1], "Stranglehold"), nullptr);
    GameEventStorage ges;
    EXPECT_EQ(tutorOptions(ges), 0);
}

TEST_F(SearchRestrictionTest, ABlockedSearchIsNotASearchForTriggers)
{
    startGame();
    ASSERT_NE(put(players[1], "Archivist of Oghma"), nullptr);
    ASSERT_NE(put(players[1], "Mindlock Orb"), nullptr);
    GameEventStorage ges;
    tutorOptions(ges);
    EXPECT_EQ(offeredTriggers(players[1]), 0);
}

TEST_F(SearchRestrictionTest, AnUnblockedSearchOffersTheSearchTrigger)
{
    startGame();
    ASSERT_NE(put(players[1], "Archivist of Oghma"), nullptr);
    GameEventStorage ges;
    ASSERT_GT(tutorOptions(ges), 0);
    GameCommand command; // through the command path, which puts the noted triggers on the stack
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(requestOf(ges).prompt().prompt_id());
    cmd->add_option(0);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, done), Response::RespOk);
    done.sendToGame(game);
    EXPECT_EQ(offeredTriggers(players[1]), 1) << "the control case for the test above";
}

TEST_F(SearchRestrictionTest, SerrasEmissaryProtectsItsControllerFromTheChosenCardType)
{
    const auto script = realScript("s/serras_emissary.txt");
    EXPECT_FALSE(checkSupport(rules::CardScript::parse(script).faces.first()).vetoReasons.join(' ').contains("valid:"));

    startGame();
    Server_Card *angel = put(players[1], "Serra's Emissary");
    ASSERT_NE(angel, nullptr);
    CAST(bolt, "Lightning Bolt", players[0]);
    const auto refusal = [&] {
        return serverrules::cantTargetPlayerRefusal(game, server.library, players[0], bolt, players[1]);
    };
    angel->setChosenType(QStringLiteral("Creature"));
    EXPECT_TRUE(refusal().isEmpty()) << "an instant is not a creature";
    angel->setChosenType(QStringLiteral("Instant"));
    EXPECT_FALSE(refusal().isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], bolt, players[0]).isEmpty())
        << "only its controller";
}

} // namespace
