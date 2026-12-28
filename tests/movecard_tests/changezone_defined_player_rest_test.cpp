/** @file changezone_defined_player_rest_test.cpp
 *  @brief Q2a: ChangeZone other players' picks and ChangeZoneAll player Defined (45 cards): the resolve side.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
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
    // ChangeZoneAll reading the player an earlier link targeted.
    {"sweep_ctrl", "Name:Test Sweep Controller\nManaCost:1 B\nTypes:Sorcery\n"
                   "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBMove\n"
                   "SVar:DBMove:DB$ ChangeZoneAll | Defined$ TargetedController | Origin$ Graveyard | "
                   "Destination$ Exile | ChangeType$ Card\n"},
    {"sweep_tgt", "Name:Test Sweep Target\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBMove\n"
                  "SVar:DBMove:DB$ ChangeZoneAll | Defined$ Targeted | Origin$ Graveyard | Destination$ Exile | "
                  "ChangeType$ Card\n"},
    // Teferi's Puzzle Box writes both: DefinedPlayer$ only repeats Defined$.
    {"sweep_both", "Name:Test Sweep Both\nManaCost:1 B\nTypes:Sorcery\n"
                   "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBMove\n"
                   "SVar:DBMove:DB$ ChangeZoneAll | DefinedPlayer$ Targeted | Defined$ Targeted | "
                   "Origin$ Graveyard | Destination$ Exile | ChangeType$ Card\n"},
    {"sweep_parent", "Name:Test Sweep Parent\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBMove\n"
                     "SVar:DBMove:DB$ ChangeZoneAll | Defined$ ParentTarget | Origin$ Graveyard | "
                     "Destination$ Exile | ChangeType$ Card\n"},
    // #2217 made ChangeZoneAll read Defined$ TargetedOwner; Player.NotedForExileDraw is still not read.
    {"sweep_noted", "Name:Test Sweep Noted\nManaCost:1 B\nTypes:Sorcery\n"
                    "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBMove\n"
                    "SVar:DBMove:DB$ ChangeZoneAll | Defined$ Player.NotedForExileDraw | Origin$ Graveyard | "
                    "Destination$ Exile | ChangeType$ Card\n"},
    // ChangeZoneAll reading the trigger's record.
    {"triggerer", "Name:Test Triggerer\nManaCost:1 B\nTypes:Creature\nPT:1/1\n"
                  "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                  "Execute$ TrigExile\n"
                  "SVar:TrigExile:DB$ ChangeZoneAll | Defined$ TriggeredCardOwner | Origin$ Graveyard | "
                  "Destination$ Exile | ChangeType$ Card\n"},
    // ChangeZone: another player's hidden hand pick, imprinted on the source permanent.
    {"imprinter", "Name:Test Imprinter\nManaCost:1 U\nTypes:Artifact\n"
                  "A:AB$ ChangeZone | Cost$ 0 | ValidTgts$ Player | Origin$ Hand | Destination$ Exile | "
                  "ChangeType$ Card | Mandatory$ True | Imprint$ True | DefinedPlayer$ Targeted\n"},
    // ChangeZone: the caster searches a target opponent's library, remembers a card that stays there.
    {"lib_remember", "Name:Test Lib Remember\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Library | Destination$ Library | "
                     "ChangeType$ Card | ChangeNum$ 1 | RememberChanged$ True | Reveal$ True | Shuffle$ False | "
                     "DefinedPlayer$ Targeted | Chooser$ You | SubAbility$ DBShuffle\n"
                     "SVar:DBShuffle:DB$ Shuffle | Defined$ You\n"},
    // ChangeZoneAll exiling the cards that share the targeted card's name.
    {"name_sweeper", "Name:Test Name Sweeper\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBMove\n"
                     "SVar:DBMove:DB$ ChangeZoneAll | Defined$ TargetedController | Origin$ Graveyard | "
                     "Destination$ Exile | ChangeType$ TargetedCard.sameName\n"},
    // ChangeZone: one pick across a player's graveyard, hand and library.
    {"picker", "Name:Test Three Zone Picker\nManaCost:1 B\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | ValidTgts$ Player | Origin$ Graveyard,Hand,Library | DefinedPlayer$ Targeted | "
               "Chooser$ You | Destination$ Exile | ChangeNum$ 2 | Hidden$ True | ChangeType$ Card\n"},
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
         {"Test Sweep Controller", "Test Sweep Target", "Test Sweep Both", "Test Sweep Parent", "Test Sweep Noted",
          "Test Triggerer", "Test Imprinter", "Test Three Zone Picker", "Test Lib Remember", "Test Name Sweeper"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneDefinedPlayerRestTest : public ::testing::Test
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

    void die(Server_Player *player, Server_Card *card)
    {
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode moved = player->processGameCommand(container.game_command(0), rc, ges);
        ASSERT_EQ(moved, Response::RespOk);
        ges.sendToGame(game);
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

    static void aim(Server_Player *caster,
                    Server_Card *spell,
                    Server_Player *targetPlayer,
                    Server_Card *targetCard,
                    const char *targetZone)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(targetPlayer->getPlayerId());
        if (targetCard) {
            arrow.set_target_zone(targetZone);
            arrow.set_target_card_id(targetCard->getId());
        } else {
            arrow.set_target_card_id(-1);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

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

    static int count(Server_Player *player, const char *zoneName)
    {
        return player->getZones().value(zoneName)->getCards().size();
    }

    static int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

// Q2a 1): ChangeZoneAll `Defined$ TargetedController` acts on the targeted permanent's controller's graveyard only.
TEST_F(ChangezoneDefinedPlayerRestTest, ChangeZoneAllTargetedControllerExilesOnlyThatPlayersGraveyardAndUndoes)
{
    startGame();
    Server_Card *host = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Sweep Controller", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1], host, ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0) << "the target's controller's graveyard was exiled";
    EXPECT_GE(count(players[0], ZoneNames::GRAVE), 1) << "the caster's graveyard is untouched";
    EXPECT_GE(count(players[2], ZoneNames::GRAVE), 1) << "the third player's graveyard is untouched";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1);
}

// Q2a 1): `Defined$ Targeted` / `ParentTarget` name the player an earlier link targeted.
TEST_F(ChangezoneDefinedPlayerRestTest, ChangeZoneAllTargetedAndParentTargetNameTheTargetedPlayer)
{
    for (const char *cardName : {"Test Sweep Target", "Test Sweep Both", "Test Sweep Parent"}) {
        startGame();
        put(players[0], "Test Bear", ZoneNames::GRAVE);
        put(players[1], "Test Bear", ZoneNames::GRAVE);
        put(players[2], "Test Bear", ZoneNames::GRAVE);
        Server_Card *spell = put(players[0], cardName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        aim(players[0], spell, players[2], nullptr, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << cardName << refusalOf(ges);
        EXPECT_EQ(count(players[2], ZoneNames::GRAVE), 0) << cardName;
        EXPECT_GE(count(players[0], ZoneNames::GRAVE), 1) << cardName;
        EXPECT_GE(count(players[1], ZoneNames::GRAVE), 1) << cardName;
        GameEventStorage undo;
        ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << cardName;
        EXPECT_EQ(count(players[2], ZoneNames::GRAVE), 1) << cardName;
        delete game;
        game = nullptr;
        for (int i = 0; i < 3; ++i) {
            delete uis[i];
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }
}

// Q2a 1): `Defined$ TriggeredCardOwner` is the owner of the card that set the trigger off.
TEST_F(ChangezoneDefinedPlayerRestTest, ChangeZoneAllTriggeredCardOwnerExilesTheTriggeringCardsOwnersGraveyard)
{
    startGame();
    Server_Card *triggerer = put(players[0], "Test Triggerer", ZoneNames::TABLE);
    ASSERT_NE(triggerer, nullptr);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    die(players[0], triggerer);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 0) << "the trigger owner's graveyard was exiled";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1) << "another player's graveyard is untouched";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 1);
}

// Q2a 1): a form the slice does not read stays manual and moves nothing.
TEST_F(ChangezoneDefinedPlayerRestTest, ChangeZoneAllUnsupportedPlayerFormMovesNothing)
{
    startGame();
    Server_Card *host = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Sweep Noted", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1], host, ZoneNames::TABLE);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1) << "Player.NotedForExileDraw is not read on ChangeZoneAll";
}

// Q2a 2): another player's hand pick is exiled and imprinted on the source permanent, and one undo takes it back.
TEST_F(ChangezoneDefinedPlayerRestTest, ImprintKeepsAnotherPlayersHandPickOnTheSourceAndUndoes)
{
    startGame();
    Server_Card *imprinter = put(players[0], "Test Imprinter", ZoneNames::TABLE);
    ASSERT_NE(imprinter, nullptr);
    for (int i = 0; i < 3; ++i) {
        put(players[1], "Test Bear", ZoneNames::HAND);
    }
    const int handBefore = count(players[1], ZoneNames::HAND);
    const int exileBefore = count(players[1], ZoneNames::EXILE);
    ResponseContainer rc(0);
    Command_ActivateAbility activate;
    activate.set_card_id(imprinter->getId());
    activate.set_ability_index(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    aim(players[0], ability, players[1], nullptr, nullptr);
    Command_ResolveCard cmd;
    cmd.set_card_id(ability->getId());
    GameEventStorage asked;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, asked), Response::RespOk) << noticeText(asked).toStdString();
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GE(request.prompt().options_size(), 1)
        << "the targeted player picks from their hand: " << request.prompt().text();
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handBefore) << "nothing moves until answered";
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(0);
    GameEventStorage wrong;
    EXPECT_NE(players[0]->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "the caster can't pick here";
    GameEventStorage done;
    ASSERT_EQ(players[1]->cmdPromptResponse(reply, rc, done), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handBefore - 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), exileBefore + 1);
    EXPECT_EQ(imprinter->getImprintedCards().size(), 1) << "the pick is kept on the source";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), exileBefore);
    EXPECT_TRUE(imprinter->getImprintedCards().isEmpty());
}

// Q2a 3): one pick across a target player's graveyard, hand and library, and one undo for the whole resolve.
TEST_F(ChangezoneDefinedPlayerRestTest, ThreeZoneTargetedPickExilesTwoCardsAndUndoes)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Three Zone Picker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1], nullptr, nullptr);
    const int hand = count(players[1], ZoneNames::HAND);
    const int grave = count(players[1], ZoneNames::GRAVE);
    const int deck = count(players[1], ZoneNames::DECK);
    const int exile = count(players[1], ZoneNames::EXILE);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GE(request.prompt().options_size(), 2);
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(0);
    reply.add_option(1);
    ResponseContainer answerRc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, answerRc, done), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), exile + 2);
    EXPECT_EQ(count(players[1], ZoneNames::HAND) + count(players[1], ZoneNames::GRAVE) +
                  count(players[1], ZoneNames::DECK),
              hand + grave + deck - 2);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), exile);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), grave);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deck);
}

// Q2a 2): the caster searches a target opponent's library and remembers a card that stays there.
TEST_F(ChangezoneDefinedPlayerRestTest, CasterRemembersATargetOpponentsLibraryCardWithoutMovingIt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Lib Remember", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1], nullptr, nullptr);
    const int deckB = count(players[1], ZoneNames::DECK);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << noticeText(asked).toStdString();
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_GE(request.prompt().options_size(), 1);
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    reply.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage wrong;
    EXPECT_NE(players[1]->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "the caster is the chooser";
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB) << "a remembered library card stays in the library";
}

// Q2a 1): `TargetedCard.sameName` compares with the targeted card's name, not the source's.
TEST_F(ChangezoneDefinedPlayerRestTest, ChangeZoneAllExilesOnlyTheTargetedCardsNamesakes)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Imprinter", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Name Sweeper", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[0], host, ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::EXILE, "Test Bear"), 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Imprinter"), 1) << "another name stays";

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
}

// Automation off: the server moves nothing.
TEST_F(ChangezoneDefinedPlayerRestTest, AutomationOffMovesNothing)
{
    startGame(false, false);
    Server_Card *host = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Sweep Controller", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1], host, ZoneNames::TABLE);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1);
}

} // namespace
