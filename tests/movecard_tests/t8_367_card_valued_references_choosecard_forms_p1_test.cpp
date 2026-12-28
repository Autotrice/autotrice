/** @file t8_367_card_valued_references_choosecard_forms_p1_test.cpp
 *  @brief T8-367 (part 1): the ChooseCard forms read through the shared card and player references, resolved by the
 *         server: a graveyard pool of the cards an earlier link targeted with the chosen player choosing, each
 *         chooser limited to the cards of their left neighbour, and an amount counted from the targeted player.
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
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/3\n"},
    // Deliver Unto Evil's shape: target cards in a graveyard, an opponent chooses two of them.
    {"deliver", "Name:Test Deliver\nManaCost:2 B\nTypes:Sorcery\n"
                "A:SP$ Pump | ValidTgts$ Card.YouCtrl | TargetMin$ 0 | TargetMax$ 4 | TgtZone$ Graveyard | "
                "SubAbility$ DBChoosePlayer\n"
                "SVar:DBChoosePlayer:DB$ ChoosePlayer | Choices$ Player.Opponent | SubAbility$ DBChoose\n"
                "SVar:DBChoose:DB$ ChooseCard | DefinedCards$ Targeted | ChoiceZone$ Graveyard | Amount$ 2 | "
                "Mandatory$ True | Defined$ ChosenPlayer | SubAbility$ DBReturn\n"
                "SVar:DBReturn:DB$ ChangeZone | Defined$ Targeted | Origin$ Graveyard | Destination$ Hand\n"},
    // Grenzo's Rebuttal's shape: each player picks from the player to their left.
    {"rebuttal", "Name:Test Rebuttal\nManaCost:4 R\nTypes:Sorcery\n"
                 "A:SP$ ChooseCard | Defined$ Player | ChooseEach$ Creature | ControlledByPlayer$ Left | "
                 "Mandatory$ True | SubAbility$ DBDestroy\n"
                 "SVar:DBDestroy:DB$ Destroy | Defined$ ChosenCard\n"},
    // Split the Party's shape: half the creatures of the targeted player, rounded up.
    {"party", "Name:Test Party\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ Mill | ValidTgts$ Player | NumCards$ 1 | SubAbility$ DBChoose\n"
              "SVar:DBChoose:DB$ ChooseCard | Choices$ Creature.TargetedPlayerCtrl | Mandatory$ True | "
              "Amount$ X | SubAbility$ DBReturn\n"
              "SVar:DBReturn:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Battlefield | Destination$ Hand\n"
              "SVar:X:TargetedPlayer$CreaturesInPlay/HalfUp\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Deliver", "Test Rebuttal", "Test Party"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Ogre", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_367ChooseCardFormsP1Test : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }
};

/// The prompt request the responder gets (with options), or the stripped copy the others get.
Event_PromptRequest requestOf(const GameEventStorage &ges, bool others = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == others) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

/// Why the resolve was refused, or an empty string.
QString refusalOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
            return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    return {};
}

Response::ResponseCode
answerMany(Server_Player *player, unsigned promptId, const QList<int> &options, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(promptId);
    for (int option : options) {
        cmd.add_option(option);
    }
    ResponseContainer rc(0);
    return player->cmdPromptResponse(cmd, rc, ges);
}

Response::ResponseCode answer(Server_Player *player, unsigned promptId, int option, GameEventStorage &ges)
{
    return answerMany(player, promptId, option >= 0 ? QList<int>{option} : QList<int>{}, ges);
}

// Deliver Unto Evil: the opponent the caster chose picks two of the three targeted graveyard cards.
TEST_F(T8_367ChooseCardFormsP1Test, AChosenOpponentPicksTwoOfTheTargetedGraveyardCards)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    for (int i = 0; i < 3; ++i) {
        put(p, "Test Bear", ZoneNames::GRAVE);
    }
    Server_Card *spell = put(p, "Test Deliver", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    for (Server_Card *card : QList<Server_Card *>(zone(p, ZoneNames::GRAVE)->getCards())) {
        ASSERT_EQ(arrow(p, spell, card), Response::RespOk);
    }
    GameEventStorage ask;
    ASSERT_EQ(resolve(p, spell, ask), Response::RespOk) << refusalOf(ask).toStdString();
    const Event_PromptRequest pickPlayer = requestOf(ask);
    ASSERT_TRUE(pickPlayer.has_prompt()) << "the caster chooses an opponent";
    ASSERT_EQ(pickPlayer.prompt().responder_player_id(), p->getPlayerId());
    GameEventStorage chosen;
    ASSERT_EQ(answer(p, pickPlayer.prompt().prompt_id(), 0, chosen), Response::RespOk)
        << "error: " << refusalOf(chosen).toStdString();
    const Event_PromptRequest pickCards = requestOf(chosen);
    ASSERT_TRUE(pickCards.has_prompt()) << "the chosen opponent picks from the targeted graveyard cards";
    EXPECT_EQ(pickCards.prompt().responder_player_id(), opponent->getPlayerId());
    EXPECT_EQ(pickCards.prompt().options_size(), 3);
    EXPECT_EQ(pickCards.prompt().min(), 2);
    EXPECT_EQ(pickCards.prompt().max(), 2);
    GameEventStorage done;
    ASSERT_EQ(answerMany(opponent, pickCards.prompt().prompt_id(), {0, 1}, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), 3) << "the targeted cards return to hand";
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1) << "the resolved spell";
}

// Grenzo's Rebuttal: each player picks a creature of the player to their left. A has two bears, B and C one each:
// only C has a real choice, between A's two bears.
TEST_F(T8_367ChooseCardFormsP1Test, EachChooserPicksFromThePlayerOnTheirLeft)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[2], "Test Bear");
    Server_Card *spell = put(players[0], "Test Rebuttal", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk) << refusalOf(ask).toStdString();
    const Event_PromptRequest pick = requestOf(ask);
    ASSERT_TRUE(pick.has_prompt()) << "the last chooser picks among the left player's two bears";
    EXPECT_EQ(pick.prompt().responder_player_id(), players[2]->getPlayerId());
    EXPECT_EQ(pick.prompt().options_size(), 2) << "C sees A's bears, not their own single one";
    GameEventStorage done;
    ASSERT_EQ(answer(players[2], pick.prompt().prompt_id(), 0, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "one of A's bears was destroyed";
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 0);
}

// Split the Party: the caster picks half (rounded up) of the targeted player's creatures.
TEST_F(T8_367ChooseCardFormsP1Test, TheAmountIsHalfTheCreaturesTheTargetedPlayerControls)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *target = players[1];
    for (int i = 0; i < 3; ++i) {
        put(target, "Test Bear");
    }
    const int targetHandBefore = zone(target, ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(p, "Test Party", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(p, spell, target), Response::RespOk);
    GameEventStorage ask;
    ASSERT_EQ(resolve(p, spell, ask), Response::RespOk) << refusalOf(ask).toStdString();
    const Event_PromptRequest pick = requestOf(ask);
    ASSERT_TRUE(pick.has_prompt()) << "the caster picks from the targeted player's creatures";
    EXPECT_EQ(pick.prompt().responder_player_id(), p->getPlayerId());
    EXPECT_EQ(pick.prompt().options_size(), 3);
    EXPECT_EQ(pick.prompt().min(), 2) << "half of three, rounded up";
    EXPECT_EQ(pick.prompt().max(), 2);
    GameEventStorage done;
    ASSERT_EQ(answerMany(p, pick.prompt().prompt_id(), {0, 1}, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    EXPECT_EQ(zone(target, ZoneNames::TABLE)->getCards().size(), 1) << "two of the three were returned";
    EXPECT_EQ(zone(target, ZoneNames::HAND)->getCards().size(), targetHandBefore + 2) << "to their owner's hand";
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(p, undone), Response::RespOk);
    EXPECT_EQ(zone(target, ZoneNames::TABLE)->getCards().size(), 3) << "the whole resolve is undone";
    EXPECT_EQ(zone(target, ZoneNames::HAND)->getCards().size(), targetHandBefore);
}

} // namespace
