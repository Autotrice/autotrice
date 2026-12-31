/** @file t6u_mech_mutate_test.cpp
 *  @brief U-MECH-MUTATE: merged permanents (the face, the SVar clash rule) and the Mutates trigger they raise.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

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

// The Mutates trigger gains life, so an offer that resolves is visible.
const char *kScripts[][2] = {
    {"host", "Name:Test Host\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Flying\n"
             "T:Mode$ Mutates | ValidCard$ Card.Self | Execute$ TrigHost\n"
             "SVar:TrigHost:DB$ GainLife | LifeAmount$ 2\n"},
    {"component", "Name:Test Component\nManaCost:2 G\nTypes:Creature Bird\nPT:3/5\nK:Trample\n"
                  "T:Mode$ Mutates | ValidCard$ Card.Self | Execute$ TrigComp\n"
                  "SVar:TrigComp:DB$ GainLife | LifeAmount$ 3\n"},
    {"third", "Name:Test Third\nManaCost:1\nTypes:Creature Insect\nPT:1/1\nK:Deathtouch\n"},
    {"clash_host", "Name:Test Clash Host\nManaCost:1\nTypes:Creature Bear\nPT:2/2\nSVar:X:1\n"},
    {"clash_component", "Name:Test Clash Component\nManaCost:1\nTypes:Creature Bird\nPT:1/1\nSVar:X:2\n"},
    {"equal_component", "Name:Test Equal Component\nManaCost:1\nTypes:Creature Bird\nPT:1/1\nSVar:X:1\n"},
    {"count_host", "Name:Test Count Host\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                   "T:Mode$ Mutates | ValidCard$ Card.Self | Execute$ TrigCount\n"
                   "SVar:TrigCount:DB$ GainLife | LifeAmount$ Count$TimesMutated\n"},
    {"count_component", "Name:Test Count Component\nManaCost:1 G\nTypes:Creature Bird\nPT:1/1\n"},
    {"count_component_two", "Name:Test Count Component Two\nManaCost:1 G\nTypes:Creature Insect\nPT:1/1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        for (const char *name :
             {"Test Host", "Test Component", "Test Third", "Test Clash Host", "Test Clash Component",
              "Test Equal Component", "Test Count Host", "Test Count Component", "Test Count Component Two"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T6uMechMutateTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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
        game = nullptr;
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
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (moved->getName() == name) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static int memberCount(Server_Player *player)
    {
        int members = 0;
        for (const Server_Card *offer : offers(player)) {
            members += offer->getOfferCount();
        }
        return members;
    }

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(0)->getCount();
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
};

TEST_F(T6uMechMutateTest, TheMergedFaceTakesTheTopNameTypesAndPtAndEveryComponentsRulesText)
{
    startGame();
    Server_Card *host = put(players[0], "Test Host");
    Server_Card *component = put(players[0], "Test Component", ZoneNames::HAND);
    ASSERT_TRUE(host);
    ASSERT_TRUE(component);

    QString reason;
    ASSERT_TRUE(serverrules::mergeCardInto(game, server.library, host, component, true, &reason))
        << reason.toStdString();
    EXPECT_TRUE(host->isMerged());
    EXPECT_EQ(host->getMergedTop(), 1);
    EXPECT_EQ(host->getAnnotation(), QStringLiteral("Mutated: Test Component over Test Host"));

    const serverrules::FaceChoice top = serverrules::chooseFace(server.library, host);
    ASSERT_TRUE(top);
    const rules::CardFace &face = top.script->faces[top.face];
    EXPECT_EQ(face.name, QStringLiteral("Test Component"));
    EXPECT_EQ(face.types, QStringLiteral("Creature Bird"));
    EXPECT_EQ(face.pt, QStringLiteral("3/5"));
    EXPECT_TRUE(face.keywords.contains(QStringLiteral("Flying")));
    EXPECT_TRUE(face.keywords.contains(QStringLiteral("Trample")));
    EXPECT_EQ(face.triggers.size(), 2) << "both components' triggers are kept";

    // A third card merges under: the top (and so the name, types and P/T) does not change.
    Server_Card *third = put(players[0], "Test Third", ZoneNames::HAND);
    ASSERT_TRUE(third);
    ASSERT_TRUE(serverrules::mergeCardInto(game, server.library, host, third, false, &reason)) << reason.toStdString();
    EXPECT_EQ(host->getMergedTop(), 1);
    const serverrules::FaceChoice stillTop = serverrules::chooseFace(server.library, host);
    ASSERT_TRUE(stillTop);
    EXPECT_EQ(stillTop.script->faces[stillTop.face].name, QStringLiteral("Test Component"));
    EXPECT_TRUE(stillTop.script->faces[stillTop.face].keywords.contains(QStringLiteral("Deathtouch")));
    EXPECT_EQ(stillTop.script->faces[stillTop.face].triggers.size(), 2);
}

TEST_F(T6uMechMutateTest, ASVarClashBlocksTheMergeAndEqualValuesDoNot)
{
    startGame();
    Server_Card *host = put(players[0], "Test Clash Host");
    Server_Card *clash = put(players[0], "Test Clash Component", ZoneNames::HAND);
    ASSERT_TRUE(host);
    ASSERT_TRUE(clash);

    EXPECT_FALSE(serverrules::mergeBlock(server.library, host, clash).isEmpty());
    QString reason;
    EXPECT_FALSE(serverrules::mergeCardInto(game, server.library, host, clash, true, &reason));
    EXPECT_FALSE(reason.isEmpty());
    EXPECT_FALSE(host->isMerged()) << "a refused merge changes nothing";
    EXPECT_EQ(clash->getZone(), zone(players[0], ZoneNames::HAND));

    Server_Card *equal = put(players[0], "Test Equal Component", ZoneNames::HAND);
    ASSERT_TRUE(equal);
    EXPECT_TRUE(serverrules::mergeBlock(server.library, host, equal).isEmpty());
    EXPECT_TRUE(serverrules::mergeCardInto(game, server.library, host, equal, true, &reason)) << reason.toStdString();
    EXPECT_TRUE(host->isMerged());
}

TEST_F(T6uMechMutateTest, EveryComponentOffersItsOwnMutatesTrigger)
{
    startGame();
    Server_Card *host = put(players[0], "Test Host");
    Server_Card *component = put(players[0], "Test Component", ZoneNames::HAND);
    ASSERT_TRUE(host);
    ASSERT_TRUE(component);

    const int life = lifeOf(players[0]);
    QString reason;
    ASSERT_TRUE(serverrules::mergeCardInto(game, server.library, host, component, true, &reason))
        << reason.toStdString();
    {
        GameEventStorage ges;
        game->offerTriggers(ges);
    }
    EXPECT_EQ(memberCount(players[0]), 2) << "both components' Mutates triggers are offered";

    // One resolved trigger undoes as a unit.
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    }
    EXPECT_GT(lifeOf(players[0]), life);
    {
        GameEventStorage ges;
        ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    }
    EXPECT_EQ(lifeOf(players[0]), life) << "the undo takes the life gain back";

    int resolved = 0;
    while (!offers(players[0]).isEmpty()) {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
        ++resolved;
    }
    EXPECT_EQ(resolved, 2);
    EXPECT_EQ(lifeOf(players[0]) - life, 5) << "2 from the host's trigger and 3 from the component's";
}

TEST_F(T6uMechMutateTest, TimesMutatedCountsTheMergedCards)
{
    startGame();
    Server_Card *host = put(players[0], "Test Count Host");
    Server_Card *first = put(players[0], "Test Count Component", ZoneNames::HAND);
    ASSERT_TRUE(host);
    ASSERT_TRUE(first);

    const int life = lifeOf(players[0]);
    QString reason;
    ASSERT_TRUE(serverrules::mergeCardInto(game, server.library, host, first, true, &reason)) << reason.toStdString();
    {
        GameEventStorage ges;
        game->offerTriggers(ges);
    }
    ASSERT_EQ(memberCount(players[0]), 1);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    }
    EXPECT_EQ(lifeOf(players[0]) - life, 1) << "one merge means TimesMutated is 1";

    Server_Card *second = put(players[0], "Test Count Component Two", ZoneNames::HAND);
    ASSERT_TRUE(second);
    ASSERT_TRUE(serverrules::mergeCardInto(game, server.library, host, second, false, &reason)) << reason.toStdString();
    {
        GameEventStorage ges;
        game->offerTriggers(ges);
    }
    ASSERT_EQ(memberCount(players[0]), 1);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    }
    EXPECT_EQ(lifeOf(players[0]) - life, 3) << "a second merge makes TimesMutated 2";
}

/// The merged face is cached by its components' script addresses. The cache watches those scripts without keeping
/// them (#4651), so they go with their library, and a script that gets a freed one's address reads its own face.
TEST_F(T6uMechMutateTest, TheMergedFaceDoesNotKeepTheScriptsItWasMadeFrom)
{
    Server_Card host({"Test Host", ""}, 1, 0, 0);
    host.appendMergedCard(new Server_Card({"Test Component", ""}, 2, 0, 0));
    std::weak_ptr<const rules::CardScript> hostScript;
    std::weak_ptr<const rules::CardScript> componentScript;
    {
        rules::CardScriptLibrary library;
        library.addScript("host", "Name:Test Host\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        library.addScript("component", "Name:Test Component\nManaCost:2 G\nTypes:Creature Bird\nPT:3/5\n");
        ASSERT_TRUE(serverrules::mergedFaceOf(library, &host));
        hostScript = library.find(QStringLiteral("Test Host")).script;
        componentScript = library.find(QStringLiteral("Test Component")).script;
    }
    EXPECT_TRUE(hostScript.expired());
    EXPECT_TRUE(componentScript.expired());
    // CR 730.2a: the merged permanent has the characteristics of its top card. A second library's scripts, whatever
    // addresses they get, give their own face.
    {
        rules::CardScriptLibrary library;
        library.addScript("host", "Name:Test Host\nManaCost:1 G\nTypes:Creature Bear\nPT:4/4\n");
        library.addScript("component", "Name:Test Component\nManaCost:2 G\nTypes:Creature Bird\nPT:6/7\n");
        const serverrules::FaceChoice merged = serverrules::mergedFaceOf(library, &host);
        ASSERT_TRUE(merged);
        EXPECT_EQ(merged.script->faces[merged.face].pt, QStringLiteral("4/4"));
    }
    qDeleteAll(host.takeMergedCards());
}

} // namespace
