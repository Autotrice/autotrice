/** @file library_search_test.cpp
 *  @brief Tests for the private library search (SEARCH-S3): the support check, the private pick, who sees the
 *         cards, failing to find, the shuffle and the refused undo. Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The global `RNG_Abstract *rng` is defined by movecard_rng.cpp, which this grouped test links.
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
    {"ramp", "Name:Test Ramp\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
             "Battlefield | ChangeType$ Land.Basic | Tapped$ True | ChangeNum$ 1\n"},
    {"tutor", "Name:Test Tutor\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
              "ChangeType$ Creature | Reveal$ True\n"},
    {"quiet", "Name:Test Quiet Tutor\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
              "Hand | ChangeType$ Creature | Reveal$ False\n"},
    {"trinket",
     "Name:Test Trinket Tutor\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
     "Hand | ChangeType$ Creature | ChangeNum$ 1 | SpellDescription$ Search your library for a creature card, "
     "reveal it, put it into your hand, then shuffle.\n"},
    {"anytutor", "Name:Test Any Tutor\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
                 "Hand | ChangeType$ Card | ChangeNum$ 1\n"},
    // #1916: "search your library for a card" can't fail to find (701.19b); Forge marks it Mandatory.
    {"musttutor", "Name:Test Must Tutor\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                  "Destination$ Hand | ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True\n"},
    // A search naming a quality may still fail to find, Mandatory or not.
    {"mustland", "Name:Test Must Land\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                 "Destination$ Hand | ChangeType$ Land.Basic | ChangeNum$ 1 | Mandatory$ True\n"},
    // #2287: an explicit `Mandatory$ False` asks for no more than the handler does by default.
    {"maytutor", "Name:Test May Tutor\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
                 "Hand | ChangeType$ Creature | ChangeNum$ 1 | Mandatory$ False\n"},
    {"none", "Name:Test Nothing\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
             "ChangeType$ Planeswalker\n"},
    {"two", "Name:Test Two\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
            "ChangeType$ Creature | ChangeNum$ 2\n"},
    {"milltutor", "Name:Test Mill Tutor\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Hidden$ True | Origin$ "
                  "Library | Destination$ Graveyard | ChangeType$ Creature\n"},
    {"path",
     "Name:Test Path\nManaCost:W\nTypes:Instant\n"
     "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | SubAbility$ DBSearch\n"
     "SVar:DBSearch:DB$ ChangeZone | Optional$ True | Origin$ Library | Destination$ Battlefield | Tapped$ True | "
     "ChangeType$ Land.Basic | ChangeTypeDesc$ basic land | DefinedPlayer$ TargetedController | ShuffleNonMandatory$ "
     "True\n"},
    {"cultivate",
     "Name:Test Cultivate\n"
     "ManaCost:2 G\n"
     "Types:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Land.Basic | ChangeNum$ 2 | "
     "RememberChanged$ True | Reveal$ True | Shuffle$ False | SubAbility$ DBChangeZone1\n"
     "SVar:DBChangeZone1:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.IsRemembered | "
     "ChangeNum$ 1 | Mandatory$ True | NoLooking$ True | Tapped$ True | Shuffle$ False | SubAbility$ DBChangeZone2\n"
     "SVar:DBChangeZone2:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.IsRemembered | "
     "Mandatory$ True | NoLooking$ True | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"explore",
     "Name:Test Explore\nManaCost:W\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Forest | ChangeNum$ 1 | "
     "RememberChanged$ True | Reveal$ True | Shuffle$ False | SubAbility$ DBField\n"
     "SVar:DBField:DB$ ChangeZone | ConditionCheckSVar$ Y | ConditionSVarCompare$ GTX | Defined$ Remembered | "
     "Optional$ True | Origin$ Library | Destination$ Battlefield | Tapped$ True | ForgetChanged$ True | "
     "SubAbility$ DBHand\n"
     "SVar:DBHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | Shuffle$ True | "
     "SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Count$Valid Land.YouCtrl\nSVar:Y:PlayerCountOpponents$HighestValid Land.YouCtrl\n"},
    {"passage", "Name:Test Passage\n"
                "ManaCost:1\n"
                "Types:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | Tapped$ True | ChangeType$ Land.Basic "
                "| RememberChanged$ True | SubAbility$ DBUntap\n"
                "SVar:DBUntap:DB$ Untap | Defined$ Remembered | ConditionPresent$ Land.YouCtrl | ConditionCompare$ GE4 "
                "| SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"worldly", "Name:Test Worldly\n"
                "ManaCost:G\n"
                "Types:Instant\n"
                "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | LibraryPosition$ 0 | ChangeType$ Creature "
                "| ChangeNum$ 1\n"},
    {"instanttutor", "Name:Test Instant Tutor\nManaCost:1 U\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                     "Destination$ Hand | ChangeType$ Instant\n"},
    {"split", "Name:Test Left\nManaCost:1 R\nTypes:Instant\nAlternateMode:Split\nALTERNATE\nName:Test "
              "Right\nManaCost:2 G\nTypes:Instant\n"},
    {"eachsearch",
     "Name:Test Each Search\nManaCost:2 G\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | ChangeTypeDesc$ basic land | "
     "DefinedPlayer$ Player | ChangeNum$ 1 | Optional$ True | ShuffleNonMandatory$ True\n"},
    {"eachhand", "Name:Test Each Hand\nManaCost:3 U\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | DefinedPlayer$ "
                 "Player.Opponent | "
                 "ChangeNum$ 1 | Hidden$ True | Mandatory$ True\n"},
    {"diffnames", "Name:Test Different Names\nManaCost:2\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                  "Destination$ Hand | ChangeType$ Artifact | ChangeNum$ 2 | DifferentNames$ True\n"},
    {"noshuffle",
     "Name:Test No Shuffle\nManaCost:2\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
     "Hand | ChangeType$ Creature | NoShuffle$ True | SubAbility$ DBShuffle\nSVar:DBShuffle:DB$ Shuffle\n"},
    {"forest", "Name:Test Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
    {"capped", "Name:Test Capped Tutor\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
               "Hand | ChangeType$ Artifact.cmcLEX\nSVar:X:Count$Valid Land.YouCtrl\n"},
    {"gem", "Name:Test Gem\nManaCost:2\nTypes:Artifact\n"},
    {"idol", "Name:Test Idol\nManaCost:5\nTypes:Artifact\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Jace\nLoyalty:4\n"},
    {"walkersearch", "Name:Test Walker Tutor\nManaCost:2 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                     "Destination$ Battlefield | ChangeType$ Planeswalker | ChangeNum$ 1\n"},
    {"optgrave",
     "Name:Test Optional Grave\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ "
     "Graveyard | Destination$ Exile | ChangeType$ Card.TargetedPlayerCtrl | ChangeNum$ 1 | Hidden$ True | "
     "Chooser$ Targeted | Optional$ Targeted\n"},
    {"opttable", "Name:Test Optional Table\nManaCost:U\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Battlefield | "
                 "Destination$ Hand | ChangeType$ Creature.YouCtrl | ChangeNum$ 1 | Hidden$ True | Optional$ You\n"},
    {"maylook", "Name:Test May Look\nManaCost:U\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | "
                "ChangeType$ Card | ChangeNum$ 1 | ExileFaceDown$ True | WithMayLook$ True\n"},
    {"nolook", "Name:Test No Look\nManaCost:U\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | "
               "ChangeType$ Card | ChangeNum$ 1 | ExileFaceDown$ True\n"},
    {"optmove", "Name:Test Optional Move\nManaCost:W\nTypes:Instant\nA:SP$ ChangeZone | Origin$ Graveyard | "
                "Destination$ Hand | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | Optional$ You\n"},
    {"alttrue", "Name:Test Alt True\nManaCost:G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
                "Hand | DestinationAlternative$ Battlefield | DestAltSVar$ MANDATORY X | ChangeType$ Land.Basic\n"
                "SVar:X:1\n"},
    {"altfalse", "Name:Test Alt False\nManaCost:G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
                 "Hand | DestinationAlternative$ Battlefield | DestAltSVar$ MANDATORY X | ChangeType$ Land.Basic\n"
                 "SVar:X:0\n"},
    {"altmay", "Name:Test Alt May\nManaCost:G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
               "Hand | DestinationAlternative$ Battlefield | DestAltSVar$ X | ChangeType$ Land.Basic\n"
               "SVar:X:1\n"},
    {"altdefined", "Name:Test Alt Defined\nManaCost:G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                   "Destination$ Hand | DestinationAlternative$ Battlefield | DestAltSVar$ MANDATORY X | Defined$ "
                   "TopOfLibrary\nSVar:X:1\n"},
};

std::string makeDeck(int unscripted = 0,
                     bool split = false,
                     bool includeWalker = false,
                     bool altCards = false,
                     bool altTitles = false)
{
    DeckList deck;
    if (altTitles) {
        deck.addCard("Test Jewel", "main"); // Test Gem under another title
        deck.addCard("Test Jewel", "main");
    }
    if (altCards) {
        for (const char *name : {"Test Alt True", "Test Alt False", "Test Alt May", "Test Alt Defined"}) {
            deck.addCard(name, "main");
        }
    }
    if (split) {
        deck.addCard("Test Instant Tutor", "main");
        deck.addCard("Test Left // Test Right", "main");
    }
    if (includeWalker) {
        deck.addCard("Test Walker Tutor", "main");
        deck.addCard("Test Walker", "main");
    }
    for (int i = 0; i < unscripted; ++i) {
        deck.addCard("Test Unscripted Oddity", "main"); // LIB-UNKNOWN: no script under this name
    }
    for (const char *name :
         {"Test Ramp",          "Test Tutor",          "Test Quiet Tutor",    "Test Trinket Tutor",   "Test Any Tutor",
          "Test Must Tutor",    "Test Must Land",      "Test May Tutor",      "Test Nothing",         "Test Two",
          "Test Mill Tutor",    "Test Path",           "Test Path",           "Test Each Search",     "Test Each Hand",
          "Test Cultivate",     "Test Passage",        "Test Worldly",        "Test Capped Tutor",    "Test Gem",
          "Test Gem",           "Test Idol",           "Test Idol",           "Test Different Names", "Test No Shuffle",
          "Test Explore",       "Test Optional Grave", "Test Optional Table", "Test May Look",        "Test No Look",
          "Test Optional Move", "Test Optional Move"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 30; ++i) {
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

class LibrarySearchTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    int unscriptedCards = 0;    ///< copies of a card with no script in every deck
    bool splitCard = false;     ///< a split card and a tutor for instants in every deck
    bool includeWalker = false; ///< a planeswalker and a planeswalker-to-battlefield tutor in every deck
    bool altCards = false;      ///< the DestAltSVar cards in every deck
    bool altTitles = false;     ///< Test Gem printed as "Test Jewel" in every deck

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
            cmd.set_deck(makeDeck(unscriptedCards, splitCard, includeWalker, altCards, altTitles));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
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

    static void pointAt(Server_Player *from, Server_Card *spell, Server_Player *to, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(to->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(from->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    /// An arrow from @p spell to @p to themself (no target zone: a player target).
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

/// The card reveals sent to every player.
QList<Event_RevealCards> publicReveals(const GameEventStorage &ges)
{
    QList<Event_RevealCards> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_RevealCards::ext)) {
            EXPECT_TRUE(item->getRecipients().testFlag(GameEventStorageItem::SendToOthers));
            result.append(event.GetExtension(Event_RevealCards::ext));
        }
    }
    return result;
}

TEST_F(LibrarySearchTest, StrippedPromptHidesMatchingCardCount)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Tutor");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);

    const Event_PromptRequest full = requestOf(ges);
    const Event_PromptRequest stripped = requestOf(ges, true);
    ASSERT_GT(full.prompt().options_size(), 0);
    EXPECT_EQ(full.prompt().total(), full.prompt().options_size());
    EXPECT_EQ(full.prompt().max(), 1);

    // The other players get the question, but not how many matching cards are hidden in the library (#3131).
    EXPECT_EQ(stripped.prompt().options_size(), 0);
    EXPECT_FALSE(stripped.prompt().has_total());
    EXPECT_FALSE(stripped.prompt().has_max());
}

TEST_F(LibrarySearchTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                                                    "ChangeType$ Land.Basic | Tapped$ True | ChangeNum$ 1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "AB$ ChangeZone | Cost$ T | Origin$ Library | Destination$ Battlefield | ChangeType$ Plains,Island")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | Reveal$ True")),
              QStringList{});
    // A search is always declinable, so `Mandatory$ False` is the handler's default pick (#2287).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Hidden$ True | Origin$ Library | Destination$ "
                                                    "Hand | ChangeType$ Creature | ChangeNum$ 2 | Mandatory$ False")),
              QStringList{});
    // Other ChangeZone moves still refuse it, and Mandatory$ can't sit beside Optional$.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                                      "ChangeType$ Creature | Mandatory$ False"))
                    .contains(QStringLiteral("param:ChangeZone.Mandatory")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
                                                      "ChangeType$ Creature | Optional$ True | Mandatory$ False"))
                    .contains(QStringLiteral("param:ChangeZone.Mandatory")));
    // A move of remembered library cards still refuses it: its handler moves every remembered card.
    EXPECT_TRUE(
        checkAbilityLink(
            ScriptAbility::parse(
                "SP$ ChangeZone | Origin$ Library | Destination$ Hand | Defined$ Remembered | ConditionPresent$ "
                "Card | Mandatory$ False"))
            .contains(QStringLiteral("param:ChangeZone.Mandatory")));
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Hidden$ True | Origin$ Library | Destination$ Graveyard | ChangeType$ Creature")),
              QStringList{});
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeNum$ 0"))
            .contains(QStringLiteral("zone:ChangeZone.ChangeNum")));
    // CHANGEZONE-V5: each named player searches their own library; forms that need a trigger record stay manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Library | Destination$ Hand | DefinedPlayer$ Player.Opponent")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Library | Destination$ Hand | DefinedPlayer$ Player.Other")),
              QStringList{});
    // CHANGEZONE-V6: a Triggered* form passes the link check; checkChain keeps it to chains that have a trigger.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse(
                             "SP$ ChangeZone | Origin$ Library | Destination$ Hand | DefinedPlayer$ TriggeredPlayer"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse(
                "SP$ ChangeZone | Origin$ Library | Destination$ Hand | DefinedPlayer$ Player | RememberChanged$ True"))
            .isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Hidden$ True | Origin$ Hand | Destination$ "
                                                    "Battlefield | ChangeType$ Creature | DefinedPlayer$ Player")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ "
                                                    "Battlefield | ChangeType$ Creature | DefinedPlayer$ Player")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Hidden$ True | Origin$ Battlefield | Destination$ Hand "
                                              "| ChangeType$ Creature | DefinedPlayer$ Player")),
        QStringList{});
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeNum$ X"))
            .contains(QStringLiteral("expr:ChangeZone.ChangeNum")));
    // #2731: a found card may stay in the library; it can't enter tapped there.
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Land")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Library | "
                                                      "ChangeType$ Land | Tapped$ True"))
                    .contains(QStringLiteral("zone:ChangeZone.Destination.Library")));
    // T6-LIBPOS-SHUFFLE (#2159): the search handler reads `Shuffle$ False`, so it no longer needs a later shuffle link.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | Shuffle$ False"))
            .isEmpty());
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | Defined$ Targeted"))
                     .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | Tapped$ True"))
            .isEmpty());
}

TEST_F(LibrarySearchTest, RampPicksPrivatelyShufflesAndUndoRestores)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Ramp");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().min(), 0u); // failing to find is allowed
    EXPECT_EQ(full.prompt().max(), 1u);
    ASSERT_EQ(full.prompt().options_size(), 10); // only the basic lands, not the bears
    // The searcher sees the cards; everyone else only that a search is going on.
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0);
    EXPECT_EQ(library(players[0]), before); // nothing moves until answered
    const int pickedId = full.prompt().options(0).card().id();

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0}, done), Response::RespOk);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_EQ(table->getCards().first()->getId(), pickedId);
    EXPECT_TRUE(table->getCards().first()->getTapped());
    EXPECT_EQ(library(players[0]).size(), before.size() - 1);
    EXPECT_TRUE(hasShuffle(done));
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 1);
    EXPECT_EQ(notices[0].card_id(), pickedId); // on the battlefield, so public
    EXPECT_NE(notices[0].reason().find("Test Forest"), std::string::npos);

    // #1830: undo restores the library order the shuffle replaced and puts the picked card back.
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(table->getCards().isEmpty());
    EXPECT_EQ(library(players[0]).size(), before.size());
    EXPECT_TRUE(library(players[0]).contains(pickedId));
}

TEST_F(LibrarySearchTest, FailingToFindStillShuffles)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Ramp");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {}, done), Response::RespOk);
    EXPECT_EQ(library(players[0]).size(), before.size());
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_TRUE(hasShuffle(done));
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 0);
    EXPECT_EQ(notices[0].card_id(), -1);
}

TEST_F(LibrarySearchTest, NothingMatchingAsksNothingAndShuffles)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Nothing");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(hasShuffle(ges));
    const auto notices = noticesOf(ges, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 0);
}

TEST_F(LibrarySearchTest, RevealedTutorNamesTheCardAndQuietOneDoesNot)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Tutor");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 30);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {3}, done), Response::RespOk);
    const int handSize = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    EXPECT_GE(handSize, 1);
    auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 1);
    EXPECT_EQ(notices[0].zone_name(), std::string(ZoneNames::HAND));
    EXPECT_NE(notices[0].card_id(), -1);
    EXPECT_NE(notices[0].reason().find("Test Bear"), std::string::npos);

    Server_Card *quiet = cast(players[1], "Test Quiet Tutor");
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[1], quiet, ges2), Response::RespOk);
    GameEventStorage done2;
    ASSERT_EQ(answer(players[1], requestOf(ges2).prompt().prompt_id(), {0}, done2), Response::RespOk);
    notices = noticesOf(done2, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 1);
    EXPECT_EQ(notices[0].card_id(), -1); // a hidden card is not named
    EXPECT_EQ(notices[0].reason().find("Test Bear"), std::string::npos);
}

TEST_F(LibrarySearchTest, SeveralCardsAreChosenUpToTheNumber)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Two");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().min(), 0u);
    EXPECT_EQ(full.prompt().max(), 2u);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // still private
    const int handBefore = int(players[0]->getZones().value(ZoneNames::HAND)->getCards().size());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0, 1}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore + 2);
    EXPECT_EQ(library(players[0]).size(), before.size() - 2);
    EXPECT_TRUE(hasShuffle(done));
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 2);
    EXPECT_EQ(notices[0].card_id(), -1); // hidden cards are not named
}

TEST_F(LibrarySearchTest, ManaValueAtMostXOffersOnlyCheapArtifacts)
{
    startGame();
    putOnTable(players[0], "Test Forest");
    putOnTable(players[0], "Test Forest");
    putOnTable(players[0], "Test Forest"); // X = 3 lands
    Server_Card *spell = cast(players[0], "Test Capped Tutor");
    int cheap = 0;
    for (const Server_Card *c : players[0]->getZones().value(ZoneNames::DECK)->getCards()) {
        cheap += c->getName() == QLatin1String("Test Gem") ? 1 : 0; // mana value 2; Test Idol is 5
    }
    ASSERT_GT(cheap, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().options_size(), cheap) << "Test Idol (mana value 5) is not offered at X = 3";
}

TEST_F(LibrarySearchTest, SearchToTheGraveyardIsPublic)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Mill Tutor");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    ASSERT_GE(grave->getCards().size(), 1);
    EXPECT_EQ(grave->getCards().last()->getName(), QStringLiteral("Test Bear"));
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_NE(notices[0].card_id(), -1); // a graveyard is public
}

TEST_F(LibrarySearchTest, DefinedPlayerTargetedControllerPromptsOpponentPrivatelyAndSupportsDecline)
{
    startGame();
    Server_Card *oppBear1 = putOnTable(players[1], "Test Bear");
    Server_Card *oppBear2 = putOnTable(players[1], "Test Bear");

    // Without an arrow, resolve refuses immediately without prompting opponent.
    Server_Card *path1 = cast(players[0], "Test Path");
    GameEventStorage bad;
    EXPECT_EQ(resolve(players[0], path1, bad), Response::RespContextError);
    EXPECT_EQ(pendingId(), 0u);

    // Point at opponent's bear and resolve: opponent receives the Optional Confirm prompt.
    pointAt(players[0], path1, players[1], oppBear1);
    GameEventStorage optReq;
    ASSERT_EQ(resolve(players[0], path1, optReq), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());

    // Opponent declines (option 1 = "no"): creature is exiled, no search or shuffle occurs.
    GameEventStorage declined;
    ASSERT_EQ(answer(players[1], pendingId(), {1}, declined), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_FALSE(hasShuffle(declined));
    EXPECT_TRUE(noticesOf(declined, Event_GameLogNotice::LIBRARY_SEARCHED).isEmpty());

    // Cast a second Test Path at oppBear2; opponent accepts (option 0 = "yes") and privately searches their library.
    Server_Card *path2 = cast(players[0], "Test Path");
    pointAt(players[0], path2, players[1], oppBear2);
    GameEventStorage optReq2;
    ASSERT_EQ(resolve(players[0], path2, optReq2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());

    GameEventStorage accept;
    ASSERT_EQ(answer(players[1], pendingId(), {0}, accept), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    const Event_PromptRequest full = requestOf(accept, false);
    const Event_PromptRequest redacted = requestOf(accept, true);
    EXPECT_EQ(full.prompt().options_size(), 10) << "opponent sees their 10 basic lands";
    EXPECT_EQ(redacted.prompt().options_size(), 0) << "caster does not see opponent's library";

    GameEventStorage done;
    ASSERT_EQ(answer(players[1], full.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 2);
    Server_CardZone *p1Table = players[1]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(p1Table->getCards().size(), 1);
    EXPECT_EQ(p1Table->getCards().first()->getName(), QStringLiteral("Test Forest"));
    EXPECT_TRUE(p1Table->getCards().first()->getTapped());
    EXPECT_TRUE(hasShuffle(done));
}

// CHANGEZONE-V5: "each player may search their library for a basic land card": every player answers their own prompt in
// turn order, and only that player sees the options.
TEST_F(LibrarySearchTest, DefinedPlayerEachPlayerSearchesTheirOwnLibraryInTurn)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Each Search");
    GameEventStorage start;
    ASSERT_EQ(resolve(players[0], spell, start), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(pendingId(), 0u) << "player " << i;
        EXPECT_EQ(game->getPendingResolve()->responderId, players[i]->getPlayerId()) << "player " << i;
        // Optional$ True asks yes/no first for the caster only; each searcher then picks privately.
        GameEventStorage step;
        const Event_PromptRequest peek = requestOf(step, false);
        (void)peek;
        const unsigned id = pendingId();
        ASSERT_EQ(answer(players[i], id, {0}, step), Response::RespOk);
        if (pendingId() != 0u && game->getPendingResolve()->responderId == players[i]->getPlayerId()) {
            const Event_PromptRequest full = requestOf(step, false);
            EXPECT_EQ(full.prompt().options_size(), 10);
            GameEventStorage picked;
            ASSERT_EQ(answer(players[i], pendingId(), {0}, picked), Response::RespOk);
            if (i == 2) {
                EXPECT_TRUE(hasShuffle(picked)) << "the whole resolve runs once the last player has answered";
            }
        }
    }
    EXPECT_EQ(pendingId(), 0u);
    for (int i = 0; i < 3; ++i) {
        int forests = 0;
        for (const Server_Card *card : players[i]->getZones().value(ZoneNames::HAND)->getCards()) {
            forests += card->getName() == QStringLiteral("Test Forest");
        }
        EXPECT_EQ(forests, 1) << "player " << i;
    }
}

// CHANGEZONE-V5: the choices go in APNAP order (CR 101.4): the active player first, then the rest in turn order, even
// when the active player is neither the caster nor the lowest player id.
TEST_F(LibrarySearchTest, DefinedPlayerEachPlayerSearchesInApnapOrder)
{
    startGame();
    game->setActivePlayer(players[1]->getPlayerId());
    Server_Card *spell = cast(players[0], "Test Each Search");
    GameEventStorage start;
    ASSERT_EQ(resolve(players[0], spell, start), Response::RespOk);
    QList<int> responders;
    while (pendingId() != 0u) {
        const int responder = game->getPendingResolve()->responderId;
        if (responders.isEmpty() || responders.last() != responder) {
            responders.append(responder);
        }
        Server_Player *who = qobject_cast<Server_Player *>(game->getPlayers().value(responder));
        GameEventStorage step;
        ASSERT_EQ(answer(who, pendingId(), {0}, step), Response::RespOk);
        ASSERT_LT(responders.size(), 6);
    }
    // The caster's Optional$ yes/no comes first; then the searches go active player first.
    QStringList seen;
    for (int r : responders) {
        seen.append(QString::number(r));
    }
    EXPECT_EQ(responders, (QList<int>{players[0]->getPlayerId(), players[1]->getPlayerId(), players[2]->getPlayerId(),
                                      players[0]->getPlayerId()}))
        << seen.join(QLatin1Char(',')).toStdString();
}

// CHANGEZONE-V5: "target opponent puts a creature from their hand onto the battlefield": only the other players act,
// each from their own hand.
TEST_F(LibrarySearchTest, DefinedPlayerOpponentsPutACreatureFromTheirOwnHand)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        Server_CardZone *deck = players[i]->getZones().value(ZoneNames::DECK);
        Server_CardZone *hand = players[i]->getZones().value(ZoneNames::HAND);
        const QList<Server_Card *> cards = deck->getCards();
        for (int pos = 0; pos < cards.size(); ++pos) {
            if (cards[pos]->getName() == QStringLiteral("Test Bear")) {
                CardToMove move;
                move.set_card_id(pos);
                GameEventStorage ges;
                ASSERT_EQ(players[i]->moveCard(ges, deck, {&move}, hand, 0, 0), Response::RespOk);
                break;
            }
        }
    }
    Server_Card *spell = cast(players[0], "Test Each Hand");
    GameEventStorage start;
    ASSERT_EQ(resolve(players[0], spell, start), Response::RespOk);
    // Each opponent picks from their own hand (the caster is never asked); a lone bear is forced, so no prompt.
    int prompts = 0;
    int lastResponder = 0;
    while (pendingId() != 0u) {
        const int responder = game->getPendingResolve()->responderId;
        EXPECT_NE(responder, players[0]->getPlayerId());
        EXPECT_GE(responder, lastResponder) << "turn order";
        lastResponder = responder;
        Server_Player *who = qobject_cast<Server_Player *>(game->getPlayers().value(responder));
        GameEventStorage step;
        ASSERT_EQ(answer(who, pendingId(), {0}, step), Response::RespOk);
        ASSERT_LT(++prompts, 4);
    }
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    for (int i = 1; i < 3; ++i) {
        const auto &table = players[i]->getZones().value(ZoneNames::TABLE)->getCards();
        ASSERT_EQ(table.size(), 1) << "player " << i;
        EXPECT_EQ(table.first()->getName(), QStringLiteral("Test Bear"));
    }
}

// LIB-UNKNOWN: one card the server can't read is offered by hand, marked, instead of refusing the search.
TEST_F(LibrarySearchTest, AnUncheckedCardIsOfferedMarkedAlongsideTheMatches)
{
    unscriptedCards = 1;
    startGame();
    Server_Card *spell = cast(players[0], "Test Quiet Tutor");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().min(), 0u);
    ASSERT_EQ(full.prompt().options_size(), 31); // 30 bears and the unchecked card
    int marked = -1;
    for (int i = 0; i < full.prompt().options_size(); ++i) {
        if (full.prompt().options(i).label().find("(not checked)") != std::string::npos) {
            EXPECT_EQ(marked, -1);
            marked = i;
        }
    }
    ASSERT_GE(marked, 0);
    EXPECT_NE(full.prompt().text().find("1 card the server can't check"), std::string::npos);
    EXPECT_EQ(full.prompt().text().find("Oddity"), std::string::npos);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // the table sees no card
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {unsigned(marked)}, done), Response::RespOk);
    const Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    bool taken = false;
    for (const Server_Card *card : hand->getCards()) {
        taken = taken || card->getName() == QLatin1String("Test Unscripted Oddity");
    }
    EXPECT_TRUE(taken);
    for (const auto &notice : noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED)) {
        EXPECT_EQ(notice.reason().find("Oddity"), std::string::npos); // a hidden card is not named
    }
}

TEST_F(LibrarySearchTest, MostlyUncheckedLibraryStaysManualWithoutNamingCards)
{
    unscriptedCards = 25; // more than a quarter of the library
    startGame();
    Server_Card *spell = cast(players[0], "Test Quiet Tutor");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            EXPECT_EQ(event.GetExtension(Event_GameLogNotice::ext).reason().find("Oddity"), std::string::npos);
        }
    }
}

// LIB-UNKNOWN: a split card in the library has both halves' types (709.4), so it is checked, not unknown.
TEST_F(LibrarySearchTest, ASplitCardInTheLibraryIsCheckedWithBothHalves)
{
    splitCard = true;
    startGame();
    Server_Card *spell = cast(players[0], "Test Instant Tutor");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    int split = 0;
    for (const auto &o : full.prompt().options()) {
        split += o.label() == "Test Left // Test Right" ? 1 : 0; // unmarked: it was checked
    }
    EXPECT_EQ(split, 1);
    EXPECT_EQ(full.prompt().text().find("not checked"), std::string::npos);
}

int forestsIn(Server_Player *player, const char *zone)
{
    const QList<Server_Card *> cards = player->getZones().value(zone)->getCards();
    return static_cast<int>(std::count_if(cards.cbegin(), cards.cend(), [](const Server_Card *card) {
        return card->getName() == QLatin1String("Test Forest");
    }));
}

TEST_F(LibrarySearchTest, AFoundLandMayEnterOnlyWhileAnOpponentIsAhead)
{
    startGame();
    putOnTable(players[1], "Test Forest"); // one opponent controls more lands than the caster
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], cast(players[0], "Test Explore"), ges), Response::RespOk);
    GameEventStorage picked;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, picked), Response::RespOk);
    const Event_PromptRequest offer = requestOf(picked);
    ASSERT_EQ(offer.prompt().kind(), ServerInfo_Prompt::CONFIRM); // asked once there is a card to put
    const int hand = forestsIn(players[0], ZoneNames::HAND);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], offer.prompt().prompt_id(), {0}, done), Response::RespOk);
    ASSERT_EQ(forestsIn(players[0], ZoneNames::TABLE), 1);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().first()->getTapped());
    EXPECT_EQ(forestsIn(players[0], ZoneNames::HAND), hand);
    EXPECT_TRUE(hasShuffle(done)); // the hand link has no card left to move, and still shuffles
    EXPECT_EQ(pendingId(), 0u);
}

TEST_F(LibrarySearchTest, ADeclinedLandGoesToTheHand)
{
    startGame();
    putOnTable(players[1], "Test Forest");
    const int hand = forestsIn(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], cast(players[0], "Test Explore"), ges), Response::RespOk);
    GameEventStorage picked;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, picked), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(picked).prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(forestsIn(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(forestsIn(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_TRUE(hasShuffle(done));
}

TEST_F(LibrarySearchTest, WithNoOpponentAheadTheLandGoesToTheHandUnasked)
{
    startGame();
    putOnTable(players[0], "Test Forest");
    putOnTable(players[1], "Test Forest");
    const int hand = forestsIn(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], cast(players[0], "Test Explore"), ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(forestsIn(players[0], ZoneNames::TABLE), 1); // only the one that was there
    EXPECT_EQ(forestsIn(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_TRUE(hasShuffle(done));
}

TEST_F(LibrarySearchTest, FindingNothingAsksNothingMoreAndShuffles)
{
    startGame();
    putOnTable(players[1], "Test Forest");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], cast(players[0], "Test Explore"), ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(forestsIn(players[0], ZoneNames::TABLE), 0);
    EXPECT_TRUE(hasShuffle(done));
}

TEST_F(LibrarySearchTest, ASplitSearchSettlesItsOwnShuffleWithoutALaterLink)
{
    const auto reasonsOf = [](const QString &last) {
        const rules::CardScript card = rules::CardScript::parse(
            QStringLiteral("Name:Test Split Search\nManaCost:W\nTypes:Sorcery\n"
                           "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Forest | "
                           "RememberChanged$ True | Shuffle$ False | SubAbility$ DBHand\n"
                           "SVar:DBHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand") +
            last + QLatin1Char('\n'));
        return rules::checkSupport(card.faces.at(0)).abilities.first().reasons;
    };
    EXPECT_EQ(reasonsOf(" | Shuffle$ True"), QStringList{});
    // T6-LIBPOS-SHUFFLE (#2159): `Shuffle$ False` on the search is read by the handler, so the shuffle no longer has
    // to come from a later link - not even when that link may be skipped or not run at all.
    EXPECT_FALSE(reasonsOf("").contains("zone:ChangeZone.Shuffle"));
    EXPECT_FALSE(reasonsOf(" | Shuffle$ True | Optional$ True").contains("zone:ChangeZone.Shuffle"));
    EXPECT_FALSE(reasonsOf(" | Shuffle$ True | ConditionDefined$ Remembered | ConditionPresent$ Land")
                     .contains("zone:ChangeZone.Shuffle"));
}

} // namespace

TEST_F(LibrarySearchTest, CultivateSplitsRememberedLandsAndShuffles)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Cultivate");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_EQ(first.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(first.prompt().max(), 2u);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], first.prompt().prompt_id(), {0, 1}, second), Response::RespOk);
    unsigned pending = pendingId();
    GameEventStorage done;
    if (pending != 0) { // which of the two goes onto the battlefield
        const Event_PromptRequest split = requestOf(second);
        ASSERT_EQ(split.prompt().options_size(), 2);
        ASSERT_EQ(answer(players[0], pending, {0}, done), Response::RespOk);
    } else {
        done = second;
    }
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_TRUE(table->getCards().first()->getTapped());
    int lands = 0;
    for (const Server_Card *card : hand->getCards()) {
        lands += card->getName() == QLatin1String("Test Forest");
    }
    EXPECT_EQ(lands, 1);
    EXPECT_EQ(library(players[0]).size(), before.size() - 2);
    EXPECT_TRUE(hasShuffle(second) || hasShuffle(done));
}

TEST_F(LibrarySearchTest, PassageUntapsOnlyWithFourLands)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        putOnTable(players[0], "Test Forest");
    }
    Server_Card *spell = cast(players[0], "Test Passage");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 4);
    EXPECT_FALSE(table->getCards().last()->getTapped()); // the fourth land: untapped again

    Server_Card *again = cast(players[1], "Test Passage");
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[1], again, ges2), Response::RespOk);
    GameEventStorage done2;
    ASSERT_EQ(answer(players[1], requestOf(ges2).prompt().prompt_id(), {0}, done2), Response::RespOk);
    EXPECT_TRUE(players[1]->getZones().value(ZoneNames::TABLE)->getCards().first()->getTapped()); // only one land
}

TEST_F(LibrarySearchTest, WorldlyTutorPutsThePickOnTopAfterShuffling)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Worldly");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    const int pickedId = req.prompt().options(0).card().id();
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {0}, done), Response::RespOk);
    ASSERT_FALSE(library(players[0]).isEmpty());
    EXPECT_EQ(library(players[0]).first(), pickedId);
    EXPECT_TRUE(hasShuffle(done));
}

TEST_F(LibrarySearchTest, RampSearchSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "SP$ ChangeZone | Origin$ Library | Destination$ Library | LibraryPosition$ 0 | ChangeType$ Creature")),
        QStringList{});
    // T6-LIBPOS-SHUFFLE (#2159): `Shuffle$ False` is read by the search handler, so it is supported on its own.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | Shuffle$ False"))
            .isEmpty());
}

TEST_F(LibrarySearchTest, DifferentNamesAndNoShuffleSupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
                                                    "ChangeType$ Artifact | ChangeNum$ 2 | DifferentNames$ True")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(
                                     "SP$ ChangeZone | Origin$ Library | Destination$ Hand | DifferentNames$ Maybe"))
                    .contains(QStringLiteral("param:ChangeZone.DifferentNames")));
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Defined$ Player | Origin$ Library | Destination$ Hand "
                                              "| ChangeType$ Creature | ChangeNum$ 2 | DifferentNames$ True"))
            .contains(QStringLiteral("param:ChangeZone.DifferentNames")));
    // #2778: a graveyard pick reads DifferentNames too; a pick from the hand doesn't.
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | DifferentNames$ True")),
        QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse(
                "SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Creature | DifferentNames$ True"))
            .isEmpty());
    // T6-LIBPOS-SHUFFLE (#2159): the search handler reads `NoShuffle$ True`, so the shuffle no longer has to come
    // from a later link - neither alone nor chained with another NoShuffle$ True link.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | NoShuffle$ True"))
            .isEmpty());
    {
        const QMap<QString, QString> chainNoShuffle = {
            {QStringLiteral("Next"),
             QStringLiteral(
                 "DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | NoShuffle$ True")},
        };
        EXPECT_EQ(checkAbilityLink(
                      ScriptAbility::parse(
                          "SP$ ChangeZone | Origin$ Library | Destination$ Hand | NoShuffle$ True | SubAbility$ Next"),
                      false, &chainNoShuffle),
                  QStringList{});
        const QMap<QString, QString> chainShuffle = {
            {QStringLiteral("Next"), QStringLiteral("DB$ Shuffle")},
        };
        EXPECT_EQ(checkAbilityLink(
                      ScriptAbility::parse(
                          "SP$ ChangeZone | Origin$ Library | Destination$ Hand | NoShuffle$ True | SubAbility$ Next"),
                      false, &chainShuffle),
                  QStringList{});
    }
    const rules::ZoneMoveSpec spec = rules::ZoneMoveSpec::parse(ScriptAbility::parse(
        "SP$ ChangeZone | Origin$ Library | Destination$ Hand | DifferentNames$ True | NoShuffle$ True"));
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_TRUE(spec.differentNames);
    EXPECT_TRUE(spec.noShuffle);
    EXPECT_TRUE(
        rules::ZoneMoveSpec::parse(
            ScriptAbility::parse("SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | DifferentNames$ True"))
            .unsupported.isEmpty());
    // Only a library search reads NoShuffle.
    EXPECT_TRUE(rules::ZoneMoveSpec::parse(
                    ScriptAbility::parse("SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | NoShuffle$ True"))
                    .unsupported.contains(QStringLiteral("zone-param:NoShuffle")));
}

TEST_F(LibrarySearchTest, DifferentNamesRefusesTwoCardsWithTheSameName)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Different Names");
    const QList<int> before = library(players[0]);
    // Candidates are offered in library order: find a same-name pair and a different-name pair.
    QStringList names;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::DECK)->getCards()) {
        if (card->getName() == QLatin1String("Test Gem") || card->getName() == QLatin1String("Test Idol")) {
            names.append(card->getName());
        }
    }
    ASSERT_EQ(names.size(), 4);
    unsigned same0 = 0, same1 = 0, diff0 = 0, diff1 = 0;
    bool haveSame = false, haveDiff = false;
    for (int i = 0; i < names.size(); ++i) {
        for (int j = i + 1; j < names.size(); ++j) {
            if (names[i] == names[j] && !haveSame) {
                same0 = unsigned(i), same1 = unsigned(j), haveSame = true;
            } else if (names[i] != names[j] && !haveDiff) {
                diff0 = unsigned(i), diff1 = unsigned(j), haveDiff = true;
            }
        }
    }
    ASSERT_TRUE(haveSame && haveDiff);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_NE(request.prompt().text().find("(different names)"), std::string::npos);
    ASSERT_EQ(request.prompt().options_size(), 4);
    EXPECT_EQ(library(players[0]), before); // nothing moves until answered
    // Two cards of one name: refused cleanly without revealing hidden card names, nothing moves.
    GameEventStorage refused;
    EXPECT_NE(answer(players[0], request.prompt().prompt_id(), {same0, same1}, refused), Response::RespOk);
    EXPECT_EQ(library(players[0]).size(), before.size());
    EXPECT_FALSE(hasShuffle(refused));
    for (const auto *item : refused.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            EXPECT_EQ(event.GetExtension(Event_GameLogNotice::ext).reason().find("Test Gem"), std::string::npos);
            EXPECT_EQ(event.GetExtension(Event_GameLogNotice::ext).reason().find("Test Idol"), std::string::npos);
        }
    }
}

TEST_F(LibrarySearchTest, DifferentNamesTakesTwoDifferentlyNamedCardsAndShuffles)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Different Names");
    const QList<int> before = library(players[0]);
    QStringList names;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::DECK)->getCards()) {
        if (card->getName() == QLatin1String("Test Gem") || card->getName() == QLatin1String("Test Idol")) {
            names.append(card->getName());
        }
    }
    ASSERT_EQ(names.size(), 4);
    unsigned a = 0, b = 1;
    for (unsigned j = 1; j < 4; ++j) {
        if (names[int(j)] != names[0]) {
            b = j;
            break;
        }
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {a, b}, done), Response::RespOk);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    int gems = 0, idols = 0;
    for (const Server_Card *card : hand->getCards()) {
        gems += card->getName() == QLatin1String("Test Gem");
        idols += card->getName() == QLatin1String("Test Idol");
    }
    EXPECT_EQ(gems, 1);
    EXPECT_EQ(idols, 1);
    EXPECT_EQ(library(players[0]).size(), before.size() - 2);
    EXPECT_TRUE(hasShuffle(done));
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk); // #1830: the shuffle is undone
    EXPECT_EQ(library(players[0]).size(), before.size());
}

// #4302: a card under an alternate title still has its real name, so it doesn't differ from the card's other printings.
TEST_F(LibrarySearchTest, DifferentNamesReadsAnAlternateTitleAsTheRealName)
{
    server.library.addEdition("1 C Test Gem @Some Artist ${\"flavorName\": \"Test Jewel\"}\n");
    altTitles = true;
    startGame();
    Server_Card *spell = cast(players[0], "Test Different Names");
    const int before = library(players[0]).size();
    const auto indexOf = [](const Event_PromptRequest &request, const std::string &label) {
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            if (request.prompt().options(i).label() == label) {
                return i;
            }
        }
        ADD_FAILURE() << "not offered: " << label;
        return 0;
    };
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    GameEventStorage refused;
    EXPECT_NE(answer(players[0], first.prompt().prompt_id(),
                     {unsigned(indexOf(first, "Test Jewel")), unsigned(indexOf(first, "Test Gem"))}, refused),
              Response::RespOk);
    EXPECT_EQ(library(players[0]).size(), before);
    EXPECT_FALSE(hasShuffle(refused));

    // Two truly different cards are taken.
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], spell, again), Response::RespOk);
    const Event_PromptRequest second = requestOf(again);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], second.prompt().prompt_id(),
                     {unsigned(indexOf(second, "Test Jewel")), unsigned(indexOf(second, "Test Idol"))}, done),
              Response::RespOk);
    EXPECT_EQ(library(players[0]).size(), before - 2);
    EXPECT_TRUE(hasShuffle(done));
}

TEST_F(LibrarySearchTest, NoShuffleSearchLeavesTheShuffleToTheLaterLink)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test No Shuffle");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
    int shuffles = 0;
    for (const auto *item : done.getGameEventList()) {
        shuffles += item->getGameEvent().HasExtension(Event_Shuffle::ext) ? 1 : 0;
    }
    EXPECT_EQ(shuffles, 1); // only the DB$ Shuffle link, not the search itself
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size() >= 1, true);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk); // #1830: the shuffle is undone
}

TEST_F(LibrarySearchTest, SearchToBattlefieldManualCardEntersAndEmitsPartialNotice)
{
    includeWalker = true;
    startGame();
    Server_Card *spell = cast(players[0], "Test Walker Tutor");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().options_size(), 1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0}, done), Response::RespOk);

    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_EQ(table->getCards().first()->getName(), QStringLiteral("Test Walker"));

    bool foundNotice = false;
    for (const auto *item : done.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                foundNotice = true;
                EXPECT_EQ(QString::fromStdString(notice.card_name()), QStringLiteral("Test Walker"));
                EXPECT_TRUE(
                    QString::fromStdString(notice.reason()).contains(QStringLiteral("resolve its entry by hand")))
                    << notice.reason();
            }
        }
    }
    EXPECT_TRUE(foundNotice);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk); // #1830: the shuffle is undone
    EXPECT_TRUE(table->getCards().isEmpty());
}

// #1249 (Trinket Mage): "search your library for ..., reveal it" shows the found card though the script has no Reveal$.
TEST_F(LibrarySearchTest, RevealItInTheDescriptionNamesTheFoundCard)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Trinket Tutor");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_NE(notices[0].card_id(), -1);
    EXPECT_NE(notices[0].reason().find("Test Bear"), std::string::npos);
}

// #4301: "reveal it" shows everyone the found card itself, in the hand it went to.
TEST_F(LibrarySearchTest, ARevealedFindIsShownToEveryone)
{
    startGame();
    for (const char *name : {"Test Tutor", "Test Trinket Tutor"}) {
        SCOPED_TRACE(name);
        Server_Card *spell = cast(players[0], name);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        EXPECT_TRUE(publicReveals(ges).isEmpty()); // nothing is shown while the search is open
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
        const auto reveals = publicReveals(done);
        ASSERT_EQ(reveals.size(), 1);
        EXPECT_EQ(reveals[0].zone_name(), std::string(ZoneNames::HAND));
        ASSERT_EQ(reveals[0].cards_size(), 1);
        EXPECT_EQ(reveals[0].cards(0).name(), "Test Bear");
    }
}

// #4301: a search that doesn't say "reveal" shows nobody anything.
TEST_F(LibrarySearchTest, AFindThatIsNotRevealedIsShownToNobody)
{
    startGame();
    for (const char *name : {"Test Any Tutor", "Test Must Tutor", "Test Quiet Tutor"}) {
        SCOPED_TRACE(name);
        Server_Card *spell = cast(players[0], name);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
        for (const GameEventStorage *events : {&ges, &done}) {
            for (const auto *item : events->getGameEventList()) {
                EXPECT_FALSE(item->getGameEvent().HasExtension(Event_RevealCards::ext));
            }
        }
    }
}

// #4301: finding nothing reveals nothing.
TEST_F(LibrarySearchTest, FindingNothingRevealsNothing)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Tutor");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {}, done), Response::RespOk);
    EXPECT_TRUE(publicReveals(done).isEmpty());
}

// An unrestricted tutor ("a card") stays private.
TEST_F(LibrarySearchTest, UnrestrictedTutorStaysPrivate)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Any Tutor");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_id(), -1);
}

// #1916: a Mandatory unqualified tutor must find a card; one naming a quality may still find nothing.
TEST_F(LibrarySearchTest, AMandatoryTutorForAnyCardMustFindOne)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Must Tutor");
    const int librarySize = library(players[0]).size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().min(), 1u);
    EXPECT_EQ(request.prompt().max(), 1u);
    EXPECT_EQ(request.prompt().options_size(), librarySize);
    // Picking nothing is refused; the prompt stays open.
    GameEventStorage none;
    EXPECT_NE(answer(players[0], request.prompt().prompt_id(), {}, none), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(library(players[0]).size(), librarySize - 1);

    Server_Card *land = cast(players[0], "Test Must Land");
    GameEventStorage landGes;
    ASSERT_EQ(resolve(players[0], land, landGes), Response::RespOk);
    EXPECT_EQ(requestOf(landGes).prompt().min(), 0u); // a quality: failing to find stays allowed
}

// #2287: `Mandatory$ False` is the pick the search handler already makes by default: none may be taken.
TEST_F(LibrarySearchTest, ALibrarySearchWithMandatoryFalseMayTakeNone)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test May Tutor");
    const int librarySize = library(players[0]).size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(request.prompt().min(), 0u);
    EXPECT_EQ(request.prompt().max(), 1u);
    // Taking none is a legal answer: nothing leaves the library, and the search still shuffles it.
    GameEventStorage none;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {}, none), Response::RespOk);
    EXPECT_TRUE(hasShuffle(none));
    EXPECT_EQ(library(players[0]).size(), librarySize);
    const auto notices = noticesOf(none, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_id(), -1);
    EXPECT_EQ(notices[0].value(), 0);
}

// Z6 tail: `Optional$` on the untargeted picks the server asks about (planChosen / planPickFromBattlefield /
// planLibrarySearch), and the outer-line markers that change no rule.
TEST_F(LibrarySearchTest, OptionalPickShapesAreReadWhenTheServerAsks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // A graveyard pick of the targeted opponent's cards: that opponent may decline.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Graveyard | Destination$ Exile | ChangeType$ "
                  "Card.TargetedPlayerCtrl | ChangeNum$ 1 | Hidden$ True | Chooser$ Targeted | Optional$ Targeted")),
              QStringList{});
    // A battlefield pick: the caster may decline.
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ChangeType$ Creature.YouCtrl | ChangeNum$ "
            "1 | Hidden$ True | Optional$ You")),
        QStringList{});
    // A search is always optional (failing to find is allowed), so Optional$ You adds nothing.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | Optional$ You")),
              QStringList{});
    // Optional$ Targeted needs the targeted player as the chooser; nobody else can decline for them.
    EXPECT_TRUE(checkAbilityLink(
                    ScriptAbility::parse(
                        "SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Card | Hidden$ True | "
                        "Optional$ Targeted"))
                    .contains(QStringLiteral("param:ChangeZone.Optional")));
    // A targeted move may be declined after targeting: the resolver asks once (planCards).
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature.YouOwn | TargetMin$ 0 | "
            "TargetMax$ 1 | Optional$ You")),
        QStringList{});
}

TEST_F(LibrarySearchTest, HarmlessOuterLineMarkersAreRead)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // `Secondary$ True` / `LockInText$ True` only say a line's text is printed elsewhere (ability_grant.cpp AG1).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                                    "Secondary$ True")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
            "SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Card.White+YouOwn | TargetMin$ 0 "
            "| TargetMax$ 1 | LockInText$ True")),
        QStringList{});
    // `SelectPrompt$` is the pick's display text and `Mandatory$ True` the default (no may question).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn+cmcLE2 | "
                  "SelectPrompt$ Select up to two target creature cards | TargetMin$ 0 | TargetMax$ 2")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | Defined$ Remembered | "
                  "ConditionPresent$ Card | Mandatory$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ Play | CopyFromChosenName$ True | Mandatory$ True | WithoutManaCost$ True")),
              QStringList{});
}

TEST_F(LibrarySearchTest, AnOptionalGraveyardPickLetsTheTargetedOpponentDecline)
{
    startGame();
    Server_CardZone *deck = players[1]->getZones().value(ZoneNames::DECK);
    Server_CardZone *grave = players[1]->getZones().value(ZoneNames::GRAVE);
    Server_Card *bear = nullptr;
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size() && !bear; ++i) {
        if (cards[i]->getName() == QLatin1String("Test Bear")) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            ASSERT_EQ(players[1]->moveCard(ges, deck, {&move}, grave, 0, 0), Response::RespOk);
            bear = grave->getCards().last();
        }
    }
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = cast(players[0], "Test Optional Grave");
    pointAtPlayer(players[0], spell, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], pendingId(), {}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(grave->getCards().contains(bear)) << "declining moves nothing";
}

TEST_F(LibrarySearchTest, AnOptionalBattlefieldPickLetsTheCasterDecline)
{
    startGame();
    Server_Card *bear = putOnTable(players[0], "Test Bear");
    Server_Card *spell = cast(players[0], "Test Optional Table");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().contains(bear)) << "declining moves nothing";
}

// Z6: `WithMayLook$ True` on a hand card exiled face down keeps it lookable by the chooser; without it the card is
// hidden like any other face-down exile.
TEST_F(LibrarySearchTest, AHandCardExiledFaceDownIsLookableOnlyWithWithMayLook)
{
    startGame();
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == QLatin1String("Test Bear")) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage moved;
            ASSERT_EQ(players[0]->moveCard(moved, deck, {&move}, hand, 0, 0), Response::RespOk);
            break;
        }
    }
    ASSERT_FALSE(hand->getCards().isEmpty());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], cast(players[0], "Test May Look"), ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, done), Response::RespOk);
    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);
    Server_Card *lookable = exile->getCards().first();
    EXPECT_TRUE(lookable->getFaceDown());
    EXPECT_TRUE(lookable->mayLookFaceDown(players[0]->getPlayerId()));
    EXPECT_FALSE(lookable->mayLookFaceDown(players[1]->getPlayerId()));

    GameEventStorage ges2;
    const QList<Server_Card *> rest = deck->getCards();
    for (int i = 0; i < rest.size(); ++i) {
        if (rest[i]->getName() == QLatin1String("Test Bear")) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage moved;
            ASSERT_EQ(players[0]->moveCard(moved, deck, {&move}, hand, 0, 0), Response::RespOk);
            break;
        }
    }
    ASSERT_FALSE(hand->getCards().isEmpty());
    ASSERT_EQ(resolve(players[0], cast(players[0], "Test No Look"), ges2), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage done2;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, done2), Response::RespOk);
    ASSERT_EQ(exile->getCards().size(), 2);
    Server_Card *plain = nullptr;
    for (Server_Card *each : exile->getCards()) {
        if (each != lookable) {
            plain = each;
        }
    }
    ASSERT_NE(plain, nullptr);
    EXPECT_FALSE(plain->mayLookFaceDown(players[0]->getPlayerId()));
}

TEST_F(LibrarySearchTest, WithMayLookNeedsAFaceDownExile)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ExileFaceDown$ True | "
                  "WithMayLook$ True")),
              QStringList{});
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Hand | Destination$ Hand | WithMayLook$ True"))
            .contains(QStringLiteral("param:ChangeZone.WithMayLook")));
}

// Z6: `Optional$ You` on a targeted move asks the caster after targeting; declining moves nothing.
TEST_F(LibrarySearchTest, AnOptionalTargetedMoveAsksAndMayBeDeclined)
{
    startGame();
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    auto toGrave = [&]() -> Server_Card * {
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == QLatin1String("Test Bear")) {
                Server_Card *bear = cards[i];
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(players[0]->moveCard(ges, deck, {&move}, grave, 0, 0), Response::RespOk);
                return bear;
            }
        }
        return nullptr;
    };
    Server_Card *first = toGrave();
    ASSERT_NE(first, nullptr);
    Server_Card *decline = cast(players[0], "Test Optional Move");
    pointAt(players[0], decline, players[0], first);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], decline, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    GameEventStorage no;
    ASSERT_EQ(answer(players[0], pendingId(), {1}, no), Response::RespOk); // the second option: No
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(grave->getCards().contains(first)) << "declining moves nothing";

    Server_Card *second = toGrave();
    ASSERT_NE(second, nullptr);
    const int handBefore = int(hand->getCards().size());
    Server_Card *accept = cast(players[0], "Test Optional Move");
    pointAt(players[0], accept, players[0], second);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], accept, ges2), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage yes;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, yes), Response::RespOk); // Yes
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(hand->getCards().size(), handBefore + 1);
    EXPECT_TRUE(hand->getCards().contains(second));
}

TEST_F(LibrarySearchTest, DestAltSVarPicksTheAlternativeDestination)
{
    altCards = true;
    startGame();
    // X is 1: the found card goes onto the battlefield.
    Server_Card *spell = cast(players[0], "Test Alt True");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    ASSERT_FALSE(requestOf(ges).prompt().options().empty());
    const int pickedId = requestOf(ges).prompt().options(0).card().id();
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, done), Response::RespOk);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_EQ(table->getCards().first()->getId(), pickedId);

    // X is 0: the found card goes to the hand.
    Server_Card *second = cast(players[0], "Test Alt False");
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    const int handBefore = int(hand->getCards().size());
    GameEventStorage done2;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, done2), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore + 1);
}

TEST_F(LibrarySearchTest, DestAltSVarOnADefinedLibraryCardStaysManual)
{
    altCards = true;
    startGame();
    // The Defined$ library move reads no DestAltSVar, so nothing moves and nothing is asked.
    Server_Card *spell = cast(players[0], "Test Alt Defined");
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    const QList<int> before = ids(deck);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(ids(deck), before);
}

TEST_F(LibrarySearchTest, DestAltSVarMayAsksTheMover)
{
    altCards = true;
    startGame();
    Server_Card *spell = cast(players[0], "Test Alt May");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(ges.getGameEventList().size() > 0, true);
    // The question comes first; the search's pick follows once it is answered.
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage no;
    ASSERT_EQ(answer(players[0], pendingId(), {1}, no), Response::RespOk); // No: keep the hand
    ASSERT_NE(pendingId(), 0u);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    const int handBefore = int(hand->getCards().size());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, done), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore + 1);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
}
