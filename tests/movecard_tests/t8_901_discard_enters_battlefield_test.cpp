/** @file t8_901_discard_enters_battlefield_test.cpp
 *  @brief "If a spell or ability an opponent controls causes you to discard this card, put it onto the battlefield
 *  instead" (Dodecapod family): the server refuses an automated discard that line would replace, and leaves the
 *  owner's own discards alone. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    int getPromptTimeoutSeconds() const override
    {
        return 1;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wrath", "Name:Test Wrath\nManaCost:2 W W\nTypes:Sorcery\n"},
    {"discarder",
     "Name:Test Discarder\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n"},
    {"surprise",
     "Name:Test Surprise\nManaCost:3\nTypes:Creature Beast\nPT:2/2\n"
     "R:Event$ Moved | ActiveZones$ Hand | ValidCard$ Card.Self | ValidCause$ SpellAbility.OppCtrl | Discard$ True | "
     "EffectOnly$ True | ReplaceWith$ Enter | Description$ enter\n"
     "SVar:Enter:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Hand | Destination$ Battlefield\n"},
    {"mill", "Name:Test Millstone\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ Player.Opponent | Mode$ Hand\n"},
    {"leng",
     "Name:Test Leng\nManaCost:2\nTypes:Artifact\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.YouCtrl | Destination$ Graveyard | "
     "Discard$ True | EffectOnly$ True | Optional$ True | ReplaceWith$ Top | Description$ top\n"
     "SVar:Top:DB$ ChangeZone | Origin$ All | Destination$ Library | NoShuffle$ True | Defined$ ReplacedCard\n"},
    {"balance", "Name:Test Balance\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Balance | Zone$ Hand\n"},
    {"conniver", "Name:Test Conniver\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Connive | ValidTgts$ Creature.YouCtrl\n"},
    {"drawDump", "Name:Test Draw Dump\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBDump\n"
                 "SVar:DBDump:DB$ Discard | Defined$ You | Mode$ Hand\n"},
    {"madman", "Name:Test Madman\nManaCost:2 B\nTypes:Creature\nPT:2/2\nK:Madness:B\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i == 25       ? "Test Balance"
                     : i == 24     ? "Test Draw Dump"
                     : i == 23     ? "Test Conniver"
                     : i % 10 == 0 ? "Test Surprise"
                     : i % 5 == 0  ? "Test Millstone"
                     : i % 5 == 1  ? "Test Leng"
                     : i % 5 == 2  ? "Test Discarder"
                     : i % 5 == 3  ? "Test Wrath"
                                   : "Test Madman",
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiscardEntersBattlefieldTest : public ::testing::Test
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

Response::ResponseCode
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

unsigned optionWith(const Event_PromptRequest &req, const char *part)
{
    for (int i = 0; i < req.prompt().options_size(); ++i) {
        if (QString::fromStdString(req.prompt().options(i).label())
                .contains(QLatin1String(part), Qt::CaseInsensitive)) {
            return unsigned(i);
        }
    }
    return 99;
}

int count(Server_Player *player, const char *zone, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

void emptyHand(Server_Player *player)
{
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
    for (Server_Card *c : hand->getCards()) {
        CardToMove move;
        move.set_card_id(c->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, hand, {&move}, grave, 0, 0), Response::RespOk);
    }
}

TEST_F(DiscardEntersBattlefieldTest, AnOpponentsDiscardOfTheCardIsRefusedNotSentToTheGraveyard)
{
    startGame();
    emptyHand(players[1]);
    put(players[1], "Test Surprise", ZoneNames::HAND);
    emptyHand(players[0]);
    Server_Card *spell = put(players[0], "Test Millstone", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    EXPECT_EQ(code, Response::RespContextError);
    EXPECT_TRUE(noticeText(ges).contains("Test Surprise")) << noticeText(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Surprise"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Surprise"), 0);
}

TEST_F(DiscardEntersBattlefieldTest, YourOwnDiscardOfTheCardGoesToTheGraveyard)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Surprise", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Discarder", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    EXPECT_EQ(code, Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Surprise"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Surprise"), 0);
}

TEST_F(DiscardEntersBattlefieldTest, BalanceDoesNotDiscardTheCardToTheGraveyardForAnOpponent)
{
    startGame();
    for (Server_Player *p : players) {
        emptyHand(p);
    }
    put(players[1], "Test Surprise", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Balance", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Surprise"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Surprise"), 1);
}

TEST_F(DiscardEntersBattlefieldTest, ADelayedOwnDiscardStillMeetsAGraveyardReplacement)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Madman", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Discarder", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Madman"), 0); // madness exiles it instead
}

TEST_F(DiscardEntersBattlefieldTest, AnOwnDiscardBehindAnEarlierEffectStillMeetsAGraveyardReplacement)
{
    // Draw, then "discard your hand": the discard runs as the unprompted step behind the draw.
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Madman", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Draw Dump", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Madman"), 0); // madness exiles it instead
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Madman"), 0);
}

TEST_F(DiscardEntersBattlefieldTest, ConniveStoppedByAMoveBlockerSendsANotice)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Leng"); // an optional graveyard redirect the connive can't ask about
    Server_Card *doomed = put(players[0], "Test Wrath", ZoneNames::HAND);
    Server_Card *creature = put(players[0], "Test Madman");
    Server_Card *spell = put(players[0], "Test Conniver", ZoneNames::STACK);
    ASSERT_NE(doomed, nullptr);
    ASSERT_NE(creature, nullptr);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(creature->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowEvents;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    int choice = -1;
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].cardId == doomed->getId()) {
            choice = i;
        }
    }
    ASSERT_GE(choice, 0);
    GameEventStorage next;
    ASSERT_EQ(answer(players[0], pending->promptId, {unsigned(choice)}, next), Response::RespOk);
    EXPECT_TRUE(noticeText(next).contains("replacement effect")) << noticeText(next).toStdString();
    // The card stays in the hand, so a notice everyone gets must not name it.
    EXPECT_FALSE(noticeText(next).contains("Test Wrath")) << noticeText(next).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Wrath"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Wrath"), 1);
    EXPECT_EQ(creature->getCounter(creature->counterIdForType(QStringLiteral("P1P1"))), 0);
}

} // namespace
