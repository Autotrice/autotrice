/** @file t8_040_replacement_bodies_smaller_keys_part_2_of_test.cpp
 *  @brief T8-040: `Event$ GameWin | Layer$ CantHappen` is read as the can't-win shield, like the GameLoss can't-lose
 *         shield, and the life-end handler drops a shielded player from the winners of a WinsGame effect. Scripts are
 *         made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"win", "Name:Test Win\nManaCost:2 U\nTypes:Sorcery\nA:SP$ WinsGame | Defined$ You\n"},
    // The can't-win layer of a GameWin replacement, on a permanent or held by an Effect.
    {"cantwin", "Name:Test CantWin\nManaCost:3\nTypes:Artifact\n"
                "R:Event$ GameWin | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen | "
                "Description$ You can't win the game.\n"},
    {"oppcantwin", "Name:Test OppCantWin\nManaCost:3\nTypes:Artifact\n"
                   "R:Event$ GameWin | ActiveZones$ Battlefield | ValidPlayer$ Opponent | Layer$ CantHappen | "
                   "Description$ Your opponents can't win the game.\n"},
    {"cantlose", "Name:Test CantLose\nManaCost:3\nTypes:Artifact\n"
                 "R:Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen | "
                 "Description$ You can't lose the game.\n"},
    {"gatedcantwin", "Name:Test GatedCantWin\nManaCost:3\nTypes:Artifact\n"
                     "R:Event$ GameWin | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen | "
                     "IsPresent$ Creature.YouCtrl | Description$ As long as you control a creature, you can't win "
                     "the game.\n"},
    {"everybody", "Name:Test Everybody\nManaCost:1 W\nTypes:Instant\n"
                  "A:SP$ Effect | ReplacementEffects$ CantWin | SpellDescription$ Players can't win the game "
                  "this turn.\n"
                  "SVar:CantWin:Event$ GameWin | ValidPlayer$ Player | Layer$ CantHappen\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Win", "Test CantWin", "Test OppCantWin", "Test CantLose", "Test GatedCantWin", "Test Everybody"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Win", "main"); // a second copy for the gated test
    return deck.writeToString_Native().toStdString();
}

class T8_040ReplacementBodiesPart2Test : public ::testing::Test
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

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }
};

rules::ReplacementSpec parseReplacement(const char *line)
{
    rules::CardFace face;
    face.replacements.append(rules::ScriptAbility::parse(QString::fromLatin1(line)));
    return rules::ReplacementSpec::parse(face, face.replacements[0]);
}

} // namespace

// A battlefield `GameWin | Layer$ CantHappen` line is the applied can't-win shield, like the GameLoss can't-lose one.
TEST(T8_040ReplacementBodiesPart2, GameWinShieldIsRead)
{
    for (const auto &[line, who] :
         {std::pair{"Event$ GameWin | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen",
                    rules::ReplacementSpec::GameEndShield::Who::You},
          {"Event$ GameWin | ValidPlayer$ Opponent | Layer$ CantHappen",
           rules::ReplacementSpec::GameEndShield::Who::Opponent},
          {"Event$ GameWin | ValidPlayer$ Player | Layer$ CantHappen",
           rules::ReplacementSpec::GameEndShield::Who::Player}}) {
        const rules::ReplacementSpec spec = parseReplacement(line);
        EXPECT_EQ(spec.kind, rules::ReplacementSpec::GameWinShieldLine) << line;
        EXPECT_TRUE(spec.isApplied()) << line;
        EXPECT_TRUE(spec.gameWin.present) << line;
        EXPECT_FALSE(spec.gameLoss.present) << line;
        EXPECT_EQ(spec.gameWin.who, who) << line;
    }
}

// The reason of a GameWin shield is the same kind of narrowing the loss shield uses.
TEST(T8_040ReplacementBodiesPart2, GameWinShieldReadsItsReason)
{
    const rules::ReplacementSpec spec =
        parseReplacement("Event$ GameWin | ValidPlayer$ You | Layer$ CantHappen | ValidWinReason$ LifeReachedZero");
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::GameWinShieldLine);
    EXPECT_EQ(spec.gameWin.reason, QStringLiteral("LifeReachedZero"));
}

// An IsPresent$ gate is read with the shield (Gideon of the Trials) instead of refusing the line.
TEST(T8_040ReplacementBodiesPart2, GameWinShieldReadsItsGate)
{
    const rules::ReplacementSpec spec = parseReplacement(
        "Event$ GameWin | ValidPlayer$ Opponent | Layer$ CantHappen | IsPresent$ Planeswalker.Gideon+YouCtrl");
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::GameWinShieldLine);
    EXPECT_TRUE(spec.gameWin.condition.conditional);
}

// A body, another zone or another player is not the shield: the line stays a notice, never an applied replacement.
TEST(T8_040ReplacementBodiesPart2, GameWinWithABodyOrAnotherZoneStaysManual)
{
    for (const char *line : {"Event$ GameWin | ActiveZones$ Command | ValidPlayer$ You | Layer$ CantHappen",
                             "Event$ GameWin | ValidPlayer$ You | Layer$ CantHappen | ReplaceWith$ Body",
                             "Event$ GameWin | ValidPlayer$ Creature | Layer$ CantHappen"}) {
        const rules::ReplacementSpec spec = parseReplacement(line);
        EXPECT_NE(spec.kind, rules::ReplacementSpec::GameWinShieldLine) << line;
        EXPECT_FALSE(spec.gameWin.present) << line;
    }
}

// The support check keeps an Effect-held GameWin line (Everybody Lives! shape) instead of vetoing the face.
TEST(T8_040ReplacementBodiesPart2, EffectHeldGameWinShieldIsSupported)
{
    rules::CardFace face;
    face.abilities.append(rules::ScriptAbility::parse("SP$ Effect | ReplacementEffects$ CantWin"));
    face.svars.insert("CantWin", "Event$ GameWin | ValidPlayer$ Player | Layer$ CantHappen");
    const rules::FaceSupport support = rules::checkSupport(face);
    EXPECT_FALSE(support.vetoed);
    EXPECT_FALSE(support.vetoedByReplacement);
}

// A permanent saying "your opponents can't win the game" stops the opponent's win: no win notice and no concede.
TEST_F(T8_040ReplacementBodiesPart2Test, AnOpponentsCantWinLineStopsTheWin)
{
    startGame();
    put(players[1], "Test OppCantWin", ZoneNames::TABLE); // B's opponents (A) can't win
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Win", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// "You can't win the game" stops your own win the same way.
TEST_F(T8_040ReplacementBodiesPart2Test, ACantWinLineStopsOwnWin)
{
    startGame();
    put(players[0], "Test CantWin", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Win", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// A can't-win line on another player does not stop your win: the others are still offered a concede.
TEST_F(T8_040ReplacementBodiesPart2Test, ACantWinLineOnAnotherPlayerDoesNotStopTheWin)
{
    startGame();
    put(players[1], "Test CantWin", ZoneNames::TABLE); // B can't win; A can
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Win", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_TRUE(first.has_prompt());
    GameEventStorage second;
    ASSERT_EQ(answer(players[1], first.prompt().prompt_id(), {1}, second), Response::RespOk); // B declines
    const Event_PromptRequest next = requestOf(second);
    ASSERT_TRUE(next.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(players[2], next.prompt().prompt_id(), {1}, done), Response::RespOk); // C declines
}

// The IsPresent$ gate is measured: the shield applies only while it holds.
TEST_F(T8_040ReplacementBodiesPart2Test, AGatedCantWinLineAppliesOnlyWhileItsGateHolds)
{
    startGame();
    put(players[0], "Test GatedCantWin", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Win", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_TRUE(first.has_prompt()); // no creature yet: the gate does not hold
    GameEventStorage second;
    ASSERT_EQ(answer(players[1], first.prompt().prompt_id(), {1}, second), Response::RespOk);
    const Event_PromptRequest next = requestOf(second);
    ASSERT_TRUE(next.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(players[2], next.prompt().prompt_id(), {1}, done), Response::RespOk);

    put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage gated;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Win", ZoneNames::STACK), gated), Response::RespOk);
    EXPECT_FALSE(requestOf(gated).has_prompt());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// An Effect holding "players can't win the game" (Everybody Lives!) stops the win too.
TEST_F(T8_040ReplacementBodiesPart2Test, AnEffectHeldCantWinLineStopsTheWin)
{
    startGame();
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Everybody", ZoneNames::STACK), cast), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Win", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// The GameLoss shield is unchanged: the two shields read separate fields.
TEST_F(T8_040ReplacementBodiesPart2Test, GameLossShieldDoesNotStopAWin)
{
    startGame();
    put(players[0], "Test CantLose", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Win", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_TRUE(requestOf(ges).has_prompt());
    GameEventStorage second;
    ASSERT_EQ(answer(players[1], requestOf(ges).prompt().prompt_id(), {1}, second), Response::RespOk);
    const Event_PromptRequest next = requestOf(second);
    ASSERT_TRUE(next.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(players[2], next.prompt().prompt_id(), {1}, done), Response::RespOk);
}
