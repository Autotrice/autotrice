/** @file reveal_look_test.cpp
 *  @brief Tests for RearrangeTopOfLibrary and RevealHand (REVEAL-LOOK): the support check, the order prompt, who
 *         sees the cards, shuffling, remembered cards and undo. Scripts are made-up cards.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"rearrange",
     "Name:Test Rearrange\nManaCost:U\nTypes:Sorcery\nA:SP$ RearrangeTopOfLibrary | Defined$ You | NumCards$ 3\n"},
    {"ponder", "Name:Test Ponder\nManaCost:U\nTypes:Sorcery\nA:SP$ RearrangeTopOfLibrary | Defined$ You | NumCards$ 3 "
               "| MayShuffle$ True\n"},
    {"lookhand", "Name:Test Lookhand\nManaCost:U\nTypes:Sorcery\nA:SP$ RevealHand | Defined$ Player.Opponent | Look$ "
                 "True | RememberRevealed$ True | SubAbility$ DBCleanup\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"showhand", "Name:Test Showhand\nManaCost:U\nTypes:Sorcery\nA:SP$ RevealHand | Defined$ You\n"},
    {"revealone", "Name:Test Revealone\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ Reveal | Defined$ You | RevealValid$ Creature | RememberRevealed$ True | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                  "SVar:X:Remembered$Amount\n"},
    {"revealany", "Name:Test Revealany\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ Reveal | Defined$ You | RevealValid$ Creature | AnyNumber$ True\n"},
    {"revealland", "Name:Test Revealland\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ Reveal | Defined$ You | RevealValid$ Land | RememberRevealed$ True | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 2 | ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
                   "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                   "SVar:X:Remembered$Amount\n"},
    {"revealzero", "Name:Test Revealzero\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ Reveal | Defined$ You | RevealValid$ Creature | NumCards$ X\n"
                   "SVar:X:Count$Valid Artifact.YouCtrl\n"},
    {"revealself", "Name:Test Revealself\nManaCost:U\nTypes:Sorcery\nA:SP$ Reveal | RevealDefined$ Self\n"},
    {"millreveal", "Name:Test Millreveal\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ Mill | NumCards$ 3 | Defined$ You | RememberMilled$ True | SubAbility$ DBReveal\n"
                   "SVar:DBReveal:DB$ Reveal | RevealDefined$ Remembered\n"},
    {"allvalidgrave", "Name:Test Allvalidgrave\nManaCost:U\nTypes:Sorcery\n"
                      "A:SP$ Reveal | ValidTgts$ Player | RevealAllValid$ Bear.inZoneGraveyard | RememberRevealed$ "
                      "True | SubAbility$ DBDraw\n"
                      "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBCleanup\n"
                      "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                      "SVar:X:Remembered$Amount\n"},
    {"allvalidhand", "Name:Test Allvalidhand\nManaCost:U\nTypes:Sorcery\n"
                     "A:SP$ Reveal | ValidTgts$ Player | RevealAllValid$ Card.nonLand+TargetedPlayerCtrl\n"},
    {"selfremember", "Name:Test Selfremember\nManaCost:U\nTypes:Sorcery\n"
                     "A:SP$ Reveal | RevealDefined$ Self | RememberRevealed$ True | SubAbility$ DBDraw\n"
                     "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBCleanup\n"
                     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                     "SVar:X:Remembered$Amount\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Rearrange", "Test Ponder", "Test Lookhand", "Test Showhand", "Test Revealone",
                             "Test Revealany", "Test Revealland", "Test Revealzero"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    // After the bears: the tests above read a fixed order (the test RNG always answers the lowest index), so new
    // cards go at the bottom of the deck to keep their hands as they were.
    for (const char *name :
         {"Test Revealself", "Test Millreveal", "Test Allvalidgrave", "Test Allvalidhand", "Test Selfremember"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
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

class RevealLookTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts the top @p count library cards of every player into their hand, so there is a hand to reveal.
    void fillHands(int count)
    {
        for (Server_Player *player : players) {
            Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
            Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
            for (int i = 0; i < count; ++i) {
                CardToMove move;
                move.set_card_id(0);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, hand, 0, 0), Response::RespOk);
            }
        }
    }

    /// Moves the first card called @p name from @p player's library to @p to and returns it there.
    static Server_Card *moveFromLibrary(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *destination = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            const int id = cards[i]->getId();
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, destination, 0, 0), Response::RespOk);
            for (Server_Card *moved : destination->getCards()) {
                if (moved->getId() == id) {
                    return moved;
                }
            }
            break;
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Aims the spell @p spell on the stack at the player @p target.
    static Response::ResponseCode aim(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        cmd.set_target_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdCreateArrow(cmd, rc, ges);
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

TEST_F(RevealLookTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("SP$ RearrangeTopOfLibrary | Defined$ You | NumCards$ 3 | MayShuffle$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ RearrangeTopOfLibrary | ValidTgts$ Player | NumCards$ 1")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ RearrangeTopOfLibrary | Defined$ You | NumCards$ 21"))
                    .contains(QStringLiteral("cap:RearrangeTopOfLibrary.NumCards")));
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse("DB$ RearrangeTopOfLibrary | Defined$ You | RearrangePlayer$ Targeted | NumCards$ 3"))
            .isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ RevealHand | Defined$ Player.Opponent | RememberRevealed$ True | SubAbility$ X")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ RevealHand | ValidTgts$ Opponent | Look$ True")),
              QStringList{});
    // automated by #1953: ImprintRevealed$ True keeps the revealed hand as Imprinted; another value stays manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ RevealHand | ValidTgts$ Opponent | ImprintRevealed$ True")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ RevealHand | ValidTgts$ Opponent | ImprintRevealed$ Maybe"))
                    .contains(QStringLiteral("param:RevealHand.ImprintRevealed")));
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ RevealHand | ValidTgts$ Opponent | Optional$ True")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("RearrangeTopOfLibrary")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("RevealHand")), nullptr);
}

TEST_F(RevealLookTest, RearrangePutsTheCardsBackInTheChosenOrderAndUndoRestoresThem)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Rearrange");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    ASSERT_EQ(full.prompt().options_size(), 3);
    EXPECT_EQ(full.prompt().options(0).card().id(), before[0]);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // others see no card
    EXPECT_EQ(library(players[0]), before);

    // Reverse the three: answer the options in the order 2, 1, 0.
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {2, 1, 0}, done), Response::RespOk);
    const QList<int> after = library(players[0]);
    EXPECT_EQ(after.mid(0, 3), (QList<int>{before[2], before[1], before[0]}));
    EXPECT_EQ(after.mid(3), before.mid(3));
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].reason().find("Test Bear"), std::string::npos);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(RevealLookTest, MayShuffleAsksAndAShuffleCannotBeUndone)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Ponder");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage order;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0, 1, 2}, order), Response::RespOk);
    const Event_PromptRequest confirm = requestOf(order);
    EXPECT_EQ(confirm.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], confirm.prompt().prompt_id(), {1}, done), Response::RespOk); // keep this order
    EXPECT_EQ(library(players[0]), before);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(RevealLookTest, ShufflingRefusesUndo)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Ponder");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage order;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0, 1, 2}, order), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(order).prompt().prompt_id(), {0}, done), Response::RespOk); // shuffle
    EXPECT_NE(undoResolve(players[0]), Response::RespOk);
}

TEST_F(RevealLookTest, RevealHandNamesTheCardsToEveryoneWithoutAPrompt)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Showhand");
    fillHands(3);
    const int handSize = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    const auto notices = noticesOf(ges, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), handSize);
    EXPECT_NE(notices[0].reason().find("revealed their hand"), std::string::npos);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(RevealLookTest, LookAtAnOpponentsHandShowsItOnlyToTheCaster)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Lookhand");
    fillHands(3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().max(), 0u);
    EXPECT_GT(full.prompt().options_size(), 0);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0);
    GameEventStorage next;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {}, next), Response::RespOk);
    if (pendingId() != 0u) { // the second opponent's hand
        GameEventStorage last;
        ASSERT_EQ(answer(players[0], requestOf(next).prompt().prompt_id(), {}, last), Response::RespOk);
    }
    EXPECT_EQ(pendingId(), 0u);
}

TEST_F(RevealLookTest, RevealSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ Reveal | Defined$ You | RevealValid$ Card.Artifact+YouCtrl | AnyNumber$ True | "
                  "RememberRevealed$ True | SubAbility$ X")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Reveal | RevealValid$ Dinosaur | Optional$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Reveal | RevealValid$ Creature | NumCards$ 2")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Reveal | RevealDefined$ Self")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Reveal | ValidTgts$ Player | RevealAllValid$ Card")),
              QStringList{});
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Reveal")), nullptr);
    const QMap<QString, QString> zeroSvars = {{QStringLiteral("X"), QStringLiteral("Count$Valid Artifact.YouCtrl")}};
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ Reveal | RevealValid$ Creature | NumCards$ X"), false, &zeroSvars),
        QStringList{});
}

TEST_F(RevealLookTest, RevealPicksOneMatchingCardTellsEveryoneAndRemembersIt)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Revealone");
    fillHands(10); // mostly bears
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    const int handSize = hand->getCards().size();
    const int libSize = players[0]->getZones().value(ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().min(), 1u);
    EXPECT_EQ(full.prompt().max(), 1u);
    EXPECT_GE(full.prompt().options_size(), 3);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // others see no card in the prompt
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0}, done), Response::RespOk);
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 1);
    EXPECT_NE(notices[0].reason().find("Test Bear"), std::string::npos); // everyone is told the name
    // Remembered$Amount was 1, so one card was drawn; the revealed card never left the hand.
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), libSize - 1);
    EXPECT_EQ(hand->getCards().size(), handSize + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handSize);
}

TEST_F(RevealLookTest, RevealAnyNumberMayPickNoneAndDoesNothingWithoutAValidCard)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Revealany");
    Server_Card *landSpell = cast(players[1], "Test Revealland");
    Server_Card *zeroSpell = cast(players[2], "Test Revealzero");
    fillHands(10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().min(), 0u);
    EXPECT_GE(full.prompt().max(), 2u);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0, 1}, done), Response::RespOk);
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 2);
    EXPECT_EQ(pendingId(), 0u);

    // No land in hand: nothing is asked or revealed, and the remembered amount is 0 so the Draw is skipped.
    const int handSize = players[1]->getZones().value(ZoneNames::HAND)->getCards().size();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[1], landSpell, ges2), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(noticesOf(ges2, Event_GameLogNotice::LIBRARY_LOOKED).isEmpty());
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::HAND)->getCards().size(), handSize);

    // NumCards$ X evaluates to 0 (no artifacts controlled): nothing is asked or revealed even with creatures in hand.
    GameEventStorage ges3;
    const auto rc3 = resolve(players[2], zeroSpell, ges3);
    const auto refused3 = noticesOf(ges3, Event_GameLogNotice::RESOLVE_REFUSED);
    ASSERT_EQ(rc3, Response::RespOk) << (refused3.isEmpty() ? std::string() : refused3[0].reason());
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(noticesOf(ges3, Event_GameLogNotice::LIBRARY_LOOKED).isEmpty());
}

TEST_F(RevealLookTest, RevealDefinedAndAllValidSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto check = [](const char *line) { return checkAbilityLink(ScriptAbility::parse(line)); };
    EXPECT_EQ(check("DB$ Reveal | RevealDefined$ Self"), QStringList{});
    EXPECT_EQ(check("DB$ Reveal | Defined$ You | RevealDefined$ Remembered | RememberRevealed$ True | SubAbility$ X"),
              QStringList{});
    EXPECT_EQ(check("DB$ Reveal | ValidTgts$ Player | RevealAllValid$ Card.nonLand+TargetedPlayerCtrl"), QStringList{});
    // A form the shared readers don't answer still names the parameter, not the API's other parameters.
    EXPECT_TRUE(check("DB$ Reveal | RevealDefined$ Bogus").contains(QStringLiteral("param:Reveal.RevealDefined")));
    EXPECT_TRUE(check("DB$ Reveal | ValidTgts$ Player | RevealAllValid$ Card.Bogus")
                    .contains(QStringLiteral("param:Reveal.RevealAllValid")));
}

TEST_F(RevealLookTest, RevealDefinedSelfRevealsTheSpellAndUndoMovesNothing)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Revealself");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    const auto notices = noticesOf(ges, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 1);
    EXPECT_EQ(notices[0].zone_name(), ZoneNames::STACK); // the spell itself, where it is
    EXPECT_NE(notices[0].reason().find("Test Revealself"), std::string::npos);
    EXPECT_NE(notices[0].reason().find("from the stack"), std::string::npos);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(RevealLookTest, RevealDefinedRememberedRevealsTheMilledCardsWhereTheyAre)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Millreveal");
    ASSERT_NE(spell, nullptr);
    const QList<Server_Card *> top = players[0]->getZones().value(ZoneNames::DECK)->getCards().mid(0, 3);
    QStringList milled;
    for (const Server_Card *card : top) {
        milled.append(card->getName());
    }
    const int graveBefore = players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 3);
    EXPECT_EQ(notices[0].zone_name(), ZoneNames::GRAVE); // revealed from the graveyard, not "from their hand"
    EXPECT_NE(notices[0].reason().find("from their graveyard"), std::string::npos);
    for (const QString &name : milled) {
        EXPECT_NE(notices[0].reason().find(name.toStdString()), std::string::npos) << name.toStdString();
    }
    int milledInGrave = 0;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::GRAVE)->getCards()) {
        milledInGrave += milled.contains(card->getName()) ? 1 : 0;
    }
    EXPECT_EQ(milledInGrave, 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), graveBefore); // the Mill is undone
}

TEST_F(RevealLookTest, RevealAllValidRevealsTheTargetedPlayersGraveyardAndRemembersIt)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Allvalidgrave");
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(moveFromLibrary(players[1], "Test Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(moveFromLibrary(players[1], "Test Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(moveFromLibrary(players[0], "Test Bear", ZoneNames::GRAVE), nullptr); // not the targeted player
    ASSERT_EQ(aim(players[0], spell, players[1]), Response::RespOk);
    const int hand = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    const int librarySize = players[0]->getZones().value(ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 2); // only the targeted player's two graveyard bears
    EXPECT_EQ(notices[0].zone_name(), ZoneNames::GRAVE);
    EXPECT_NE(notices[0].reason().find("Test Bear"), std::string::npos);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 2);
    // Remembered$Amount was 2: two cards drawn, and the revealed cards never moved.
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), hand + 2);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), librarySize - 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(RevealLookTest, RevealAllValidReadsTheTargetedPlayersHandForTargetedPlayerCtrl)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Allvalidhand");
    ASSERT_NE(spell, nullptr);
    fillHands(3);
    ASSERT_EQ(aim(players[0], spell, players[1]), Response::RespOk);
    const int theirs = players[1]->getZones().value(ZoneNames::HAND)->getCards().size();
    ASSERT_GT(theirs, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    // `TargetedPlayerCtrl` is the targeted player's hand, not their library or graveyard.
    EXPECT_EQ(notices[0].value(), theirs);
    EXPECT_EQ(notices[0].zone_name(), ZoneNames::HAND);
}

TEST_F(RevealLookTest, RevealDefinedRemembersWhatItRevealed)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Selfremember");
    ASSERT_NE(spell, nullptr);
    const int hand = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    const int librarySize = players[0]->getZones().value(ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 1);
    // Remembered$Amount was 1 from RememberRevealed$: one card was drawn.
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), hand + 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), librarySize - 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), hand);
}

} // namespace

TEST(ScriptAbilityFlag, FlagAndFlagState)
{
    const auto a = rules::ScriptAbility::parse(QStringLiteral("DB$ Dig | A$ True | B$ true | C$  True  | D$ False"));
    ASSERT_TRUE(a.isValid());
    EXPECT_TRUE(a.flag(QStringLiteral("A")));
    EXPECT_FALSE(a.flag(QStringLiteral("B")));
    EXPECT_TRUE(a.flag(QStringLiteral("B"), Qt::CaseInsensitive));
    EXPECT_TRUE(a.flag(QStringLiteral("C")));
    EXPECT_FALSE(a.flag(QStringLiteral("D")));
    EXPECT_FALSE(a.flag(QStringLiteral("Missing")));
    using S = rules::ScriptAbility::FlagState;
    EXPECT_EQ(a.flagState(QStringLiteral("A")), S::True);
    EXPECT_EQ(a.flagState(QStringLiteral("B")), S::Other);
    EXPECT_EQ(a.flagState(QStringLiteral("D")), S::Other);
    EXPECT_EQ(a.flagState(QStringLiteral("Missing")), S::Absent);
}
