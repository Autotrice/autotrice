/** @file train_t8_590_moves_under_a_new_controller_attacking_or_test.cpp
 *  @brief t8-590: a chosen exiled card enters under the chooser's control; a permanent exiles itself with a counter.
 * Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Picks the lowest candidate, as the server's Fisher-Yates shuffle calls rand(start, i).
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Free-for-All's shape: ability 0 exiles every other creature, ability 1 picks one of them at random and puts it
    // onto the battlefield under the activator's control.
    {"free",
     "Name:Test Free\nManaCost:3 U\nTypes:Enchantment\n"
     "A:AB$ ChangeZoneAll | Cost$ 0 | Origin$ Battlefield | Destination$ Exile | ChangeType$ Creature\n"
     "A:AB$ ChooseCard | Cost$ 0 | Amount$ 1 | AtRandom$ True | Choices$ Card.ExiledWithSource | ChoiceZone$ Exile "
     "| SubAbility$ DBMove\n"
     "SVar:DBMove:DB$ ChangeZone | Defined$ ChosenCard | GainControl$ True | Origin$ Exile | Destination$ Battlefield "
     "| Hidden$ True\n"},
    // Hex's shape: the permanent exiles itself with a fetch counter on it.
    {"hex", "Name:Test Hex\nManaCost:1 G\nTypes:Creature Dog\nPT:1/1\n"
            "A:AB$ ChangeZone | Cost$ 0 | Origin$ Battlefield | Destination$ Exile | WithCountersType$ FETCH\n"},
};

class T8590MovesTest : public ::testing::Test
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

    static std::string makeDeck()
    {
        DeckList deck;
        for (int i = 0; i < 4; ++i) {
            deck.addCard("Test Free", "main");
        }
        for (int i = 0; i < 4; ++i) {
            deck.addCard("Test Hex", "main");
        }
        for (int i = 0; i < 32; ++i) {
            deck.addCard("Test Bear", "main");
        }
        return deck.writeToString_Native().toStdString();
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Activates ability @p index of @p wand for @p who and returns the ability token on the stack.
    Server_Card *activate(Server_Player *who, Server_Card *wand, int index)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(wand->getId());
        activate.set_ability_index(index);
        activate.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        if (who->cmdActivateAbility(activate, rc, ges) != Response::RespOk) {
            return nullptr;
        }
        return zone(who, ZoneNames::STACK)->getCards().last();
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

    static QList<int> ids(Server_Player *player, const char *zoneName)
    {
        QList<int> out;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            out.append(card->getId());
        }
        return out;
    }

    static QSet<int> idSet(Server_Player *player, const char *zoneName)
    {
        QSet<int> out;
        for (int id : ids(player, zoneName)) {
            out.insert(id);
        }
        return out;
    }

    static QString refusal(const GameEventStorage &ges)
    {
        QString partial;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
                if (notice.notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                    partial = QString::fromStdString(notice.reason());
                }
            }
        }
        return partial;
    }

    static bool shuffled(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_Shuffle::ext)) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

TEST_F(T8590MovesTest, ChosenExiledCardEntersUnderTheActivatorsControl)
{
    startGame();
    Server_Card *free = put(players[0], "Test Free");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(free, nullptr);
    ASSERT_NE(bear, nullptr);
    const int bearId = bear->getId();
    Server_Card *exileAbility = activate(players[0], free, 0);
    ASSERT_NE(exileAbility, nullptr);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], exileAbility, first), Response::RespOk) << refusal(first).toStdString();
    ASSERT_TRUE(idSet(players[1], ZoneNames::EXILE).contains(bearId));
    Server_Card *pick = activate(players[0], free, 1);
    ASSERT_NE(pick, nullptr);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], pick, second), Response::RespOk) << refusal(second).toStdString();
    EXPECT_TRUE(idSet(players[1], ZoneNames::EXILE).isEmpty());
    bool underActivator = false;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        underActivator = underActivator || card->getName() == QStringLiteral("Test Bear");
    }
    EXPECT_TRUE(underActivator) << "the exiled bear enters under player A's control";
}

TEST_F(T8590MovesTest, ChosenExiledCardEntersUnderTheActivatorsControlUndoes)
{
    startGame();
    Server_Card *free = put(players[0], "Test Free");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(free, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], activate(players[0], free, 0), first), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], activate(players[0], free, 1), second), Response::RespOk)
        << refusal(second).toStdString();
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(idSet(players[1], ZoneNames::EXILE).size(), 1) << "undo returns the card to exile";
}

TEST_F(T8590MovesTest, PermanentExilesItselfWithACounter)
{
    startGame();
    Server_Card *hex = put(players[0], "Test Hex");
    ASSERT_NE(hex, nullptr);
    const int id = hex->getId();
    Server_Card *ability = activate(players[0], hex, 0);
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusal(ges).toStdString();
    Server_Card *exiled = zone(players[0], ZoneNames::EXILE)->getCard(id);
    ASSERT_NE(exiled, nullptr);
    const int counterId = exiled->counterIdForType(QStringLiteral("FETCH"));
    ASSERT_GE(counterId, 0);
    EXPECT_EQ(exiled->getCounter(counterId), 1);
}

TEST(T8590Support, ChosenCardGainControlIsRead)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kScripts[1][1])).faces[0]);
    for (const auto &a : s.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(QLatin1Char(',')).toStdString();
    }
}

TEST(T8590Support, SelfExileWithCounterIsRead)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kScripts[2][1])).faces[0]);
    for (const auto &a : s.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(QLatin1Char(',')).toStdString();
    }
}
