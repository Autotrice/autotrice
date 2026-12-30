/** @file fix_1933_repeateach_frame_test.cpp
 *  @brief RepeatEach: frame each pass with its own subject and the real imprinted set (#1933): a pass reads only its
 *         own iteration card through Remembered (not cards an earlier link remembered), UseImprinted puts the
 *         iteration card in the imprinted set while Remembered keeps the real set, and a single-object key that sees
 *         more than one framed card is refused. Uses made-up scripts only.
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// The spell remembers an Elf through TargetOnly, then repeats over the Bears.
// - "frame" reads the iteration card as Remembered: the leftover Elf must not join the pass.
// - "imprint both" repeats with UseImprinted: Imprinted is the iteration card, Remembered stays the real set.
// - "imprint multi" repeats with UseImprinted while two cards are remembered: a single-object key must refuse.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"elf", "Name:Test Elf\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\n"},
    {"frame", "Name:Test Frame\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ TargetOnly | ValidTgts$ Creature.Elf | TargetMin$ 1 | TargetMax$ 1 | RememberObjects$ Targeted | "
              "SubAbility$ DBEach\n"
              "SVar:DBEach:DB$ RepeatEach | RepeatCards$ Creature.Bear | RepeatSubAbility$ DBRole\n"
              "SVar:DBRole:DB$ Token | TokenScript$ role_cursed | AttachedTo$ Remembered\n"},
    {"imprint both",
     "Name:Test Imprint Both\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ TargetOnly | ValidTgts$ Creature.Elf | TargetMin$ 1 | TargetMax$ 1 | RememberObjects$ Targeted | "
     "SubAbility$ DBEach\n"
     "SVar:DBEach:DB$ RepeatEach | RepeatCards$ Creature.Bear | UseImprinted$ True | RepeatSubAbility$ DBPut\n"
     "SVar:DBPut:DB$ Token | TokenScript$ role_cursed | AttachedTo$ Imprinted | SubAbility$ DBTap\n"
     "SVar:DBTap:DB$ Tap | Defined$ Remembered\n"},
    {"imprint multi",
     "Name:Test Imprint Multi\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ TargetOnly | ValidTgts$ Creature.Elf | TargetMin$ 2 | TargetMax$ 2 | RememberObjects$ Targeted | "
     "SubAbility$ DBEach\n"
     "SVar:DBEach:DB$ RepeatEach | RepeatCards$ Creature.Bear | UseImprinted$ True | RepeatSubAbility$ DBRole\n"
     "SVar:DBRole:DB$ Token | TokenScript$ role_cursed | AttachedTo$ Remembered\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Elf", "main");
    }
    for (const char *name : {"Test Frame", "Test Imprint Both", "Test Imprint Multi"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class Fix1933RepeateachFrameTest : public ::testing::Test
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
        server.library.addTokenScript("role_cursed",
                                      "Name:Cursed Role Token\nManaCost:no cost\nColors:black\nTypes:Enchantment Aura\n"
                                      "K:Enchant:Creature\nOracle:\n");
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

    static void aim(Server_Player *by, Server_Card *spell, Server_Player *owner, Server_Card *at)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(by->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(owner->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(at->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(by->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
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
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static QList<Server_Card *> tokensOn(Server_Player *player)
    {
        QList<Server_Card *> tokens;
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (!card->getTokenScript().isEmpty()) {
                tokens.append(card);
            }
        }
        return tokens;
    }
};

TEST_F(Fix1933RepeateachFrameTest, RepeatCardsFramesEachPassWithItsOwnCard)
{
    startGame();
    Server_Card *elf = put(players[0], "Test Elf");
    Server_Card *first = put(players[0], "Test Bear");
    Server_Card *second = put(players[0], "Test Bear");
    ASSERT_NE(elf, nullptr);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    Server_Card *spell = put(players[0], "Test Frame", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[0], elf);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    const QList<Server_Card *> tokens = tokensOn(players[0]);
    ASSERT_EQ(tokens.size(), 2) << noticeText(ges).toStdString();
    QSet<Server_Card *> hosts;
    for (Server_Card *token : tokens) {
        hosts.insert(token->getParentCard());
    }
    EXPECT_TRUE(hosts.contains(first)) << "the first pass is framed with the first Bear, not the remembered Elf";
    EXPECT_TRUE(hosts.contains(second)) << "the second pass is framed with the second Bear";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_TRUE(tokensOn(players[0]).isEmpty());
}

TEST_F(Fix1933RepeateachFrameTest, UseImprintedFramesImprintedAndKeepsTheRealRememberedSet)
{
    startGame();
    Server_Card *elf = put(players[0], "Test Elf");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(elf, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Test Imprint Both", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[0], elf);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    const QList<Server_Card *> tokens = tokensOn(players[0]);
    ASSERT_EQ(tokens.size(), 1) << noticeText(ges).toStdString();
    EXPECT_EQ(tokens.first()->getParentCard(), bear) << "AttachedTo$ Imprinted is the iteration card";
    EXPECT_TRUE(elf->getTapped()) << "Remembered still names the card an earlier link remembered";
    EXPECT_FALSE(bear->getTapped()) << "the iteration card is not in the remembered set";
}

TEST_F(Fix1933RepeateachFrameTest, SingleObjectKeyWithTwoFramedCardsIsRefused)
{
    startGame();
    Server_Card *first = put(players[0], "Test Elf");
    Server_Card *second = put(players[0], "Test Elf");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *spell = put(players[0], "Test Imprint Multi", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[0], first);
    aim(players[0], spell, players[0], second);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(noticeText(ges).contains(QLatin1String("more than one card"))) << noticeText(ges).toStdString();
    EXPECT_TRUE(tokensOn(players[0]).isEmpty()) << "a refusal changes nothing";
}

} // namespace
