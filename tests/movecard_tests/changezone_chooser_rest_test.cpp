/** @file changezone_chooser_rest_test.cpp
 *  @brief J4b: ChangeZone Chooser leftovers (33 cards): J4b: ChangeZone Chooser leftovers (33 cards)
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
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    // "Target player searches their library for a basic land card, puts it onto the battlefield tapped."
    {"fetch", "Name:Test Fetch\nManaCost:1 G\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | ValidTgts$ Player | Origin$ Library | Destination$ Battlefield | Tapped$ True | "
              "ChangeType$ Land.Basic | Chooser$ Targeted\n"},
    // "Target player searches their library for a card, then shuffles and puts that card on top."
    {"tutor", "Name:Test Tutor\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | ValidTgts$ Player | Origin$ Library | Destination$ Library | LibraryPosition$ 0 | "
              "Mandatory$ True | ChangeType$ Land.Basic | ChangeNum$ 1 | Chooser$ Targeted\n"},
    // J4c: "Each target player searches their library for a card, then shuffles and puts that card on top."
    {"dtutor", "Name:Test Dtutor\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | DefinedPlayer$ Targeted | ValidTgts$ Player | TargetMin$ 1 | TargetMax$ 2 | "
               "Origin$ Library | Destination$ Library | LibraryPosition$ 0 | ChangeType$ Land.Basic | ChangeNum$ 1\n"},
    // "Search target player's library for three cards and exile them": the caster picks.
    {"cap", "Name:Test Cap\nManaCost:1\nTypes:Sorcery\n"
            "A:SP$ ChangeZone | ValidTgts$ Player | Chooser$ You | Origin$ Library | Destination$ Exile | "
            "ChangeType$ Card | ChangeNum$ 3 | Mandatory$ True | IsCurse$ True\n"},
    // An opponent of the caster picks from the targeted player's library.
    {"oppcap", "Name:Test Opponent Cap\nManaCost:1\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | ValidTgts$ Player | DefinedPlayer$ Targeted | Chooser$ Opponent | Origin$ Library | "
               "Destination$ Hand | ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True\n"},
    // A chosen player is not a form the server reads.
    {"chosen", "Name:Test Chosen\nManaCost:1 G\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | ValidTgts$ Player | Origin$ Library | Destination$ Battlefield | "
               "ChangeType$ Land.Basic | Chooser$ ChosenPlayer\n"},
};

/// The reason of the last notice, for a failure message.
std::string refusalOf(const GameEventStorage &ges)
{
    std::string reason;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
            reason = item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason();
        }
    }
    return reason;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Fetch", "Test Tutor", "Test Cap", "Test Chosen", "Test Dtutor", "Test Opponent Cap"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneChooserRestTest : public ::testing::Test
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

int count(Server_Player *player, const char *zoneName)
{
    return player->getZones().value(zoneName)->getCards().size();
}

static QList<int> libraryIds(Server_Player *player)
{
    QList<int> ids;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        ids.append(card->getId());
    }
    return ids;
}

void aim(Server_Player *caster, Server_Card *spell, Server_Player *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(caster->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getPlayerId());
    cmd.set_target_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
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

/// Answers the search prompt with the first @p n options as @p chooser; every player in @p others is turned away.
void pickFirst(Server_Player *chooser, const QList<Server_Player *> &others, const Event_PromptRequest &request, int n)
{
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    for (int i = 0; i < n; ++i) {
        reply.add_option(i);
    }
    ResponseContainer rc(0);
    for (Server_Player *other : others) {
        GameEventStorage wrong;
        EXPECT_NE(other->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "only the chooser answers";
    }
    GameEventStorage done;
    ASSERT_EQ(chooser->cmdPromptResponse(reply, rc, done), Response::RespOk);
}

TEST_F(ChangezoneChooserRestTest, TargetedPlayerSearchesTheirOwnLibraryOntoTheBattlefieldTapped)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Fetch", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckB = count(players[1], ZoneNames::DECK);
    const int tableB = count(players[1], ZoneNames::TABLE);
    const QList<int> beforeB = libraryIds(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_GE(request.prompt().options_size(), 1) << "the target is asked, not left to do it by hand";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), tableB) << "nothing moves until the target answers";
    pickFirst(players[1], {players[0], players[2]}, request, 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), tableB + 1);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB - 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0) << "the caster gets nothing";
    bool tapped = false;
    for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        tapped = tapped || (card->getName() == QLatin1String("Test Forest") && card->getTapped());
    }
    EXPECT_TRUE(tapped);
    ASSERT_NE(libraryIds(players[1]), beforeB) << "the search shuffled the target's library";
    // The search's shuffle is taken back: the target's library gets its old order and the land again.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), tableB);
    EXPECT_EQ(libraryIds(players[1]), beforeB) << "the order the shuffle replaced is back";
}

TEST_F(ChangezoneChooserRestTest, TargetedPlayerPutsTheirPickOnTopOfTheirLibrary)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Tutor", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[2]);
    const int deckC = count(players[2], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_GE(request.prompt().options_size(), 1);
    pickFirst(players[2], {players[0], players[1]}, request, 1);
    EXPECT_EQ(count(players[2], ZoneNames::DECK), deckC);
    ASSERT_FALSE(zone(players[2], ZoneNames::DECK)->getCards().isEmpty());
    EXPECT_EQ(zone(players[2], ZoneNames::DECK)->getCards().first()->getName(), QString("Test Forest"));
}

// J4c: `DefinedPlayer$ Targeted` (no Chooser$): each targeted player searches their own library, in turn, and puts the
// card on top; the caster is not asked and gets nothing.
TEST_F(ChangezoneChooserRestTest, EachTargetedPlayerSearchesTheirOwnLibraryAndPutsItOnTop)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Dtutor", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    aim(players[0], spell, players[2]);
    const int deckB = count(players[1], ZoneNames::DECK);
    const int deckC = count(players[2], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Event_PromptRequest request = requestOf(ges);
    ASSERT_GE(request.prompt().options_size(), 1) << "a target is asked, not left to do it by hand";
    int answered = 0;
    while (request.prompt().options_size() > 0 && answered < 4) {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        ResponseContainer rc(0);
        GameEventStorage wrong;
        EXPECT_NE(players[0]->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "the caster is not asked";
        // Whichever target is asked answers; the other turns away.
        GameEventStorage done;
        Response::ResponseCode code = players[1]->cmdPromptResponse(reply, rc, done);
        if (code != Response::RespOk) {
            done = GameEventStorage();
            code = players[2]->cmdPromptResponse(reply, rc, done);
        }
        ASSERT_EQ(code, Response::RespOk);
        ++answered;
        request = requestOf(done);
    }
    EXPECT_EQ(answered, 2) << "one search per targeted player";
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB);
    EXPECT_EQ(count(players[2], ZoneNames::DECK), deckC);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().first()->getName(), QString("Test Forest"));
    EXPECT_EQ(zone(players[2], ZoneNames::DECK)->getCards().first()->getName(), QString("Test Forest"));
}

TEST_F(ChangezoneChooserRestTest, CasterSearchesTargetedPlayersLibraryWhenChooserIsYou)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Cap", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckB = count(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_GE(request.prompt().options_size(), 3);
    pickFirst(players[0], {players[1], players[2]}, request, 3);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 3);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB - 3);
}

TEST_F(ChangezoneChooserRestTest, AnOpponentOfTheCasterSearchesTheTargetedPlayersLibrary)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Opponent Cap", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckB = count(players[1], ZoneNames::DECK);
    const int handB = count(players[1], ZoneNames::HAND);
    const int handC = count(players[2], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges);
    const Event_PromptRequest who = requestOf(ges);
    ASSERT_EQ(who.prompt().options_size(), 2) << "the caster says which opponent";
    Command_PromptResponse pick;
    pick.set_prompt_id(who.prompt().prompt_id());
    pick.add_option(1); // player C
    ResponseContainer rc(0);
    GameEventStorage asked;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, asked), Response::RespOk);
    const Event_PromptRequest search = requestOf(asked);
    ASSERT_GE(search.prompt().options_size(), 1);
    pickFirst(players[2], {players[0], players[1]}, search, 1);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB - 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handB + 1) << "into its owner's hand";
    EXPECT_EQ(count(players[2], ZoneNames::HAND), handC);
}

TEST_F(ChangezoneChooserRestTest, ChosenPlayerChoosingStaysManualAndMovesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Chosen", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckB = count(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB);
}

TEST_F(ChangezoneChooserRestTest, AutomationOffMovesNothing)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Fetch", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckB = count(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB);
}

} // namespace
