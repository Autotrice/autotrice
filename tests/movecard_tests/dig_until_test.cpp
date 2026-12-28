/** @file dig_until_test.cpp
 *  @brief Tests for DigUntil and Dig with ChangeValid$ (DIG-S2): the support check, the order prompt, where the
 *         found and revealed cards go, remembered cards, the reveal cap and undo. Scripts are made-up cards.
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

#include <algorithm>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The grouped-test build defines the global `RNG_Abstract *rng = nullptr;` this file assigns below.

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
    {"dighand", "Name:Test Dig Hand\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Land | FoundDestination$ "
                "Hand | RevealedDestination$ Library | RevealedLibraryPosition$ -1\n"},
    {"digfield", "Name:Test Dig Field\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Land | "
                 "FoundDestination$ Battlefield | RevealedDestination$ Graveyard\n"},
    {"digrandom",
     "Name:Test Dig Random\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Land | FoundDestination$ Hand | "
     "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | RevealRandomOrder$ True\n"},
    {"dignone", "Name:Test Dig None\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Artifact | "
                "FoundDestination$ Hand | RevealedDestination$ Graveyard\n"},
    {"digremember",
     "Name:Test Dig Remember\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Land | FoundDestination$ Exile | "
     "RevealedDestination$ Graveyard | RememberFound$ True | SubAbility$ DBBack\n"
     "SVar:DBBack:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand | SubAbility$ "
     "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"digland",
     "Name:Test Dig Land\nManaCost:G\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 4 | ChangeNum$ 1 | ChangeValid$ Card.Land\n"},
    {"digtwo", "Name:Test Dig Two\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Land | Amount$ 2 | "
               "FoundDestination$ Hand | RevealedDestination$ Graveyard\n"},
    {"digeach", "Name:Test Dig Each\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Defined$ Player | Valid$ Card.Land | "
                "FoundDestination$ Exile | RevealedDestination$ Graveyard\n"},
    {"digopp", "Name:Test Dig Opp\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Defined$ Player.Opponent | Valid$ Land "
               "| RevealedDestination$ Library\n"},
    {"digtapped", "Name:Test Dig Tapped\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Land | FoundDestination$ "
                  "Battlefield | Tapped$ True | RevealedDestination$ Library | RevealRandomOrder$ True\n"},
    {"digtgt", "Name:Test Dig Tgt\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | ValidTgts$ Player | Valid$ Card.Land | "
               "FoundDestination$ Hand | RevealedDestination$ Graveyard\n"},
    {"digshuf",
     "Name:Test Dig Shuffle\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Land | FoundDestination$ "
     "Hand | RevealedDestination$ Library | RevealedLibraryPosition$ -1 | Shuffle$ True\n"},
    {"digctrlorder",
     "Name:Test Dig Ctrl Order\nManaCost:2 R\nTypes:Instant\n"
     "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | SubAbility$ DBDig\n"
     "SVar:DBDig:DB$ DigUntil | Defined$ TargetedController | Valid$ Card.Land | FoundDestination$ Hand | "
     "RevealedDestination$ Library | RevealedLibraryPosition$ -1\n"},
    {"digctrlshuffle",
     "Name:Test Dig Ctrl Shuffle\nManaCost:3 G\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | SubAbility$ DBDig\n"
     "SVar:DBDig:DB$ DigUntil | Defined$ TargetedController | Valid$ Card.Land | FoundDestination$ Battlefield | "
     "RevealedDestination$ Library | Shuffle$ True\n"},
    {"digctrlplayer",
     "Name:Test Dig Ctrl Player Tgt\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ Pump | ValidTgts$ Player | SubAbility$ DBDig\n"
     "SVar:DBDig:DB$ DigUntil | Defined$ TargetedController | Valid$ Card.Land | FoundDestination$ Hand | "
     "RevealedDestination$ Library | RevealedLibraryPosition$ -1\n"},
    {"digwalker", "Name:Test Dig Jace\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Card.Planeswalker | "
                  "FoundDestination$ Battlefield | RevealedDestination$ Graveyard\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck(int unscripted = 0)
{
    DeckList deck;
    for (int i = 0; i < unscripted; ++i) {
        deck.addCard("Test Unscripted Oddity", "main"); // LIB-UNKNOWN: no script under this name
    }
    for (const char *name : {"Test Dig Hand",         "Test Dig Field",
                             "Test Dig Random",       "Test Dig None",
                             "Test Dig Remember",     "Test Dig Land",
                             "Test Dig Two",          "Test Dig Each",
                             "Test Dig Opp",          "Test Dig Tapped",
                             "Test Dig Tgt",          "Test Dig Shuffle",
                             "Test Dig Ctrl Order",   "Test Dig Ctrl Order",
                             "Test Dig Ctrl Order",   "Test Dig Ctrl Order",
                             "Test Dig Ctrl Shuffle", "Test Dig Ctrl Player Tgt",
                             "Test Dig Jace",         "Test Walker"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 70; ++i) {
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

class DigUntilTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    int unscriptedCards = 0; ///< copies of a card with no script in every deck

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
            cmd.set_deck(makeDeck(unscriptedCards));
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
                const QList<Server_Card *> before = stack->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                for (Server_Card *moved : stack->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *putTable(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = table->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
                for (Server_Card *moved : table->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void
    pointArrow(Server_Player *caster, Server_Card *spell, Server_Player *targetPlayer, Server_Card *targetCard)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(targetPlayer->getPlayerId());
        if (targetCard) {
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(targetCard->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    /// Makes the first Test Forest of the library sit at @p index: forests above it go to the bottom, a forest below
    /// it is moved up. The cards above it are never lands.
    static void forestAt(Server_Player *player, int index)
    {
        cardAt(player, index, QStringLiteral("Test Forest"));
    }

    static void cardAt(Server_Player *player, int index, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        for (int tries = 0; tries < 20; ++tries) {
            int first = -1;
            const QList<Server_Card *> cards = deck->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    first = i;
                    break;
                }
            }
            ASSERT_GE(first, 0);
            if (first == index) {
                return;
            }
            CardToMove move;
            move.set_card_id(first);
            GameEventStorage ges;
            const int target = first > index ? index : int(cards.size()) - 1;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, target, 0), Response::RespOk);
            if (first > index) {
                return;
            }
        }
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

TEST_F(DigUntilTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ DigUntil | Valid$ Card.Land | FoundDestination$ Hand | "
                  "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | RevealRandomOrder$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ DigUntil | Valid$ Saga | FoundDestination$ Battlefield | "
                  "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | RevealRandomOrder$ True")),
              QStringList{});
    // What stays manual, and why.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | Defined$ TriggeredTarget"))
                    .contains(QStringLiteral("dig:player")));
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | Amount$ 2")), QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | Amount$ X"))
                    .contains(QStringLiteral("dig:amount")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | Amount$ 0"))
                    .contains(QStringLiteral("dig:amount")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | FoundDestination$ PlanarDeck"))
                    .contains(QStringLiteral("dig:found-destination")));
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | RevealedLibraryPosition$ 0")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | RevealedLibraryPosition$ 2"))
                    .contains(QStringLiteral("dig:library-position")));
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | GainControl$ True")).isEmpty());
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | ImprintFound$ True")).isEmpty());
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | NoMoveRevealed$ True")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Dig | DigNum$ 4 | ChangeNum$ 1 | ChangeValid$ Card.Land")),
              QStringList{});
    for (const char *who : {"Player", "Opponent", "Player.Opponent"}) {
        EXPECT_TRUE(
            checkAbilityLink(ScriptAbility::parse(QStringLiteral("DB$ DigUntil | Valid$ Land | Defined$ %1").arg(who)))
                .isEmpty());
    }
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Land | Tapped$ True"))
                    .contains(QStringLiteral("param:DigUntil.Tapped")));
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("DigUntil")), nullptr);
    // DIG-VALIDTGTS / DIG-SHUFFLE
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ DigUntil | ValidTgts$ Player | Valid$ Card.Land")).isEmpty());
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ DigUntil | ValidTgts$ Opponent | Valid$ Card.Land")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ DigUntil | ValidTgts$ Creature | Valid$ Card.Land"))
                    .contains(QStringLiteral("param:DigUntil.ValidTgts")));
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ DigUntil | ValidTgts$ Player | Defined$ You | Valid$ Card.Land"))
            .contains(QStringLiteral("param:DigUntil.ValidTgts")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | Shuffle$ True")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Valid$ Card.Land | Shuffle$ X"))
                    .contains(QStringLiteral("param:DigUntil.Shuffle")));
}

TEST_F(DigUntilTest, TargetedControllerRequiresChainedTargetSupport)
{
    using rules::CardFace;
    using rules::checkAbilityLink;
    using rules::checkSupport;
    using rules::ScriptAbility;
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DigUntil | Defined$ TargetedController | Valid$ Creature | "
                                                      "FoundDestination$ Battlefield | RevealedDestination$ Library | "
                                                      "Shuffle$ True"))
                    .contains(QStringLiteral("dig:player")));

    CardFace chained;
    chained.abilities.append(ScriptAbility::parse("SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                                  "ValidTgts$ Creature | SubAbility$ DBDig"));
    chained.svars.insert("DBDig", "DB$ DigUntil | Defined$ TargetedController | Valid$ Creature | "
                                  "FoundDestination$ Battlefield | RevealedDestination$ Library | Shuffle$ True");
    const auto chainedSupport = checkSupport(chained);
    ASSERT_FALSE(chainedSupport.abilities.isEmpty());
    EXPECT_TRUE(chainedSupport.abilities[0].supported) << chainedSupport.abilities[0].reasons.join(",").toStdString();

    CardFace ownTarget;
    ownTarget.abilities.append(ScriptAbility::parse("SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                                    "ValidTgts$ Creature | SubAbility$ DBDig"));
    ownTarget.svars.insert("DBDig", "DB$ DigUntil | Defined$ TargetedController | ValidTgts$ Player | "
                                    "Valid$ Creature | FoundDestination$ Hand | RevealedDestination$ Library");
    EXPECT_FALSE(checkSupport(ownTarget).abilities[0].supported);
}

TEST_F(DigUntilTest, TargetedControllerOrderCardsShuffleUndoAndRefusals)
{
    startGame();
    // 1) ORDER_CARDS on TargetedController (players[1]) + undo.
    Server_Card *target = putTable(players[1], "Test Bear");
    Server_Card *orderSpell = cast(players[0], "Test Dig Ctrl Order");
    pointArrow(players[0], orderSpell, players[1], target);
    forestAt(players[1], 2);
    const QList<int> beforeOrder = library(players[1]);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], orderSpell, ges), Response::RespOk);
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        EXPECT_EQ(pending->responderId, players[1]->getPlayerId());
        const Event_PromptRequest order = requestOf(ges);
        EXPECT_EQ(order.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
        ASSERT_EQ(order.prompt().options_size(), 2);
        EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0);

        // Wrong responder cannot answer; controller answers clean ORDER_CARDS.
        GameEventStorage wrong;
        EXPECT_NE(answer(players[0], order.prompt().prompt_id(), {1, 0}, wrong), Response::RespOk);
        GameEventStorage done;
        ASSERT_EQ(answer(players[1], order.prompt().prompt_id(), {1, 0}, done), Response::RespOk);
    }
    EXPECT_NE(players[1]->getZones().value(ZoneNames::HAND)->getCard(beforeOrder[2]), nullptr);
    EXPECT_EQ(library(players[1]).last(), beforeOrder[0]);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[1]), beforeOrder);
}

TEST_F(DigUntilTest, TargetedControllerShuffleAndRefusals)
{
    startGame();
    // 2) Shuffle$ True on TargetedController cannot be undone.
    Server_Card *shufTarget = putTable(players[1], "Test Bear");
    Server_Card *shufSpell = cast(players[0], "Test Dig Ctrl Shuffle");
    pointArrow(players[0], shufSpell, players[1], shufTarget);
    forestAt(players[1], 2);
    const QList<int> beforeShuf = library(players[1]);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], shufSpell, ges), Response::RespOk);
    }
    EXPECT_NE(players[1]->getZones().value(ZoneNames::TABLE)->getCard(beforeShuf[2]), nullptr);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError); // Shuffle$ True can't be undone

    // 3) 0 targets / multi-target / player-target / vanished target refuse cleanly without moving library cards.
    Server_Card *bear1 = putTable(players[1], "Test Bear");
    Server_Card *bear2 = putTable(players[1], "Test Bear");
    const QList<int> beforeRefusals = library(players[1]);

    Server_Card *zeroSpell = cast(players[0], "Test Dig Ctrl Order");
    {
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], zeroSpell, ges), Response::RespOk);
        EXPECT_EQ(library(players[1]), beforeRefusals);
    }
    Server_Card *multiSpell = cast(players[0], "Test Dig Ctrl Order");
    pointArrow(players[0], multiSpell, players[1], bear1);
    pointArrow(players[0], multiSpell, players[1], bear2);
    {
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], multiSpell, ges), Response::RespOk);
        EXPECT_EQ(library(players[1]), beforeRefusals);
    }
    Server_Card *playerSpell = cast(players[0], "Test Dig Ctrl Player Tgt");
    pointArrow(players[0], playerSpell, players[1], nullptr);
    {
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], playerSpell, ges), Response::RespOk);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(library(players[1]), beforeRefusals);
    }
    // Vanished single target fizzles before digging.
    Server_Card *vanishSpell = cast(players[0], "Test Dig Ctrl Order");
    pointArrow(players[0], vanishSpell, players[1], bear2);
    {
        CardToMove move;
        move.set_card_id(bear2->getId());
        GameEventStorage g;
        ASSERT_EQ(players[1]->moveCard(g, players[1]->getZones().value(ZoneNames::TABLE), {&move},
                                       players[1]->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    const int vanishId = vanishSpell->getId();
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], vanishSpell, ges), Response::RespOk);
        EXPECT_EQ(players[0]->getZones().value(ZoneNames::STACK)->getCard(vanishId), nullptr);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(library(players[1]), beforeRefusals);
    }
}

TEST_F(DigUntilTest, TargetedPlayerDigsTheirOwnLibraryAndUndoRestoresIt)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Tgt");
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
    forestAt(players[1], 2);
    const QList<int> before = library(players[1]);
    const QList<int> casterBefore = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(players[1]->getZones().value(ZoneNames::HAND)->getCard(before[2]), nullptr);
    EXPECT_NE(players[1]->getZones().value(ZoneNames::GRAVE)->getCard(before[0]), nullptr);
    EXPECT_EQ(library(players[1]), before.mid(3));
    EXPECT_EQ(library(players[0]), casterBefore);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[1]), before);
}

TEST_F(DigUntilTest, AShuffleDigKeepsEveryCardAsksNoOrderAndCannotBeUndone)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Shuffle");
    forestAt(players[0], 3);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u); // the library is shuffled anyway, so no bottom order is asked
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[3]), nullptr);
    QList<int> after = library(players[0]);
    QList<int> expected = before;
    expected.removeAll(before[3]);
    ASSERT_EQ(after.size(), expected.size());
    std::sort(after.begin(), after.end());
    std::sort(expected.begin(), expected.end());
    EXPECT_EQ(after, expected);
    EXPECT_NE(undoResolve(players[0]), Response::RespOk); // the old order is not kept
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[3]) != nullptr, true);
}

TEST_F(DigUntilTest, FoundCardToHandAndTheRestOrderedOnTheBottom)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Hand");
    forestAt(players[0], 3);
    const QList<int> before = library(players[0]);
    std::vector<std::string> names; // the top four by position (the library is hidden, so ids are not positions)
    for (int i = 0; i < 4; ++i) {
        names.push_back(players[0]->getZones().value(ZoneNames::DECK)->getCards().at(i)->getName().toStdString());
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest order = requestOf(ges);
    EXPECT_EQ(order.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    ASSERT_EQ(order.prompt().options_size(), 3); // the three bears above the forest
    EXPECT_EQ(library(players[0]), before);      // nothing moves until answered
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], order.prompt().prompt_id(), {2, 0, 1}, done), Response::RespOk);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[3]), nullptr);
    QList<int> expected = before.mid(4);
    expected << before[2] << before[0] << before[1];
    EXPECT_EQ(library(players[0]), expected);
    const auto notices = noticesOf(done, Event_GameLogNotice::DIG_UNTIL);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 4);
    EXPECT_EQ(notices[0].card_id(), before[3]);
    EXPECT_NE(notices[0].reason().find("Test Forest"), std::string::npos); // the reveal is public
    ASSERT_EQ(notices[0].revealed_cards_size(), 4);                        // cockatrice-commander#636
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(notices[0].revealed_cards(i).id(), before[i]);
        EXPECT_EQ(notices[0].revealed_cards(i).name(), names[i]);
    }
    // One undo unit puts everything back where it was.
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[3]), nullptr);
}

TEST_F(DigUntilTest, FoundCardOntoTheBattlefieldAndTheRestToTheGraveyard)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Field");
    forestAt(players[0], 2);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u); // the graveyard asks no order
    EXPECT_NE(players[0]->getZones().value(ZoneNames::TABLE)->getCard(before[2]), nullptr);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    EXPECT_NE(grave->getCard(before[0]), nullptr);
    EXPECT_NE(grave->getCard(before[1]), nullptr);
    EXPECT_EQ(library(players[0]), before.mid(3));
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCard(before[2]), nullptr);
}

TEST_F(DigUntilTest, AmountTwoDigsUntilTheSecondMatchAndUndoRestoresIt)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Two");
    forestAt(players[0], 3);
    {
        // A second land lower down, at position 6.
        Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 4; i < cards.size(); ++i) {
            if (cards[i]->getName() == "Test Forest") {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                ASSERT_EQ(players[0]->moveCard(ges, deck, {&move}, deck, 6, 0), Response::RespOk);
                break;
            }
        }
    }
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    EXPECT_NE(hand->getCard(before[3]), nullptr);
    EXPECT_NE(hand->getCard(before[6]), nullptr);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    for (int i : {0, 1, 2, 4, 5}) {
        EXPECT_NE(grave->getCard(before[i]), nullptr);
    }
    EXPECT_EQ(library(players[0]), before.mid(7)); // the dig stops at the second match
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(hand->getCard(before[3]), nullptr);
}

TEST_F(DigUntilTest, RandomOrderAsksNothingAndKeepsEveryCard)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Random");
    forestAt(players[0], 4);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    const QList<int> after = library(players[0]);
    ASSERT_EQ(after.size(), before.size() - 1);
    EXPECT_EQ(after.mid(0, after.size() - 4), before.mid(5));
    QList<int> bottom = after.mid(after.size() - 4);
    QList<int> bears = before.mid(0, 4);
    std::sort(bottom.begin(), bottom.end());
    std::sort(bears.begin(), bears.end());
    EXPECT_EQ(bottom, bears);
}

TEST_F(DigUntilTest, ARevealLongerThanTheCapStaysManual)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig None"); // no artifact: the whole library would be revealed
    const QList<int> before = library(players[0]);
    ASSERT_GT(before.size(), 60);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(DigUntilTest, RememberedFoundCardIsHandedToTheNextLink)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Remember");
    forestAt(players[0], 1);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Exiled by the DigUntil, then returned to the hand by the ChangeZone of the remembered card.
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[1]), nullptr);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::GRAVE)->getCard(before[0]), nullptr);
}

TEST_F(DigUntilTest, EachPlayerDigsTheirOwnLibraryAndOneUndoRestoresAll)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Each");
    QList<int> before[3];
    for (int i = 0; i < 3; ++i) {
        forestAt(players[i], i + 1);
        before[i] = library(players[i]);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::DIG_UNTIL).size(), 3);
    for (int i = 0; i < 3; ++i) {
        EXPECT_NE(players[i]->getZones().value(ZoneNames::EXILE)->getCard(before[i][i + 1]), nullptr);
        EXPECT_EQ(library(players[i]), before[i].mid(i + 2));
    }
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(library(players[i]), before[i]);
    }
}

TEST_F(DigUntilTest, EachOpponentOrdersTheirOwnBottomAndTheCasterIsLeftAlone)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Opp");
    QList<int> before[3];
    for (int i = 0; i < 3; ++i) {
        forestAt(players[i], 2);
        before[i] = library(players[i]);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(answer(players[1], pendingId(), {0, 1}, second), Response::RespOk);
    EXPECT_EQ(library(players[1]), before[1]); // nothing moves until every opponent answered
    GameEventStorage done;
    ASSERT_EQ(answer(players[2], pendingId(), {1, 0}, done), Response::RespOk);
    EXPECT_EQ(library(players[0]), before[0]);
    for (int i = 1; i < 3; ++i) {
        EXPECT_NE(players[i]->getZones().value(ZoneNames::HAND)->getCard(before[i][2]), nullptr);
        EXPECT_EQ(library(players[i]).size(), before[i].size() - 1);
    }
    EXPECT_EQ(library(players[2]).last(), before[2][0]);
}

TEST_F(DigUntilTest, FoundCardEntersTapped)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Tapped");
    forestAt(players[0], 2);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_Card *land = players[0]->getZones().value(ZoneNames::TABLE)->getCard(before[2]);
    ASSERT_NE(land, nullptr);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigUntilTest, TheTopMovingOnSkipsTheRevealInsteadOfActingOnOtherCards)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Hand");
    forestAt(players[0], 3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest order = requestOf(ges);
    // The top card is drawn by hand while the question is open: the answer no longer fits.
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(0);
    GameEventStorage manual;
    ASSERT_EQ(players[0]->moveCard(manual, deck, {&move}, players[0]->getZones().value(ZoneNames::HAND), 0, 0),
              Response::RespOk);
    const QList<int> now = library(players[0]);
    GameEventStorage done;
    EXPECT_NE(answer(players[0], order.prompt().prompt_id(), {0, 1, 2}, done), Response::RespOk);
    EXPECT_EQ(library(players[0]), now);
}

TEST_F(DigUntilTest, DigWithChangeValidOffersOnlyMatchingCardsAndNamesThePickedOne)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Land");
    forestAt(players[0], 2);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The one forest among the four is taken without a pick; the other three are ordered on the bottom.
    const Event_PromptRequest order = requestOf(ges);
    EXPECT_EQ(order.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    ASSERT_EQ(order.prompt().options_size(), 3);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], order.prompt().prompt_id(), {0, 1, 2}, done), Response::RespOk);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[2]), nullptr);
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_LOOKED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_NE(notices[0].reason().find("Test Forest"), std::string::npos);
}

// LIB-UNKNOWN: a card the server can't read no longer refuses the dig; its player says whether it is the one.
TEST_F(DigUntilTest, AnUncheckedCardIsAskedAboutAndCanBePassedOver)
{
    unscriptedCards = 1;
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Hand");
    cardAt(players[0], 1, QStringLiteral("Test Unscripted Oddity"));
    forestAt(players[0], 3);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(ask.prompt().min(), 0u);
    ASSERT_EQ(ask.prompt().options_size(), 1);
    EXPECT_NE(ask.prompt().options(0).label().find("(not checked)"), std::string::npos);
    EXPECT_EQ(ask.prompt().text().find("Oddity"), std::string::npos);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // the others don't see the card
    GameEventStorage next;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {}, next), Response::RespOk);
    const Event_PromptRequest order = requestOf(next);
    EXPECT_EQ(order.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    ASSERT_EQ(order.prompt().options_size(), 3); // two bears and the unchecked card, all passed over
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], order.prompt().prompt_id(), {0, 1, 2}, done), Response::RespOk);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[3]), nullptr);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
}

TEST_F(DigUntilTest, AnUncheckedCardChosenByItsPlayerIsTheFoundCard)
{
    unscriptedCards = 1;
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Hand");
    cardAt(players[0], 1, QStringLiteral("Test Unscripted Oddity"));
    forestAt(players[0], 3);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[1]), nullptr);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCard(before[3]), nullptr);
    EXPECT_EQ(library(players[0]).last(), before[0]); // the one bear above it goes to the bottom
}

TEST_F(DigUntilTest, DigOffersAnUncheckedLookedCardMarkedAndNeverTakesItAlone)
{
    unscriptedCards = 1;
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Land");
    cardAt(players[0], 0, QStringLiteral("Test Unscripted Oddity"));
    forestAt(players[0], 2);
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    EXPECT_EQ(pick.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(pick.prompt().options_size(), 2); // the forest and the unchecked card
    EXPECT_EQ(pick.prompt().min(), 1u);
    EXPECT_EQ(pick.prompt().max(), 1u);
    int marked = 0;
    for (const auto &o : pick.prompt().options()) {
        marked += o.label().find("(not checked)") != std::string::npos ? 1 : 0;
    }
    EXPECT_EQ(marked, 1);
    EXPECT_NE(pick.prompt().text().find("not checked"), std::string::npos);
    EXPECT_EQ(library(players[0]), before);
}

// #1223 / #1224: a planeswalker found by a dig still enters; the server tells the players what is left by hand.
TEST_F(DigUntilTest, ADugPlaneswalkerEntersTheBattlefieldInsteadOfRefusingTheReveal)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dig Jace");
    cardAt(players[0], 2, QStringLiteral("Test Walker"));
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::TABLE)->getCard(before[2]), nullptr)
        << "the found Test Walker should have entered";
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    EXPECT_NE(grave->getCard(before[0]), nullptr); // the rest goes where the script says
    EXPECT_NE(grave->getCard(before[1]), nullptr);
    const auto notices = noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_name(), "Test Walker");
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCard(before[2]), nullptr);
}

} // namespace
