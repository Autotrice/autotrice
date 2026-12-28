/** @file changezone_none_noreveal_test.cpp
 *  @brief B1: ChangeZone targets:none, NoReveal and UnlessCost: B1: ChangeZone targets:none, NoReveal and UnlessCost
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Untargeted picks without Hidden$: Forge reads them as hidden picks.
    {"raise",
     "Name:Test Raise\nManaCost:1 B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
     "ChangeType$ Creature.YouOwn | ChangeNum$ 1\n"},
    {"retreat", "Name:Test Retreat\nManaCost:1 U\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Battlefield | "
                "Destination$ Hand | ChangeType$ Creature.YouCtrl | ChangeNum$ 1\n"},
    // NoReveal$ True keeps a restricted search of two zones to the hand private.
    {"quietalt", "Name:Test Quiet Alt\nManaCost:2\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                 "OriginAlternative$ Graveyard | Destination$ Hand | Hidden$ True | ChangeType$ Creature | "
                 "ChangeNum$ 1 | NoReveal$ True\n"},
    {"loudalt", "Name:Test Loud Alt\nManaCost:2\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                "OriginAlternative$ Graveyard | Destination$ Hand | Hidden$ True | ChangeType$ Creature | "
                "ChangeNum$ 1\n"},
    // UnlessCost$ on a hand pick: pay life instead of putting a card from the hand on top of the library.
    {"tax", "Name:Test Tax\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ Library | "
            "Hidden$ True | ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True | UnlessCost$ PayLife<3> | "
            "UnlessPayer$ You\n"},
    // ZONE-EXILE-PICK: pick one of the cards this resolve exiled and forget the picked one.
    {"exilepick", "Name:Test Exile Pick\nManaCost:2\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                  "Destination$ Exile | ChangeType$ Creature | ChangeNum$ 2 | Hidden$ True | RememberChanged$ True | "
                  "SubAbility$ DBPick\nSVar:DBPick:DB$ ChangeZone | Hidden$ True | Origin$ Exile | Destination$ Hand | "
                  "ChangeType$ Creature.IsRemembered | ChangeNum$ 1 | Mandatory$ True | ForgetChanged$ True\n"},
    // B1: an exile pick that is not among remembered cards: "return a creature card you own from exile to your hand".
    {"exileback", "Name:Test Exile Back\nManaCost:1 W\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Exile | "
                  "Destination$ Hand | ChangeType$ Creature.YouOwn | ChangeNum$ 1\n"},
    // B1: an untargeted pick among the caster's commanders in the command zone.
    {"cmdback", "Name:Test Command Back\nManaCost:1 W\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Command | "
                "Destination$ Hand | ChangeType$ Creature.YouOwn | ChangeNum$ 1\n"},
    {"cmdfield", "Name:Test Command Field\nManaCost:2 W\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Command | "
                 "Destination$ Battlefield | ChangeType$ Creature.YouOwn | ChangeNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Raise", "Test Retreat", "Test Quiet Alt", "Test Loud Alt", "Test Tax",
                             "Test Exile Pick", "Test Exile Back", "Test Command Back", "Test Command Field"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneNoneNorevealTest : public ::testing::Test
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

    /// Registers a bear as @p player's commander and moves it to their command zone.
    static Server_Card *commanderOf(Server_Player *player)
    {
        Server_Card *bear = put(player, "Test Bear", ZoneNames::HAND);
        if (!bear) {
            return nullptr;
        }
        GameEventStorage reg;
        player->registerCommander(bear, &reg, false);
        CardToMove move;
        move.set_card_id(bear->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::COMMAND), 0, 0),
                  Response::RespOk);
        const QList<Server_Card *> cards = zone(player, ZoneNames::COMMAND)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static int sizeOf(Server_Player *player, const char *name)
    {
        return zone(player, name)->getCards().size();
    }
};

TEST_F(ChangezoneNoneNorevealTest, GraveyardPickWithoutHiddenIsPrivateAndUndoable)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Raise", ZoneNames::STACK);
    ASSERT_NE(dead, nullptr);
    ASSERT_NE(spell, nullptr);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    ASSERT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().options_size(), 1);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // the others are not shown the options
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::GRAVE), 1); // the spell itself
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getName(), "Test Bear");
}

TEST_F(ChangezoneNoneNorevealTest, GraveyardPickWithoutHiddenAndNothingToPickChangesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Raise", ZoneNames::STACK);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
}

TEST_F(ChangezoneNoneNorevealTest, BattlefieldPickWithoutHiddenReturnsTheChosenCreature)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Retreat", ZoneNames::STACK);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    ASSERT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand + 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
}

TEST_F(ChangezoneNoneNorevealTest, NoRevealKeepsTheFoundCardsName)
{
    startGame();
    for (const char *name : {"Test Quiet Alt", "Test Loud Alt"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        const unsigned id = requestOf(ges).prompt().prompt_id();
        ASSERT_NE(id, 0u) << name;
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], id, {0}, done), Response::RespOk);
        bool named = false;
        bool found = false;
        for (const auto *item : done.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::LIBRARY_SEARCHED) {
                found = true;
                named = event.GetExtension(Event_GameLogNotice::ext).reason().find("Test Bear") != std::string::npos;
            }
        }
        ASSERT_TRUE(found) << name;
        EXPECT_EQ(named, qstrcmp(name, "Test Loud Alt") == 0) << name;
    }
}

TEST_F(ChangezoneNoneNorevealTest, UnlessCostOnAHandPickPayingLifeSkipsThePick)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Tax", ZoneNames::STACK);
    put(players[0], "Test Bear", ZoneNames::HAND);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    const int life = players[0]->getCounters().value(0)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage paid;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, paid), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life - 3);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life);
}

TEST_F(ChangezoneNoneNorevealTest, UnlessCostOnAHandPickDecliningPutsTheCardOnTheLibrary)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Tax", ZoneNames::STACK);
    put(players[0], "Test Bear", ZoneNames::HAND);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    const int deck = sizeOf(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage declined;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, declined), Response::RespOk);
    // Declining runs the pick; a lone card in hand may be chosen without a prompt.
    if (game->getPendingResolve()) {
        ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
        GameEventStorage picked;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, picked), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand - 1);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), deck + 1);
}

TEST_F(ChangezoneNoneNorevealTest, ExilePickOfRememberedCardsForgetsThePickedOne)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Exile Pick", ZoneNames::STACK);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    for (int guard = 0; guard < 4 && game->getPendingResolve(); ++guard) {
        const PendingResolve *pending = game->getPendingResolve();
        GameEventStorage step;
        // Not a std::initializer_list picked by ?: — the list's backing array would die with the full expression.
        const bool pickTwo = pending->spec.max >= 2;
        ASSERT_EQ(pickTwo ? answer(players[0], pending->promptId, {0, 1}, step)
                          : answer(players[0], pending->promptId, {0}, step),
                  Response::RespOk);
    }
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::EXILE), 1); // the other exiled card stays there
}

TEST_F(ChangezoneNoneNorevealTest, ExilePickNotAmongRememberedCardsIsPrivateAndUndoable)
{
    startGame();
    Server_Card *exiled = put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *spell = put(players[0], "Test Exile Back", ZoneNames::STACK);
    ASSERT_NE(exiled, nullptr);
    ASSERT_NE(spell, nullptr);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    ASSERT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().options_size(), 1);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // the others are not shown the options
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::EXILE), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::EXILE), 1);
}

TEST_F(ChangezoneNoneNorevealTest, ExilePickWithNothingMatchingChangesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Exile Back", ZoneNames::STACK);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
}

TEST_F(ChangezoneNoneNorevealTest, CommandZonePickReturnsTheCommanderToHandPrivatelyAndUndoes)
{
    startGame(true);
    Server_Card *cmdr = commanderOf(players[0]);
    ASSERT_NE(cmdr, nullptr);
    Server_Card *spell = put(players[0], "Test Command Back", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    ASSERT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().options_size(), 1);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // the others are not shown the options
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::COMMAND), 0);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand + 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::COMMAND), 1);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
}

TEST_F(ChangezoneNoneNorevealTest, CommandZonePickOntoTheBattlefieldIsNotACast)
{
    startGame(true);
    Server_Card *cmdr = commanderOf(players[0]);
    ASSERT_NE(cmdr, nullptr);
    const int taxId = players[0]->getCommanderTaxCounterId(cmdr);
    const int tax = taxId >= 0 ? players[0]->getCounters().value(taxId)->getCount() : 0;
    Server_Card *spell = put(players[0], "Test Command Field", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::COMMAND), 0);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::TABLE), 1);
    if (taxId >= 0) {
        EXPECT_EQ(players[0]->getCounters().value(taxId)->getCount(), tax); // 903.8: only a cast adds tax
    }
}

TEST_F(ChangezoneNoneNorevealTest, CommandZonePickWithNoCommanderChangesNothing)
{
    startGame(true);
    Server_Card *spell = put(players[0], "Test Command Back", ZoneNames::STACK);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
}

} // namespace
