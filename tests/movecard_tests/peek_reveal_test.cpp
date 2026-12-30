/** @file peek_reveal_test.cpp
 *  @brief Tests for PeekAndReveal (CHOICE-APIS): the support check, the pick and order prompts, who sees the
 *         cards, stale answers and undo. Scripts are made-up cards.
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
    {"peek", "Name:Test Peek\nManaCost:U\nTypes:Sorcery\nA:SP$ PeekAndReveal | PeekAmount$ 2 | NoReveal$ True\n"},
    {"reveal", "Name:Test Reveal\nManaCost:U\nTypes:Sorcery\nA:SP$ PeekAndReveal | NoPeek$ True | RememberRevealed$ "
               "True | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"maybe", "Name:Test Maybe\nManaCost:U\nTypes:Sorcery\nA:SP$ PeekAndReveal | RevealValid$ Creature,Sorcery | "
              "RevealOptional$ True\n"},
    {"zombie", "Name:Test Zombie Look\nManaCost:U\nTypes:Sorcery\nA:SP$ PeekAndReveal | RevealValid$ Zombie | "
               "RevealOptional$ True\n"},
    {"everyone", "Name:Test Everyone\nManaCost:U\nTypes:Sorcery\nA:SP$ PeekAndReveal | Defined$ Player | "
                 "RememberRevealed$ True\n"},
    {"spy", "Name:Test Spy\nManaCost:U\nTypes:Sorcery\nA:SP$ PeekAndReveal | Defined$ Opponent | NoReveal$ True\n"},
    {"peekremember", "Name:Test Peek Remember\nManaCost:U\nTypes:Sorcery\nA:SP$ PeekAndReveal | NoPeek$ True | "
                     "NoReveal$ True | RememberPeeked$ True | SubAbility$ DBHand\n"
                     "SVar:DBHand:DB$ ChangeZone | Origin$ Library | Destination$ Hand | Defined$ Remembered\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"big", "Name:Test Big\nManaCost:3 G\nTypes:Creature Giant\nPT:4/4\n"},
    {"xspell", "Name:Test Xspell\nManaCost:X G\nTypes:Creature Elemental\nPT:1/1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"rashmi", "Name:Test Rashmi\nManaCost:2 G U\nTypes:Legendary Creature Elf Druid\nPT:2/3\n"
               "T:Mode$ SpellCast | ValidActivatingPlayer$ You | ActivatorThisTurnCast$ EQ1 | ValidCard$ Card | "
               "Execute$ DBReveal | TriggerZones$ Battlefield\n"
               "SVar:DBReveal:DB$ PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card | RememberRevealed$ True | "
               "SubAbility$ DBMayCast\n"
               "SVar:DBMayCast:DB$ Play | Defined$ Remembered | ForgetRemembered$ True | WithoutManaCost$ True | "
               "ValidSA$ Spell | Optional$ True | ConditionDefined$ Remembered | ConditionPresent$ Card.nonLand | "
               "ConditionCompare$ EQ1 | ConditionCheckSVar$ X | ConditionSVarCompare$ GTY | SubAbility$ DBChangeZone\n"
               "SVar:DBChangeZone:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | "
               "NoShuffle$ True | ForgetChanged$ True\n"
               "SVar:X:TriggeredCard$CardManaCost\nSVar:Y:Remembered$CardManaCost\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Peek", "Test Reveal", "Test Maybe", "Test Zombie Look", "Test Everyone", "Test Spy",
                             "Test Peek Remember", "Test Big", "Forest", "Test Rashmi", "Test Xspell"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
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

class PeekRevealTest : public ::testing::Test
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

TEST_F(PeekRevealTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | PeekAmount$ 3 | NoReveal$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("DB$ PeekAndReveal | NoPeek$ True | RememberRevealed$ True | SubAbility$ X")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ PeekAndReveal | Defined$ You | PeekAmount$ 6 | NoReveal$ True | RememberPeeked$ True")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | PeekAmount$ 21"))
                    .contains(QStringLiteral("cap:PeekAndReveal.PeekAmount")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | PeekAmount$ X"))
                    .contains(QStringLiteral("expr:PeekAndReveal.PeekAmount")));
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | Defined$ Player")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | Defined$ Opponent | NoPeek$ True")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | Defined$ Targeted")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | Defined$ Player | RevealOptional$ True")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | ValidTgts$ Opponent | NoPeek$ True")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | RevealValid$ Creature | RevealOptional$ True")),
        QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | RevealValid$ Card.sharesCreatureTypeWith")),
              QStringList{});
    // sharesCreatureTypeWith Targeted is a readable selector since E3 (#1401).
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | RevealValid$ Card.sharesCreatureTypeWith Targeted"))
            .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | RevealOptional$ Maybe")).isEmpty());
    // A spell keeps the imprinted cards in the resolve's memory (automated by #1953).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ PeekAndReveal | PeekAmount$ 10 | ImprintRevealed$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ PeekAndReveal | PeekAmount$ 10 | ImprintRevealed$ True")),
              QStringList{});
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("PeekAndReveal")), nullptr);
}

TEST_F(PeekRevealTest, PeekShowsTheCardsOnlyToTheCasterAndMovesNothing)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Peek");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().max(), 0u);
    ASSERT_EQ(full.prompt().options_size(), 2);
    EXPECT_EQ(full.prompt().options(0).card().id(), before[0]);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // others see no card
    EXPECT_EQ(library(players[0]), before);

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {}, done), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 2);
    EXPECT_EQ(notices[0].reason().find("Test Bear"), std::string::npos); // the notice names no card
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(PeekRevealTest, RevealNamesTheTopCardToEveryoneWithoutAPrompt)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Reveal");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(library(players[0]), before);
    const auto notices = noticesOf(ges, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_NE(notices[0].reason().find("revealed"), std::string::npos);
}

TEST_F(PeekRevealTest, OptionalRevealAsksAfterThePeekAndRevealsOnlyOnYes)
{
    for (const bool yes : {true, false}) {
        delete game;
        game = nullptr;
        startGame();
        Server_Card *spell = cast(players[0], "Test Maybe");
        const QList<int> before = library(players[0]);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        GameEventStorage asked;
        ASSERT_EQ(answer(players[0], pendingId(), {}, asked), Response::RespOk);
        const Event_PromptRequest confirm = requestOf(asked);
        ASSERT_EQ(confirm.prompt().kind(), ServerInfo_Prompt::CONFIRM);
        ASSERT_EQ(confirm.prompt().options_size(), 2);
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], pendingId(), {yes ? 0u : 1u}, done), Response::RespOk);
        const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
        ASSERT_EQ(notices.size(), 1);
        EXPECT_EQ(notices[0].reason().find("revealed Test") != std::string::npos, yes);
        EXPECT_EQ(library(players[0]), before);
    }
}

TEST_F(PeekRevealTest, ACardThatDoesNotMatchCannotBeRevealed)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Zombie Look");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(answer(players[0], pendingId(), {}, asked), Response::RespOk);
    ASSERT_EQ(requestOf(asked).prompt().options_size(), 1); // only "don't reveal"
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {0u}, done), Response::RespOk);
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].reason(), "revealed nothing");
}

TEST_F(PeekRevealTest, DefinedPlayerRevealsTheTopOfEveryLibrary)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Everyone");
    const QList<int> before = library(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    const auto notices = noticesOf(ges, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 3);
    EXPECT_NE(notices[1].reason().find("from B's library"), std::string::npos);
    EXPECT_EQ(library(players[1]), before);
}

TEST_F(PeekRevealTest, PeekingAtOpponentsAsksTheCasterOncePerLibrary)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Spy");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_EQ(first.prompt().options_size(), 1);
    EXPECT_EQ(first.prompt().options(0).card().id(), library(players[1])[0]);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // not even the owner sees it
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], pendingId(), {}, second), Response::RespOk);
    EXPECT_EQ(requestOf(second).prompt().options(0).card().id(), library(players[2])[0]);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {}, done), Response::RespOk);
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 2);
    EXPECT_EQ(notices[0].reason().find("Test Bear"), std::string::npos);
}

// NoPeek$ hides the cards from the player, but Forge still remembers them for the later links.
TEST_F(PeekRevealTest, NoPeekStillRemembersTheLookedAtCards)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Peek Remember");
    ASSERT_NE(spell, nullptr);
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_Card *top = deck->getCards().first();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::HAND)->getCards().contains(top))
        << "the remembered top card went to the hand";
    EXPECT_FALSE(deck->getCards().contains(top));
}

} // namespace

TEST_F(PeekRevealTest, RashmiPlayGateComparingManaValuesIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(kScripts[sizeof(kScripts) / sizeof(kScripts[0]) - 1][1]);
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList all;
    for (const auto &ability : support.abilities) {
        all += ability.reasons;
    }
    EXPECT_TRUE(all.isEmpty()) << all.join(",").toStdString();
}

class RashmiTest : public PeekRevealTest
{
protected:
    /// Moves the first card called @p name between two of @p player's zones outside any command.
    static Server_Card *moveTo(Server_Player *player, const QString &name, const char *from, const char *to, int x = 0)
    {
        Server_CardZone *source = player->getZones().value(from);
        Server_CardZone *target = player->getZones().value(to);
        const QList<Server_Card *> cards = source->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                Server_Card *card = cards[i];
                CardToMove move;
                move.set_card_id(QLatin1String(from) == QLatin1String(ZoneNames::DECK) ? i : card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, source, {&move}, target, x, 0), Response::RespOk);
                return card;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's cast of @p card from hand, so the trigger offers run.
    void castFromHand(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        ResponseContainer rc(0);
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    Server_Card *offer() const
    {
        for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    int offerCount() const
    {
        int n = 0;
        for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger();
        }
        return n;
    }

    /// Sets up Rashmi on the table, @p top on top of the library, and casts a mana value 4 spell.
    /// Returns the top card, or null.
    Server_Card *setup(const QString &top)
    {
        startGame();
        moveTo(players[0], "Test Rashmi", ZoneNames::DECK, ZoneNames::TABLE);
        Server_Card *big = moveTo(players[0], "Test Big", ZoneNames::DECK, ZoneNames::HAND);
        Server_Card *wanted = moveTo(players[0], top, ZoneNames::DECK, ZoneNames::DECK, 0);
        EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getName(), top);
        castFromHand(players[0], big);
        return players[0]->getZones().value(ZoneNames::DECK)->getCards().first() ? wanted : nullptr;
    }

    /// Resolves the trigger offer and acknowledges the peek, leaving the free-cast question (if any) pending.
    void resolveOffer()
    {
        ASSERT_EQ(offerCount(), 1);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer(), ges), Response::RespOk);
        ASSERT_NE(pendingId(), 0u);
        GameEventStorage peeked;
        ASSERT_EQ(answer(players[0], pendingId(), {}, peeked), Response::RespOk);
    }

    QStringList names(const char *zoneName) const
    {
        QStringList result;
        for (const Server_Card *card : players[0]->getZones().value(zoneName)->getCards()) {
            result.append(card->getName());
        }
        return result;
    }
};

TEST_F(RashmiTest, CheaperTopCardMayBeCastFreeAndThenIsNotPutInHand)
{
    setup("Test Bear");
    const int handBefore = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    resolveOffer();
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {0u}, done), Response::RespOk);
    EXPECT_TRUE(names(ZoneNames::STACK).contains("Test Bear"));
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_FALSE(names(ZoneNames::HAND).contains("Test Bear"));
}

TEST_F(RashmiTest, DecliningTheFreeCastPutsTheRevealedCardInHand)
{
    setup("Test Bear");
    resolveOffer();
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {1u}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(names(ZoneNames::HAND), QStringList{"Test Bear"});
    EXPECT_FALSE(names(ZoneNames::STACK).contains("Test Bear"));
}

TEST_F(RashmiTest, ALandGoesStraightToHandWithoutAnOffer)
{
    setup("Forest");
    resolveOffer();
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(names(ZoneNames::HAND), QStringList{"Forest"});
}

TEST_F(RashmiTest, ACardOfEqualOrGreaterManaValueGoesStraightToHand)
{
    startGame();
    moveTo(players[0], "Test Rashmi", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *cheap = moveTo(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    moveTo(players[0], "Test Big", ZoneNames::DECK, ZoneNames::DECK, 0);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getName(), "Test Big");
    castFromHand(players[0], cheap); // mana value 2 against a revealed mana value 4
    resolveOffer();
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(names(ZoneNames::HAND), QStringList{"Test Big"});
}

TEST_F(RashmiTest, OnlyTheFirstSpellEachTurnTriggers)
{
    setup("Test Bear");
    resolveOffer();
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {1u}, done), Response::RespOk);
    Server_Card *second = moveTo(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    castFromHand(players[0], second);
    EXPECT_EQ(offerCount(), 0);
}

TEST_F(RashmiTest, UndoReturnsTheRevealedCardToTheLibrary)
{
    setup("Test Bear");
    const QStringList libraryBefore = names(ZoneNames::DECK);
    resolveOffer();
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {1u}, done), Response::RespOk);
    ASSERT_EQ(names(ZoneNames::HAND), QStringList{"Test Bear"});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(names(ZoneNames::HAND).isEmpty());
    EXPECT_EQ(names(ZoneNames::DECK), libraryBefore);
}

TEST_F(RashmiTest, AnXSpellCountsItsPaidXWhenComparedWithTheRevealedCard)
{
    startGame();
    moveTo(players[0], "Test Rashmi", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *xspell = moveTo(players[0], "Test Xspell", ZoneNames::DECK, ZoneNames::HAND);
    moveTo(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::DECK, 0);
    castFromHand(players[0], xspell);
    for (Server_Card *onStack : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (onStack->getName() == "Test Xspell") {
            onStack->setXPaid(3); // mana value 4 on the stack (CR 202.3e) against the revealed mana value 2
        }
    }
    resolveOffer();
    EXPECT_NE(pendingId(), 0u) << "the free cast is offered";
}

TEST_F(RashmiTest, ACardOfExactlyEqualManaValueGoesStraightToHand)
{
    startGame();
    moveTo(players[0], "Test Rashmi", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *cheap = moveTo(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    moveTo(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::DECK, 0);
    castFromHand(players[0], cheap); // mana value 2 against a revealed mana value 2
    resolveOffer();
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(names(ZoneNames::HAND), QStringList{"Test Bear"});
}

TEST_F(PeekRevealTest, AnAskingLinkOnRememberedAfterALookStaysManualWhenTheHandlerDoesNotAsk)
{
    // Optional$ is asked before the guard reads the gate, so it would prompt before the look ran.
    const rules::CardScript script = rules::CardScript::parse(
        "Name:Test Look Ask\nManaCost:U\nTypes:Sorcery\n"
        "A:SP$ PeekAndReveal | PeekAmount$ 1 | RememberRevealed$ True | SubAbility$ DBCounter\n"
        "SVar:DBCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | Optional$ True | "
        "ConditionDefined$ Remembered | ConditionPresent$ Card.nonLand | ConditionCompare$ EQ1 | "
        "ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\nSVar:X:Remembered$CardManaCost\n");
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList all;
    for (const auto &ability : support.abilities) {
        all += ability.reasons;
    }
    EXPECT_TRUE(all.contains(QStringLiteral("condition:Remembered"))) << all.join(",").toStdString();
}
