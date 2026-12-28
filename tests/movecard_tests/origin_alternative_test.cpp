/** @file origin_alternative_test.cpp
 *  @brief ORIGIN-ALT: `ChangeZone | OriginAlternative$`, a search of the library and/or other zones. Scripts are
 *         made-up cards.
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
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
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
    {"finale", "Name:Test Finale\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | ChangeType$ Creature.YouCtrl | "
               "Hidden$ True | Origin$ Library | OriginAlternative$ Graveyard | Destination$ Battlefield | "
               "ShuffleNonMandatory$ True\n"},
    {"arcavios", "Name:Test Arcavios\nManaCost:1 U\nTypes:Sorcery\nA:SP$ ChangeZone | Hidden$ True | Origin$ "
                 "Library | Destination$ Hand | ShuffleNonMandatory$ True | OriginAlternative$ Graveyard,Sideboard | "
                 "ChangeType$ Instant.YouOwn | Optional$ True\n"},
    {"ambush",
     "Name:Test Ambush\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Player | Origin$ Library | "
     "OriginAlternative$ Graveyard | Destination$ Hand | ChangeType$ Creature | Optional$ True | "
     "ChangeNum$ 1 | Hidden$ True | Chooser$ Targeted\n"},
    {"duo",
     "Name:Test Duo\nManaCost:2 U B\nTypes:Sorcery\nA:SP$ Charm | MinCharmNum$ 1 | CharmNum$ 2 | Choices$ "
     "DBBounce,DBSearch\nSVar:DBBounce:DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ "
     "Hand\nSVar:DBSearch:DB$ ChangeZone | ValidTgts$ Player | Origin$ Library | OriginAlternative$ Graveyard | "
     "Destination$ Hand | ChangeType$ Creature | Optional$ True | ChangeNum$ 1 | Hidden$ True | Chooser$ "
     "Targeted\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck(int, bool)
{
    DeckList deck;
    deck.addCard("Test Finale", "main");
    deck.addCard("Test Arcavios", "main");
    deck.addCard("Test Ambush", "main");
    deck.addCard("Test Duo", "main");
    deck.addCard("Test Zap", "side");
    for (int i = 0; i < 10; ++i) {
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

class OriginAlternativeTest : public ::testing::Test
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
    bool splitCard = false;  ///< a split card and a tutor for instants in every deck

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
            cmd.set_deck(makeDeck(unscriptedCards, splitCard));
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

    static Server_Card *putOnTable(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
                return table->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void pointAtPlayer(Server_Player *from, Server_Card *spell, Server_Player *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(to->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(from->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static void pointAt(Server_Player *from, Server_Card *spell, Server_Player *to, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(to->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(from->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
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

bool hasShuffle(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_Shuffle::ext)) {
            return true;
        }
    }
    return false;
}

TEST_F(OriginAlternativeTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Library | OriginAlternative$ Graveyard,Hand | Destination$ Battlefield")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | OriginAlternative$ "
                                                    "Graveyard,Sideboard | Destination$ Hand | Optional$ True")),
              QStringList{});
    for (const char *manual : {"SP$ ChangeZone | Origin$ Library | OriginAlternative$ Exile | Destination$ Hand",
                               "SP$ ChangeZone | Origin$ Library | OriginAlternative$ Graveyard | Destination$ Exile",
                               "SP$ ChangeZone | Origin$ Library | OriginAlternative$ Graveyard | Destination$ Hand | "
                               "DefinedPlayer$ Player"}) {
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(manual))
                        .contains(QStringLiteral("param:ChangeZone.OriginAlternative")))
            << manual;
    }
}

/// Moves the first library card called @p name to the zone @p to of the same player.
static Server_Card *bury(Server_Player *player, const QString &name, const char *to)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    Server_CardZone *zone = player->getZones().value(to);
    for (int i = 0; i < deck->getCards().size(); ++i) {
        if (deck->getCards()[i]->getName() == name) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone, 0, 0), Response::RespOk);
            return zone->getCards().last();
        }
    }
    return nullptr;
}

static int optionIn(const Event_PromptRequest &request, const char *zone)
{
    for (int i = 0; i < request.prompt().options_size(); ++i) {
        if (request.prompt().options(i).zone_name() == zone) {
            return i;
        }
    }
    return -1;
}

TEST_F(OriginAlternativeTest, TakesFromGraveyardAndShuffles)
{
    startGame();
    Server_Card *dead = bury(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(dead, nullptr);
    Server_Card *spell = cast(players[0], "Test Finale");
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk);
    const Event_PromptRequest request = requestOf(ask);
    const int option = optionIn(request, ZoneNames::GRAVE);
    ASSERT_GE(option, 0);
    EXPECT_GE(optionIn(request, ZoneNames::DECK), 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {unsigned(option)}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size() <= 1); // only the spell
    EXPECT_TRUE(hasShuffle(done));
}

TEST_F(OriginAlternativeTest, TakesFromSideboardAndReveals)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Arcavios");
    Server_CardZone *side = players[0]->getZones().value(ZoneNames::SIDEBOARD);
    ASSERT_EQ(side->getCards().size(), 1);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk);
    GameEventStorage pick; // Optional$: the "do you want to search?" question comes first
    ASSERT_EQ(answer(players[0], pendingId(), {0u}, pick), Response::RespOk);
    const int option = optionIn(requestOf(pick), ZoneNames::SIDEBOARD);
    ASSERT_GE(option, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {unsigned(option)}, done), Response::RespOk);
    EXPECT_TRUE(side->getCards().isEmpty());
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().last()->getName(), QString("Test Zap"));
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_NE(notices[0].reason().find("Test Zap"), std::string::npos);
}

// t8-800 (Auditore Ambush): the targeted player is the one asked, and takes a card from their own graveyard.
TEST_F(OriginAlternativeTest, TargetedPlayerSearchesOwnLibraryAndGraveyard)
{
    startGame();
    Server_Card *dead = bury(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(dead, nullptr);
    Server_Card *spell = cast(players[0], "Test Ambush");
    pointAtPlayer(players[0], spell, players[1]);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk);
    ASSERT_NE(pendingId(), 0u) << "the server resolves the card instead of refusing it";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the target decides Optional$";
    GameEventStorage pick;
    ASSERT_EQ(answer(players[1], pendingId(), {0u}, pick), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the target searches";
    const int option = optionIn(requestOf(pick), ZoneNames::GRAVE);
    ASSERT_GE(option, 0) << "their graveyard is searched too";
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], pendingId(), {unsigned(option)}, done), Response::RespOk);
    EXPECT_TRUE(players[1]->getZones().value(ZoneNames::HAND)->getCards().contains(dead));
}

// t8-800 review: a two-mode Charm (Auditore Ambush) has an arrow at a creature and one at the player; the player
// arrow alone names who decides and searches.
TEST_F(OriginAlternativeTest, TwoModeCharmWithCreatureAndPlayerArrows)
{
    startGame();
    Server_Card *dead = bury(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(dead, nullptr);
    Server_Card *bear = bury(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = cast(players[0], "Test Duo");
    spell->setCastModes({QStringLiteral("DBBounce"), QStringLiteral("DBSearch")});
    pointAt(players[0], spell, players[0], bear);
    pointAtPlayer(players[0], spell, players[1]);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk);
    ASSERT_NE(pendingId(), 0u) << "the server resolves the card instead of refusing it";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the target decides Optional$";
}

// t8-800 review: the searching player declines Optional$ in the two-mode Charm: the search link is a no-op, its
// player arrow is spent with it, and the creature mode still resolves instead of the spell being refused.
TEST_F(OriginAlternativeTest, TwoModeCharmDeclinedSearchStillResolvesTheOtherMode)
{
    startGame();
    Server_Card *bear = bury(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = cast(players[0], "Test Duo");
    spell->setCastModes({QStringLiteral("DBBounce"), QStringLiteral("DBSearch")});
    pointAt(players[0], spell, players[0], bear);
    pointAtPlayer(players[0], spell, players[1]);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], pendingId(), {1u}, done), Response::RespOk); // No
    EXPECT_EQ(pendingId(), 0u) << "the declined search does not refuse the spell";
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::HAND)->getCards().contains(bear))
        << "the creature mode still bounces";
}

} // namespace
