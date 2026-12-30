/** @file changezone_chooser_player_test.cpp
 *  @brief B2: ChangeZone Chooser and DefinedPlayer: B2: ChangeZone Chooser and DefinedPlayer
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
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"raise", "Name:Test Raise\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature.YouOwn | "
              "Chooser$ You | DefinedPlayer$ You\n"},
    {"other", "Name:Test Other\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature.YouOwn | "
              "Chooser$ Opponent\n"},
    {"snatch", "Name:Test Snatch\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
               "DefinedPlayer$ Opponent | Chooser$ You | Shuffle$ True\n"},
    {"askopp", "Name:Test Askopp\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
               "DefinedPlayer$ You | Chooser$ Opponent | Shuffle$ True\n"},
    // review-G1 (#4386): `Chooser$ Player.Other` is the same "an opponent chooses" word as `Opponent`.
    {"askother", "Name:Test Askother\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
                 "DefinedPlayer$ You | Chooser$ Player.Other | Shuffle$ True\n"},
    {"fieldsnatch", "Name:Test Fieldsnatch\nManaCost:1 B\nTypes:Sorcery\n"
                    "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | "
                    "ChangeNum$ 1 | DefinedPlayer$ Opponent | Chooser$ You | Shuffle$ True\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"each", "Name:Test Each\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ Put\n"
             "SVar:Put:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature.Elf | "
             "Mandatory$ True | DefinedPlayer$ Player.IsRemembered | Chooser$ Player.IsRemembered | ChangeNum$ 1\n"},
    {"chosen", "Name:Test Chosen\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ Put\n"
               "SVar:Put:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature.Elf | "
               "Hidden$ True | Mandatory$ True | DefinedPlayer$ ChosenPlayer | Chooser$ You | ChangeNum$ 1\n"},
    {"chosub", "Name:Test Chosub\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | ChooseSubAbility$ Yes | "
               "CantChooseSubAbility$ No\n"
               "SVar:Yes:DB$ GainLife | Defined$ ChosenPlayer | LifeAmount$ 3\n"
               "SVar:No:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"cantsub", "Name:Test Cantsub\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent+withMoreLandsThanYou | "
                "ChooseSubAbility$ Yes | CantChooseSubAbility$ No\n"
                "SVar:Yes:DB$ GainLife | Defined$ ChosenPlayer | LifeAmount$ 3\n"
                "SVar:No:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"omen",
     "Name:Test Omen\nManaCost:3\nTypes:Artifact\n"
     "T:Mode$ Phase | Phase$ Draw | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ Dig | Defined$ TriggeredPlayer | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
     "RememberChanged$ True | SubAbility$ DBLand\n"
     "SVar:DBLand:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | "
     "ChangeType$ Land.IsRemembered+ControlledBy TriggeredPlayer | ChangeNum$ 1 | "
     "DefinedPlayer$ TriggeredPlayer | Chooser$ TriggeredPlayer | Hidden$ True | Mandatory$ True\n"},
    {"breach",
     "Name:Test Breach\nManaCost:5 W W\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Permanent | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
     "SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | Triggers$ TrigUpkeep | RememberObjects$ Remembered | Duration$ Permanent | "
     "ForgetOnMoved$ Exile | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:TrigUpkeep:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | Execute$ BreachReturn | "
     "TriggerZones$ Command\n"
     "SVar:BreachReturn:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Card.IsRemembered | "
     "DefinedPlayer$ TriggeredPlayer | Mandatory$ True | ForgetChanged$ True | Hidden$ True\n"},
    {"topdeck", "Name:Test Topdeck\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | LibraryPosition$ 0 | ChangeType$ Card | "
                "ChangeNum$ 2 | Reorder$ True | DefinedPlayer$ Opponent | Chooser$ You | Shuffle$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Raise", "Test Other", "Test Snatch", "Test Askopp", "Test Topdeck", "Test Fieldsnatch", "Test Each",
          "Test Chosen", "Test Chosub", "Test Cantsub", "Test Askother"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Elf", "main");
    deck.addCard("Test Omen", "main");
    deck.addCard("Test Breach", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneChooserPlayerTest : public ::testing::Test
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
};

static Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

static int count(Server_Player *player, const char *zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        n += card->getName() == name;
    }
    return n;
}

static QList<int> libraryIds(Server_Player *player)
{
    QList<int> ids;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        ids.append(card->getId());
    }
    return ids;
}

static void target(Server_Player *caster, Server_Card *spell, Server_Card *card, const char *zoneName)
{
    Command_CreateArrow arrow;
    arrow.set_start_player_id(caster->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(caster->getPlayerId());
    arrow.set_target_zone(zoneName);
    arrow.set_target_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
}

TEST_F(ChangezoneChooserPlayerTest, ChooserYouOnATargetedMoveResolvesAndUndoes)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Raise", ZoneNames::STACK);
    target(players[0], spell, dead, ZoneNames::GRAVE);
    const int handBefore = count(players[0], ZoneNames::HAND, "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), handBefore + 1);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), handBefore);
}

TEST_F(ChangezoneChooserPlayerTest, AnOpponentChoosingStaysManualAndMovesNothing)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Other", ZoneNames::STACK);
    target(players[0], spell, dead, ZoneNames::GRAVE);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(ChangezoneChooserPlayerTest, AutomationOffMovesNothing)
{
    startGame(false, false);
    Server_Card *dead = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Raise", ZoneNames::STACK);
    target(players[0], spell, dead, ZoneNames::GRAVE);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

// B2: the caster (`Chooser$ You`) searches each opponent's library and picks what goes to that opponent's exile.
TEST_F(ChangezoneChooserPlayerTest, CasterSearchesEachOpponentsLibraryAndOnlyTheCasterIsAsked)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Snatch", ZoneNames::STACK);
    const int deckB = zone(players[1], ZoneNames::DECK)->getCards().size();
    const int deckC = zone(players[2], ZoneNames::DECK)->getCards().size();
    const QList<int> beforeB = libraryIds(players[1]);
    const QList<int> beforeC = libraryIds(players[2]);
    ResponseContainer rc(0);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    Event_PromptRequest request = requestOf(asked);
    ASSERT_GE(request.prompt().options_size(), 1);
    int answered = 0;
    while (request.prompt().options_size() > 0) {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        GameEventStorage wrong;
        EXPECT_NE(players[1]->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "an opponent can't pick";
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
        ++answered;
        request = requestOf(done);
        if (answered > 4) {
            break;
        }
    }
    EXPECT_EQ(answered, 2) << "one pick per opponent's library";
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[2], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), deckB - 1);
    EXPECT_EQ(zone(players[2], ZoneNames::DECK)->getCards().size(), deckC - 1);

    // The shuffle is taken back: both opponents' libraries get their old order and the exiled cards again.
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[2], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(libraryIds(players[1]), beforeB) << "the order the shuffle replaced is back";
    EXPECT_EQ(libraryIds(players[2]), beforeC) << "the order the shuffle replaced is back";
}

// B2: `Chooser$ Opponent` with two opponents: the caster picks which one, then only that opponent searches.
TEST_F(ChangezoneChooserPlayerTest, CasterPicksWhichOpponentSearchesTheCastersLibrary)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Askopp", ZoneNames::STACK);
    const int deckA = zone(players[0], ZoneNames::DECK)->getCards().size();
    const QList<int> beforeA = libraryIds(players[0]);
    ResponseContainer rc(0);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest who = requestOf(asked);
    ASSERT_EQ(who.prompt().options_size(), 2) << "one option per opponent";
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0) << "nothing moves until answered";

    Command_PromptResponse pick;
    pick.set_prompt_id(who.prompt().prompt_id());
    pick.add_option(1); // the second opponent
    GameEventStorage wrong;
    EXPECT_NE(players[1]->cmdPromptResponse(pick, rc, wrong), Response::RespOk) << "only the caster picks";
    GameEventStorage chosen;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, chosen), Response::RespOk);

    const Event_PromptRequest search = requestOf(chosen);
    ASSERT_GE(search.prompt().options_size(), 1);
    Command_PromptResponse take;
    take.set_prompt_id(search.prompt().prompt_id());
    take.add_option(0);
    GameEventStorage notChooser;
    EXPECT_NE(players[0]->cmdPromptResponse(take, rc, notChooser), Response::RespOk) << "the caster can't search here";
    EXPECT_NE(players[1]->cmdPromptResponse(take, rc, notChooser), Response::RespOk) << "nor the other opponent";
    GameEventStorage done;
    ASSERT_EQ(players[2]->cmdPromptResponse(take, rc, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1)
        << "the card is exiled from its owner's library";
    EXPECT_EQ(zone(players[2], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckA - 1);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk); // the shuffle is taken back
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(libraryIds(players[0]), beforeA) << "the order the shuffle replaced is back";
}

// review-G1 (#4386): `Chooser$ Player.Other` reads like `Chooser$ Opponent`: the caster picks which opponent
// searches the caster's library, and only that opponent answers the search.
TEST_F(ChangezoneChooserPlayerTest, PlayerOtherChooserIsReadLikeOpponent)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Askother", ZoneNames::STACK);
    const QList<int> beforeA = libraryIds(players[0]);
    ResponseContainer rc(0);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest who = requestOf(asked);
    ASSERT_EQ(who.prompt().options_size(), 2) << "one option per opponent";

    Command_PromptResponse pick;
    pick.set_prompt_id(who.prompt().prompt_id());
    pick.add_option(1); // the second opponent
    GameEventStorage chosen;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, chosen), Response::RespOk);

    const Event_PromptRequest search = requestOf(chosen);
    ASSERT_GE(search.prompt().options_size(), 1);
    Command_PromptResponse take;
    take.set_prompt_id(search.prompt().prompt_id());
    take.add_option(0);
    GameEventStorage notChooser;
    EXPECT_NE(players[1]->cmdPromptResponse(take, rc, notChooser), Response::RespOk) << "not the other opponent";
    GameEventStorage done;
    ASSERT_EQ(players[2]->cmdPromptResponse(take, rc, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(libraryIds(players[0]), beforeA);
}

// B2: the caster picks two cards from each opponent's library and orders them on top of that library.
TEST_F(ChangezoneChooserPlayerTest, CasterPicksAndOrdersCardsOnTopOfEachOpponentsLibrary)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Topdeck", ZoneNames::STACK);
    const int deckB = zone(players[1], ZoneNames::DECK)->getCards().size();
    const int deckC = zone(players[2], ZoneNames::DECK)->getCards().size();
    ResponseContainer rc(0);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    Event_PromptRequest request = requestOf(asked);
    ASSERT_GE(request.prompt().options_size(), 2);
    int answered = 0;
    while (request.prompt().options_size() > 0 && answered < 8) {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        reply.add_option(1);
        GameEventStorage wrong;
        EXPECT_NE(players[1]->cmdPromptResponse(reply, rc, wrong), Response::RespOk)
            << "an opponent can't pick or order";
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
        ++answered;
        request = requestOf(done);
    }
    EXPECT_EQ(answered, 4) << "a pick and an order per opponent's library";
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), deckB) << "the cards stay in the owner's library";
    EXPECT_EQ(zone(players[2], ZoneNames::DECK)->getCards().size(), deckC);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
}

// B2: the caster picks a creature from each opponent's library; it enters that opponent's battlefield, not the
// caster's.
TEST_F(ChangezoneChooserPlayerTest, CasterPicksACreatureOntoEachOpponentsBattlefield)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Fieldsnatch", ZoneNames::STACK);
    ResponseContainer rc(0);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    Event_PromptRequest request = requestOf(asked);
    ASSERT_GE(request.prompt().options_size(), 1);
    int answered = 0;
    while (request.prompt().options_size() > 0 && answered < 4) {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        GameEventStorage wrong;
        EXPECT_NE(players[1]->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "an opponent can't pick";
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
        ++answered;
        request = requestOf(done);
    }
    EXPECT_EQ(answered, 2) << "one pick per opponent's library";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0) << "nothing enters under the caster";
}

} // namespace

/// A Test Elf in @p player's hand, drawn out of the library when the opening hand has none.
static Server_Card *elfInHand(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::HAND)->getCards()) {
        if (card->getName() == QLatin1String("Test Elf")) {
            return card;
        }
    }
    return nullptr;
}

// J4c: inside a RepeatEach over players, `DefinedPlayer$ Player.IsRemembered` is the iteration's player: each player
// puts a creature from their own hand onto the battlefield, and one undo takes it all back.
TEST_F(ChangezoneChooserPlayerTest, EachPlayerPutsACreatureFromTheirOwnHandAndUndoes)
{
    startGame();
    for (Server_Player *p : players) {
        if (!elfInHand(p)) {
            put(p, "Test Elf", ZoneNames::HAND);
        }
        ASSERT_NE(elfInHand(p), nullptr);
    }
    Server_Card *spell = put(players[0], "Test Each", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    for (Server_Player *p : players) {
        EXPECT_EQ(count(p, ZoneNames::TABLE, "Test Elf"), 1) << "each player's own elf";
        EXPECT_EQ(count(p, ZoneNames::HAND, "Test Elf"), 0);
    }

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    for (Server_Player *p : players) {
        EXPECT_EQ(count(p, ZoneNames::TABLE, "Test Elf"), 0);
        EXPECT_EQ(count(p, ZoneNames::HAND, "Test Elf"), 1);
    }
}

// J4c: `DefinedPlayer$ ChosenPlayer` is the opponent the ChoosePlayer link picked: the caster takes a creature out of
// that player's graveyard.
TEST_F(ChangezoneChooserPlayerTest, TheChosenPlayersGraveyardIsTheOneSearched)
{
    startGame();
    Server_Card *elf1 = put(players[1], "Test Elf", ZoneNames::GRAVE);
    Server_Card *elf2 = put(players[2], "Test Elf", ZoneNames::GRAVE);
    ASSERT_NE(elf1, nullptr);
    ASSERT_NE(elf2, nullptr);
    Server_Card *spell = put(players[0], "Test Chosen", ZoneNames::STACK);
    const int handBefore =
        count(players[0], ZoneNames::HAND, "Test Elf") + count(players[2], ZoneNames::HAND, "Test Elf");
    ResponseContainer rc(0);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest who = requestOf(asked);
    ASSERT_EQ(who.prompt().options_size(), 2) << "one option per opponent";
    Command_PromptResponse pick;
    pick.set_prompt_id(who.prompt().prompt_id());
    pick.add_option(1); // the second opponent
    GameEventStorage chosen;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, chosen), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Elf"), 1) << "the other opponent's graveyard is untouched";
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Elf"), 0) << "the chosen player's elf was taken";
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Elf") + count(players[2], ZoneNames::HAND, "Test Elf"),
              handBefore + 1)
        << "the elf went to a hand";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Elf"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Elf"), 1);
}

// t8-786: ChooseSubAbility$ runs right after the pick and reads the player picked.
TEST_F(ChangezoneChooserPlayerTest, ChooseSubAbilityRunsOnTheChosenPlayer)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Chosub", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ResponseContainer rc(0);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest who = requestOf(asked);
    ASSERT_EQ(who.prompt().options_size(), 2);
    Command_PromptResponse pick;
    pick.set_prompt_id(who.prompt().prompt_id());
    pick.add_option(0);
    GameEventStorage chosen;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, chosen), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal() + players[2]->getLifeTotal(), 40 + 40 + 3) << "the chosen opponent gained 3";
}

// t8-786: with nobody to pick, CantChooseSubAbility$ runs instead of the resolve stopping.
TEST_F(ChangezoneChooserPlayerTest, CantChooseSubAbilityRunsWhenNobodyCanBePicked)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Cantsub", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 45) << "the caster gained 5";
    EXPECT_EQ(players[1]->getLifeTotal() + players[2]->getLifeTotal(), 80);
}

/// Moves @p name from @p player's hand or library to the top of their library.
static Server_Card *toTop(Server_Player *player, const QString &name)
{
    Server_Card *card = nullptr;
    for (Server_Card *each : player->getZones().value(ZoneNames::DECK)->getCards()) {
        if (each->getName() == name) {
            card = each;
            break;
        }
    }
    if (!card) {
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(deck->getCards().indexOf(card));
    GameEventStorage ges;
    EXPECT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
    return deck->getCards().first();
}

// t8-941 (Omen Machine): at another player's draw step the exiled top card is a land: that player puts it onto the
// battlefield.
TEST_F(ChangezoneChooserPlayerTest, TriggeredPlayerPutsTheExiledLandOntoTheirBattlefield)
{
    startGame();
    put(players[0], "Test Omen");
    ASSERT_NE(toTop(players[1], "Test Forest"), nullptr);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(2); // draw step
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack.first(), ges), Response::RespOk);
    Event_PromptRequest request = requestOf(ges);
    int guard = 0;
    while (request.prompt().options_size() > 0 && guard++ < 3) {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        GameEventStorage wrong;
        EXPECT_NE(players[0]->cmdPromptResponse(reply, rc, wrong), Response::RespOk)
            << "the trigger's controller isn't asked";
        GameEventStorage done;
        ASSERT_EQ(players[1]->cmdPromptResponse(reply, rc, done), Response::RespOk);
        request = requestOf(done);
    }
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Forest"), 1) << "the land enters under the triggered player";
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Forest"), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
}

// t8-941: a nonland among the remembered cards leaves nothing to put onto the battlefield.
TEST_F(ChangezoneChooserPlayerTest, TriggeredPlayerPutsNothingWhenTheExiledCardIsNoLand)
{
    startGame();
    put(players[0], "Test Omen");
    ASSERT_NE(toTop(players[1], "Test Bear"), nullptr);
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(2);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack.first(), ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
}

// t8-941: the checker reads the Omen Machine and Dimensional Breach shapes; other pickers stay manual.
TEST_F(ChangezoneChooserPlayerTest, TriggeredPlayerExilePickShapesAreChecked)
{
    const auto reasons = [](const QString &text) { return rules::checkAbilityLink(rules::ScriptAbility::parse(text)); };
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | "
                      "ChangeType$ Land.IsRemembered+ControlledBy TriggeredPlayer | ChangeNum$ 1 | "
                      "DefinedPlayer$ TriggeredPlayer | Chooser$ TriggeredPlayer | Hidden$ True | Mandatory$ True"),
              QStringList{});
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Card.IsRemembered | "
                      "DefinedPlayer$ TriggeredPlayer | Mandatory$ True | ForgetChanged$ True | Hidden$ True"),
              QStringList{});
    EXPECT_FALSE(reasons("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Card.IsRemembered | "
                         "DefinedPlayer$ Opponent | Mandatory$ True | Hidden$ True")
                     .isEmpty());
}

// t8-941 (Dimensional Breach): the exiled permanents come back one at a time, each at its owner's upkeep, and only that
// player is asked.
TEST_F(ChangezoneChooserPlayerTest, BreachReturnsOneOwnedCardAtEachPlayersUpkeep)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[1], "Test Forest");
    put(players[1], "Test Forest");
    Server_Card *spell = put(players[0], "Test Breach", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 2);
    ASSERT_EQ(count(players[1], ZoneNames::EXILE, "Test Forest"), 2);

    // Player B's upkeep: B returns one of their own exiled cards; A's exiled cards stay put.
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1); // upkeep
    Server_Card *trigger = nullptr;
    Server_Player *holder = nullptr;
    for (Server_Player *each : {players[0], players[1]}) {
        const QList<Server_Card *> stack = zone(each, ZoneNames::STACK)->getCards();
        if (!stack.isEmpty()) {
            trigger = stack.first();
            holder = each;
        }
    }
    ASSERT_NE(trigger, nullptr) << "the Effect-held upkeep trigger went on the stack";
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(holder, trigger, ges), Response::RespOk);
    Event_PromptRequest request = requestOf(ges);
    int guard = 0;
    while (request.prompt().options_size() > 0 && guard++ < 3) {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        GameEventStorage wrong;
        EXPECT_NE(players[0]->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "the other player isn't asked";
        GameEventStorage done;
        ASSERT_EQ(players[1]->cmdPromptResponse(reply, rc, done), Response::RespOk);
        request = requestOf(done);
    }
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Forest"), 1) << "one card, to its owner";
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Forest"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 2) << "the other player's cards stay exiled";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
}
