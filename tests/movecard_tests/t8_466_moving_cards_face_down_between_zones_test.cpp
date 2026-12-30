/** @file t8_466_moving_cards_face_down_between_zones_test.cpp
 *  @brief T8-466: a hand pick onto the battlefield face down (Tezzeret, Cruel Machinist) with a custom P/T and set
 * types.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"pick", "Name:Test Pick\nManaCost:U\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Card | ChangeNum$ 2 | "
             "FaceDown$ True | FaceDownPower$ 5 | FaceDownToughness$ 5 | FaceDownSetType$ Artifact & Creature\n"},
    {"plain", "Name:Test Plain\nManaCost:U\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Card | ChangeNum$ 1 | "
              "FaceDown$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Pick", "main");
    deck.addCard("Test Plain", "main");
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class FaceDownHandPickTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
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
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Resolves the spell called @p spellName and picks the first @p picks cards offered. Returns the events of the
    /// pick.
    void castAndPick(const QString &spellName, std::initializer_list<unsigned> picks, GameEventStorage &done)
    {
        for (int i = 0; i < 3; ++i) {
            put(players[0], "Test Bear", ZoneNames::HAND);
        }
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        const Event_PromptRequest pick = requestOf(ges);
        ASSERT_NE(pick.prompt().prompt_id(), 0u);
        ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), picks, done), Response::RespOk);
    }
};

/// The refusal reasons of the one ability on a test sorcery (empty when the server automates it).
QString reasonsOf(const char *ability)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2 U\nTypes:Sorcery\n") + QString::fromLatin1(ability) + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    if (s.abilities.isEmpty()) {
        return QStringLiteral("no ability");
    }
    return s.abilities.first().supported ? QString() : s.abilities.first().reasons.join(QLatin1Char(','));
}

TEST(T8_466Support, TezzeretsUltimateIsSupported)
{
    EXPECT_EQ(reasonsOf("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Card | "
                        "ChangeNum$ X | FaceDown$ True | FaceDownPower$ 5 | FaceDownToughness$ 5 | "
                        "FaceDownSetType$ Artifact & Creature\nSVar:X:Count$ValidHand Card.YouOwn")
                  .toStdString(),
              "");
}

TEST(T8_466Support, OddFaceDownHandShapesStayRefused)
{
    // Half a custom P/T, or a set-type list without Creature, is still refused.
    EXPECT_FALSE(reasonsOf("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Card | "
                           "FaceDown$ True | FaceDownPower$ 5")
                     .isEmpty());
    EXPECT_FALSE(reasonsOf("A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Card | "
                           "FaceDown$ True | FaceDownSetType$ Artifact")
                     .isEmpty());
    // A face-down hand pick to the library is not a shape the server plays.
    EXPECT_FALSE(reasonsOf("A:SP$ ChangeZone | Origin$ Hand | Destination$ Library | ChangeType$ Card | "
                           "FaceDown$ True")
                     .isEmpty());
}

TEST_F(FaceDownHandPickTest, PickedCardsEnterFaceDownAsFiveByFiveArtifactCreatures)
{
    startGame();
    GameEventStorage done;
    castAndPick("Test Pick", {0, 1}, done);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    for (Server_Card *entered : zone(players[0], ZoneNames::TABLE)->getCards()) {
        EXPECT_TRUE(entered->getFaceDown());
        EXPECT_TRUE(entered->getPtOverride());
        EXPECT_EQ(entered->getPT(), QStringLiteral("5/5"));
        QStringList types{QStringLiteral("Creature")};
        EXPECT_TRUE(game->eotApplyTypes(players[0]->getPlayerId(), entered->getId(), types));
        EXPECT_TRUE(types.contains(QStringLiteral("Artifact")));
        EXPECT_EQ(types.count(QStringLiteral("Creature")), 1);
    }
    // The card's name is not announced to the table when it enters face down.
    for (const auto *item : done.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            EXPECT_NE(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).card_name()),
                      QStringLiteral("Test Bear"));
        }
    }
}

TEST_F(FaceDownHandPickTest, WithoutCustomPTTheCardIsTheUsualTwoByTwo)
{
    startGame();
    GameEventStorage done;
    castAndPick("Test Plain", {0}, done);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *entered = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_TRUE(entered->getFaceDown());
    EXPECT_FALSE(entered->getPtOverride());
}

TEST_F(FaceDownHandPickTest, UndoPutsEachCardBackInTheHandFaceUp)
{
    startGame();
    GameEventStorage done;
    castAndPick("Test Pick", {0, 1}, done);
    const int inHand = zone(players[0], ZoneNames::HAND)->getCards().size() + 2;
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_GE(zone(players[0], ZoneNames::HAND)->getCards().size(), inHand);
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        EXPECT_FALSE(card->getFaceDown());
        EXPECT_FALSE(card->getPtOverride());
    }
}

} // namespace
