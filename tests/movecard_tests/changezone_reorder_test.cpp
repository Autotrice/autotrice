/** @file changezone_reorder_test.cpp
 *  @brief `Reorder$ True`: the chooser orders the cards a pick or a search puts into the library.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    {"storm", "Name:Test Storm\nManaCost:U\nTypes:Instant\n"
              "A:SP$ Draw | NumCards$ 3 | SubAbility$ DBPut\n"
              "SVar:DBPut:DB$ ChangeZone | Origin$ Hand | Destination$ Library | ChangeNum$ 2 | Mandatory$ True | "
              "Reorder$ True\n"},
    {"dawn", "Name:Test Dawn\nManaCost:G\nTypes:Instant\n"
             "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | LibraryPosition$ 0 | ChangeType$ Creature | "
             "ChangeNum$ 3 | Reorder$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Storm", "Test Dawn", "Test Zombie"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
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

class ChangeZoneReorderTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Resolves @p spell for @p player and returns the question it asks.
    static Event_PromptRequest resolve(Server_Player *player, const Server_Card *spell)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        return requestOf(ges);
    }

    static Event_PromptRequest answer(Server_Player *player, const Event_PromptRequest &request, QList<int> options)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        for (int option : options) {
            reply.add_option(option);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(reply, rc, ges), Response::RespOk);
        return requestOf(ges);
    }

    static QStringList labels(const Event_PromptRequest &request)
    {
        QStringList out;
        for (const auto &option : request.prompt().options()) {
            out.append(QString::fromStdString(option.label()));
        }
        return out;
    }

    static QStringList top(const Server_Player *player, int n)
    {
        QStringList out;
        for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards().mid(0, n)) {
            out.append(card->getName());
        }
        return out;
    }
};

} // namespace

TEST_F(ChangeZoneReorderTest, SupportCheck)
{
    for (const auto &script : kScripts) {
        const QString name = QString::fromLatin1(script[1]).section(QLatin1Char('\n'), 0, 0).mid(5);
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(lookup);
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            EXPECT_TRUE(ability.supported) << ability.reasons.join(',').toStdString();
        }
    }
    // Only a move into the top or bottom of a library has an order to choose.
    const auto reasons = rules::checkAbilityLink(rules::ScriptAbility::parse(
        "DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeNum$ 2 | Reorder$ True"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ChangeZone.Reorder")));
}

TEST_F(ChangeZoneReorderTest, HandCardsGoOnTopInTheChosenOrderAndUndo)
{
    startGame();
    Server_Player *caster = players[0];
    Server_CardZone *hand = caster->getZones().value(ZoneNames::HAND);
    put(caster, QStringLiteral("Test Zombie"), ZoneNames::HAND);
    Server_Card *spell = put(caster, QStringLiteral("Test Storm"), ZoneNames::STACK);
    const auto handBefore = hand->getCards().size();

    const Event_PromptRequest pick = resolve(caster, spell);
    const int zombie = int(labels(pick).indexOf(QStringLiteral("Test Zombie")));
    ASSERT_GE(zombie, 0);
    const int other = zombie == 0 ? 1 : 0;
    const Event_PromptRequest order = answer(caster, pick, {zombie, other});
    ASSERT_EQ(order.prompt().options_size(), 2);
    const QStringList names = labels(order);
    const int z = int(names.indexOf(QStringLiteral("Test Zombie")));
    ASSERT_GE(z, 0);
    answer(caster, order, {1 - z, z}); // the Zombie second from the top
    EXPECT_EQ(top(caster, 2), (QStringList{names[1 - z], QStringLiteral("Test Zombie")}));
    EXPECT_EQ(hand->getCards().size(), handBefore + 1);

    ASSERT_EQ(undoResolve(caster), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore);
}

TEST_F(ChangeZoneReorderTest, SearchedCardsGoOnTopInTheChosenOrder)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Card *spell = put(caster, QStringLiteral("Test Dawn"), ZoneNames::STACK);

    const Event_PromptRequest pick = resolve(caster, spell);
    const int zombie = int(labels(pick).indexOf(QStringLiteral("Test Zombie")));
    const int bear = int(labels(pick).indexOf(QStringLiteral("Test Bear")));
    ASSERT_GE(zombie, 0);
    ASSERT_GE(bear, 0);
    const Event_PromptRequest order = answer(caster, pick, {bear, zombie});
    ASSERT_EQ(order.prompt().options_size(), 2);
    const int z = int(labels(order).indexOf(QStringLiteral("Test Zombie")));
    ASSERT_GE(z, 0);
    answer(caster, order, {z, 1 - z});
    EXPECT_EQ(top(caster, 2), (QStringList{QStringLiteral("Test Zombie"), QStringLiteral("Test Bear")}));
}
