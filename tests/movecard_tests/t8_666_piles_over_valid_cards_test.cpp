/** @file t8_666_piles_over_valid_cards_test.cpp
 *  @brief T8-666: TwoPiles over `ValidCards$` in a RepeatEach pass per opponent (the shapes of Make an Example and
 *         Stand or Fall): each pass's chosen pile is remembered, and face-down creatures are never named.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/1\n"},
    {"example", "Name:Test Example\nManaCost:3 B\nTypes:Sorcery\n"
                "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBPiles | SubAbility$ DBSac\n"
                "SVar:DBPiles:DB$ TwoPiles | Defined$ Remembered | Separator$ Remembered | Chooser$ You | "
                "ValidCards$ Creature.RememberedPlayerCtrl | Zone$ Battlefield | RememberChosen$ True\n"
                "SVar:DBSac:DB$ SacrificeAll | Defined$ Remembered | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"stand", "Name:Test Stand\nManaCost:3 R\nTypes:Sorcery\n"
              "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBPiles | SubAbility$ DBOnlyBlock\n"
              "SVar:DBPiles:DB$ TwoPiles | Defined$ Remembered | Separator$ You | "
              "ValidCards$ Creature.RememberedPlayerCtrl | Zone$ Battlefield | RememberChosen$ True\n"
              "SVar:DBOnlyBlock:DB$ PumpAll | ValidCards$ Creature.OppCtrl+!IsRemembered | "
              "KW$ HIDDEN CARDNAME can't block. | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Example", "main");
    deck.addCard("Test Stand", "main");
    deck.addCard("Test Ogre", "main");
    for (int i = 0; i < 27; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PilesOverValidCardsTest : public ::testing::Test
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

    /// Answers the pending question as @p responder, keeping its option labels and text in `asked`.
    void reply(Server_Player *responder, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        ASSERT_EQ(pending->responderId, responder->getPlayerId());
        asked.append(pending->spec.text);
        for (const PromptOption &option : pending->spec.options) {
            asked.append(option.label);
        }
        ASSERT_EQ(answer(responder, pending->promptId, options, ges), Response::RespOk);
    }

    static bool onTable(Server_Player *player, const Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(const_cast<Server_Card *>(card));
    }

    bool cantBlock(Server_Player *player, const Server_Card *card) const
    {
        return game->eotKeywordsOf(player->getPlayerId(), card->getId())
            .contains(QString::fromLatin1(rules::kPumpCantBlock));
    }

    static QString notices(const GameEventStorage &ges)
    {
        QString all;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                all += QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).DebugString());
            }
        }
        return all;
    }

    QStringList asked;
};

TEST_F(PilesOverValidCardsTest, EveryOpponentSacrificesTheirOwnChosenPile)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *b1 = put(players[1], "Test Bear");
    Server_Card *b2 = put(players[1], "Test Bear");
    Server_Card *c1 = put(players[2], "Test Bear");
    Server_Card *c2 = put(players[2], "Test Bear");
    Server_Card *spell = put(players[0], "Test Example", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage e1, e2, e3, e4;
    reply(players[1], {0}, e1); // B separates: pile 1 is b1
    reply(players[0], {0}, e2);
    reply(players[2], {1}, e3); // C separates: pile 1 is c2
    reply(players[0], {0}, e4);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(onTable(players[0], mine));
    EXPECT_FALSE(onTable(players[1], b1)) << "the first opponent's pile is still remembered";
    EXPECT_TRUE(onTable(players[1], b2));
    EXPECT_TRUE(onTable(players[2], c1));
    EXPECT_FALSE(onTable(players[2], c2));
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(PilesOverValidCardsTest, EmptyChosenPilesSacrificeNothing)
{
    startGame();
    Server_Card *b = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Example", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage e1, e2;
    reply(players[1], {}, e1); // pile 1 is empty
    reply(players[0], {0}, e2);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(onTable(players[1], b));
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) << "the spell resolved";
}

TEST_F(PilesOverValidCardsTest, OnlyTheChosenPilesOfEveryOpponentCanBlock)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *b1 = put(players[1], "Test Bear");
    Server_Card *b2 = put(players[1], "Test Bear");
    Server_Card *c1 = put(players[2], "Test Bear");
    Server_Card *c2 = put(players[2], "Test Bear");
    Server_Card *spell = put(players[0], "Test Stand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage e1, e2, e3, e4;
    reply(players[0], {0}, e1); // A separates B's creatures: pile 1 is b1
    reply(players[1], {0}, e2);
    reply(players[0], {0}, e3); // A separates C's creatures: pile 1 is c1
    reply(players[2], {1}, e4); // C takes pile 2
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(cantBlock(players[0], mine));
    EXPECT_FALSE(cantBlock(players[1], b1));
    EXPECT_TRUE(cantBlock(players[1], b2));
    EXPECT_TRUE(cantBlock(players[2], c1));
    EXPECT_FALSE(cantBlock(players[2], c2));
}

TEST_F(PilesOverValidCardsTest, AFaceDownCreatureIsNeverNamed)
{
    startGame();
    Server_Card *hidden = put(players[1], "Test Ogre");
    ASSERT_NE(hidden, nullptr);
    hidden->setFaceDown(true);
    Server_Card *spell = put(players[0], "Test Example", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage e1, e2;
    reply(players[1], {0}, e1);
    reply(players[0], {0}, e2);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const QString shown = asked.join('\n');
    EXPECT_TRUE(shown.contains(QStringLiteral("a face-down card"))) << shown.toStdString();
    EXPECT_FALSE(shown.contains(QStringLiteral("Test Ogre"))) << shown.toStdString();
    const QString note = notices(e2);
    EXPECT_TRUE(note.contains(QStringLiteral("a face-down card"))) << note.toStdString();
    EXPECT_FALSE(note.contains(QStringLiteral("Test Ogre"))) << note.toStdString();
}

} // namespace
