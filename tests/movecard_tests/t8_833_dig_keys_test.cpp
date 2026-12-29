/** @file t8_833_dig_keys_test.cpp
 *  @brief T8-833: the Dig / Draw keys that had no reader (RememberDrawn, DigNum expressions, SetChosenPlayer, Choser,
 *         Upto), measured on the real Forge scripts of the target cards.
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    {"truce",
     "Name:Test Truce\nManaCost:2 W\nTypes:Instant\n"
     "A:SP$ Draw | Defined$ Player | Upto$ True | NumCards$ 2 | RememberDrawn$ AllReplaced | SubAbility$ DBRepeat\n"
     "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBGainLife | SubAbility$ DBCleanup\n"
     "SVar:DBGainLife:DB$ GainLife | LifeAmount$ X | Defined$ Player.IsRemembered\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:Y:Remembered$Valid Card.RememberedPlayerOwn/NMinus.2\n"
     "SVar:X:SVar$Y/Twice\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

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

class TruceTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        DeckList deck;
        deck.addCard("Test Truce", "main");
        for (int i = 0; i < 30; ++i) {
            deck.addCard("Forest", "main");
        }
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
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

    Server_Card *placeInHand(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                Response::RespOk);
            return zone(player, ZoneNames::HAND)->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int handSize(Server_Player *p)
    {
        return int(zone(p, ZoneNames::HAND)->getCards().size());
    }

    /// Answers the open prompt of @p who with option @p index.
    Event_PromptRequest answer(Server_Player *who, const Event_PromptRequest &asked, int index)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(asked.prompt().prompt_id());
        reply.add_option(index);
        GameEventStorage ges;
        EXPECT_EQ(who->cmdPromptResponse(reply, rc, ges), Response::RespOk);
        return requestOf(ges);
    }
};

TEST_F(TruceTest, EachPlayerPicksHowManyAndGainsLifeForTheCardsTheyLeave)
{
    startGame();
    Server_Card *truce = placeInHand(players[0], QStringLiteral("Test Truce"));
    ASSERT_NE(truce, nullptr);
    const int handBefore[2] = {handSize(players[0]), handSize(players[1])};
    const int libraryBefore[2] = {int(zone(players[0], ZoneNames::DECK)->getCards().size()),
                                  int(zone(players[1], ZoneNames::DECK)->getCards().size())};
    const int lifeBefore[2] = {players[0]->getLifeTotal(), players[1]->getLifeTotal()};

    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(truce->getId());
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::STACK);
    cmd->set_x(0);
    cmd->set_y(0);
    GameEventStorage castGes;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, castGes), Response::RespOk);
    castGes.sendToGame(game);

    Command_ResolveCard resolve;
    resolve.set_card_id(truce->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    Event_PromptRequest asked = requestOf(ges);
    ASSERT_EQ(asked.prompt().options_size(), 3) << "0, 1 or 2 cards";
    const int firstResponder = asked.prompt().responder_player_id();
    Server_Player *first = firstResponder == players[0]->getPlayerId() ? players[0] : players[1];
    Server_Player *second = first == players[0] ? players[1] : players[0];
    asked = answer(first, asked, 2); // draws two: no life
    ASSERT_EQ(asked.prompt().options_size(), 3);
    ASSERT_EQ(asked.prompt().responder_player_id(), second->getPlayerId());
    answer(second, asked, 0); // draws none: gains 4

    const int f = first == players[0] ? 0 : 1;
    const int sIdx = 1 - f;
    EXPECT_EQ(handSize(first), handBefore[f] + 2 - (first == players[0] ? 1 : 0));
    EXPECT_EQ(handSize(second), handBefore[sIdx] - (second == players[0] ? 1 : 0));
    EXPECT_EQ(int(zone(first, ZoneNames::DECK)->getCards().size()), libraryBefore[f] - 2);
    EXPECT_EQ(first->getLifeTotal(), lifeBefore[f]);
    EXPECT_EQ(second->getLifeTotal(), lifeBefore[sIdx] + 4);

    // Undo is one unit: the draws and the life come back.
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(handSize(first), handBefore[f] - (first == players[0] ? 1 : 0));
    EXPECT_EQ(int(zone(first, ZoneNames::DECK)->getCards().size()), libraryBefore[f]);
    EXPECT_EQ(first->getLifeTotal(), lifeBefore[f]);
    EXPECT_EQ(second->getLifeTotal(), lifeBefore[sIdx]);
}

QStringList reasonsOfCard(const char *path, bool *found)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    QFile file(folder + QLatin1Char('/') + QLatin1String(path));
    *found = file.open(QIODevice::ReadOnly);
    if (!*found) {
        return {};
    }
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(file.readAll())).faces[0]);
    QStringList out;
    for (const auto &ability : support.abilities) {
        out.append(ability.reasons);
    }
    return out;
}

void expectNoReasons(const char *path)
{
    if (QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    bool found = false;
    const QStringList reasons = reasonsOfCard(path, &found);
    ASSERT_TRUE(found) << path;
    EXPECT_TRUE(reasons.isEmpty()) << path << ": " << reasons.join(QLatin1Char(',')).toStdString();
}

void expectReason(const char *path, const char *reason)
{
    if (QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    bool found = false;
    const QStringList reasons = reasonsOfCard(path, &found);
    ASSERT_TRUE(found) << path;
    EXPECT_TRUE(reasons.contains(QLatin1String(reason))) << path;
}

TEST(T8833DigKeys, ExplosionOfRiches)
{
    expectNoReasons("e/explosion_of_riches.txt");
}
// Still refused: `Count$Freerunning.X.2` has no reader (count_expr.cpp was claimed by another slice), and
// `SetChosenPlayer$` needs a chain-level chosen player the Dig handler cannot set.
TEST(T8833DigKeys, MonasteryRaidStaysRefused)
{
    expectReason("m/monastery_raid.txt", "expr:Dig.DigNum");
}
TEST(T8833DigKeys, MemoriesReturningStaysRefused)
{
    expectReason("m/memories_returning.txt", "param:Dig.SetChosenPlayer");
}
TEST(T8833DigKeys, TemporaryTruce)
{
    expectNoReasons("t/temporary_truce.txt");
}
TEST(T8833DigKeys, Truce)
{
    expectNoReasons("t/truce.txt");
}

} // namespace
