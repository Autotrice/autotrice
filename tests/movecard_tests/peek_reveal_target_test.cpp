/** @file peek_reveal_target_test.cpp
 *  @brief PeekAndReveal with ValidTgts$ (a target player's library) and ImprintRevealed$: the support check and a
 *         targeted reveal on the server. Scripts are made-up cards.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"pry", "Name:Test Pry\nManaCost:U\nTypes:Sorcery\nA:SP$ PeekAndReveal | ValidTgts$ Opponent | NoPeek$ True\n"},
    {"chainpeek",
     "Name:Test Chain Peek\nManaCost:U\nTypes:Sorcery\nA:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBP\n"
     "SVar:DBP:DB$ PeekAndReveal | Defined$ ParentTarget | PeekAmount$ 1 | NoPeek$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"vessel", "Name:Test Vessel\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ PeekAndReveal | Cost$ T | NoPeek$ True | ImprintRevealed$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Pry", "main");
    deck.addCard("Test Vessel", "main");
    deck.addCard("Test Chain Peek", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PeekRevealTargetTest : public ::testing::Test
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

    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> library(Server_Player *player)
    {
        QList<int> result;
        for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
            result.append(card->getId());
        }
        return result;
    }
};

TEST_F(PeekRevealTargetTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | ValidTgts$ Player | NoPeek$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ PeekAndReveal | ValidTgts$ Opponent | NoPeek$ True | RememberRevealed$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ PeekAndReveal | NoPeek$ True | ImprintRevealed$ True")),
              QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | ValidTgts$ Creature | NoPeek$ True")).isEmpty());
    // #2977: Defined$ beside a target names whose libraries are read (Keen Duelist); "each player" stays manual.
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | ValidTgts$ Opponent | Defined$ TargetedAndYou")),
        QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | ValidTgts$ Opponent | Defined$ Player")).isEmpty());
    // t8-474: each target player's library is read, so two targets are fine.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | ValidTgts$ Player | TargetMin$ 2 | "
                                                    "TargetMax$ 2")),
              QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | ValidTgts$ Opponent | RevealOptional$ True"))
            .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | ImprintRevealed$ Maybe")).isEmpty());
    // A spell keeps the imprinted cards in the resolve's memory (automated by #1953).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | NoPeek$ True | ImprintRevealed$ True")),
              QStringList{});
}

TEST_F(PeekRevealTargetTest, PermanentImprintsRevealedCardAndUndoClearsIt)
{
    startGame();
    Server_Card *vessel = nullptr;
    {
        Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
        Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
        Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == QStringLiteral("Test Vessel")) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                ASSERT_EQ(players[0]->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
                vessel = table->getCards().last();
                break;
            }
        }
        (void)hand;
    }
    ASSERT_NE(vessel, nullptr);
    const QList<int> before = library(players[0]);
    Command_ActivateAbility activate;
    activate.set_card_id(vessel->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(token->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolveCmd, rc, ges), Response::RespOk);
    ASSERT_EQ(vessel->getImprintedCards().size(), 1);
    EXPECT_EQ(vessel->getImprintedCards().first(), players[0]->getZones().value(ZoneNames::DECK)->getCards().first());
    EXPECT_EQ(library(players[0]), before);

    Command_UndoResolve undo;
    ResponseContainer rc2(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_TRUE(vessel->getImprintedCards().isEmpty());
}

TEST_F(PeekRevealTargetTest, TargetedRevealNamesTheTargetsTopCardAndMovesNothing)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Pry");
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    const QList<int> before = library(players[1]);
    const QList<int> casterBefore = library(players[0]);
    GameEventStorage ges;
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    bool sawNotice = false;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::LIBRARY_LOOKED) {
            const std::string reason = event.GetExtension(Event_GameLogNotice::ext).reason();
            EXPECT_NE(reason.find("revealed Test "), std::string::npos) << reason;
            EXPECT_NE(reason.find("B's library"), std::string::npos) << reason;
            sawNotice = true;
        }
    }
    EXPECT_TRUE(sawNotice);
    EXPECT_EQ(library(players[1]), before);
    EXPECT_EQ(library(players[0]), casterBefore);
    Command_UndoResolve undo;
    ResponseContainer rc2(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(library(players[1]), before);
}

// DR2f: the reveal family reads the player an earlier targeting link chose (the shared player-API table).
struct Revealed
{
    bool sawNotice = false;
    std::string reason;
};

TEST_F(PeekRevealTargetTest, ChainedParentTargetPeeksTheTargetedPlayersLibraryAndUndoes)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Chain Peek");
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    const QList<int> before = library(players[1]);
    GameEventStorage ges;
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    Revealed seen;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::LIBRARY_LOOKED) {
            seen.sawNotice = true;
            seen.reason = event.GetExtension(Event_GameLogNotice::ext).reason();
        }
    }
    EXPECT_TRUE(seen.sawNotice);
    EXPECT_NE(seen.reason.find("B's library"), std::string::npos) << seen.reason;
    EXPECT_EQ(library(players[1]), before);
    Command_UndoResolve undo;
    ResponseContainer rc2(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(library(players[1]), before);
}

TEST_F(PeekRevealTargetTest, SupportCheckChainedRevealForms)
{
    for (const char *who : {"Targeted", "ParentTarget", "TargetedController"}) {
        for (const char *api : {"RevealHand", "Reveal | RevealValid$ Card", "PeekAndReveal | NoPeek$ True"}) {
            const QString text = QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\n"
                                                "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBR\n"
                                                "SVar:DBR:DB$ %1 | Defined$ %2\n")
                                     .arg(QString::fromLatin1(api), QString::fromLatin1(who));
            const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
            ASSERT_EQ(s.abilities.size(), 1);
            EXPECT_TRUE(s.abilities[0].supported)
                << text.toStdString() << s.abilities[0].reasons.join(",").toStdString();
        }
    }
}

} // namespace
