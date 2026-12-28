/** @file t8_368_card_valued_references_choosecard_forms_p2_test.cpp
 *  @brief T8-368 (part 2): ChooseCard pools the server reads: a hand offered to its own chooser and a random pick
 *         from any library. Uses made-up scripts only.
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
    // Each player chooses a card in their own hand, then picks it into the graveyard.
    {"sharedhand", "Name:Test Shared Hand\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ ChooseCard | Defined$ Player | Choices$ Card | ChoiceZone$ Hand | Mandatory$ True | "
                   "SubAbility$ DBMove\n"
                   "SVar:DBMove:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Hand | Destination$ Graveyard\n"},
    // A random creature from an opponent's library, then into the caster's hand.
    {"clonerandom", "Name:Test Clone Random\nManaCost:1 U\nTypes:Sorcery\n"
                    "A:SP$ ChooseCard | Choices$ Creature.OppCtrl | ChoiceZone$ Library | AtRandom$ True | "
                    "SubAbility$ DBMove\n"
                    "SVar:DBMove:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Shared Hand", "Test Clone Random"}) {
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

class T8_368ChooseCardFormsP2Test : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    /// Moves the first @p name from the library to the hand, or returns one already there.
    static Server_Card *toHand(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, ZoneNames::HAND), 0, 0), Response::RespOk);
                return zone(player, ZoneNames::HAND)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

Response::ResponseCode answer(Server_Player *player, unsigned promptId, int option, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(promptId);
    if (option >= 0) {
        cmd.add_option(option);
    }
    ResponseContainer rc(0);
    return player->cmdPromptResponse(cmd, rc, ges);
}

// Each player chooses a card in their own hand: the hand offered is the one of the player answering.
TEST_F(T8_368ChooseCardFormsP2Test, EachChooserSeesOnlyTheirOwnHand)
{
    startGame();
    toHand(players[0], "Test Bear");
    toHand(players[0], "Test Ogre");
    toHand(players[1], "Test Bear");
    toHand(players[1], "Test Bear");
    toHand(players[1], "Test Ogre");
    Server_Card *spell = put(players[0], "Test Shared Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handA = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int handB = zone(players[1], ZoneNames::HAND)->getCards().size();
    ASSERT_GT(handA, 0);
    ASSERT_GT(handB, 0);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk) << refusalOf(ask).toStdString();
    const Event_PromptRequest first = requestOf(ask);
    ASSERT_TRUE(first.has_prompt()) << "the active player answers first";
    EXPECT_EQ(first.prompt().responder_player_id(), players[0]->getPlayerId());
    EXPECT_EQ(first.prompt().options_size(), handA);
    for (const auto &option : first.prompt().options()) {
        EXPECT_EQ(option.player_id(), players[0]->getPlayerId());
        EXPECT_EQ(option.zone_name(), ZoneNames::HAND);
    }
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], first.prompt().prompt_id(), 0, second), Response::RespOk)
        << "error: " << refusalOf(second).toStdString();
    const Event_PromptRequest next = requestOf(second);
    ASSERT_TRUE(next.has_prompt()) << "the other player is asked next";
    EXPECT_EQ(next.prompt().responder_player_id(), players[1]->getPlayerId());
    EXPECT_EQ(next.prompt().options_size(), handB);
    for (const auto &option : next.prompt().options()) {
        EXPECT_EQ(option.player_id(), players[1]->getPlayerId());
        EXPECT_EQ(option.zone_name(), ZoneNames::HAND);
    }
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], next.prompt().prompt_id(), 0, done), Response::RespOk)
        << "error: " << refusalOf(done).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2) << "the spell and A's pick";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1) << "B's pick";
    // the whole resolve undoes as one unit
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handA);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handB);
}

// A random creature from an opponent's library: the server reads every library the selector accepts.
TEST_F(T8_368ChooseCardFormsP2Test, ARandomPickReadsAnOpponentsLibrary)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Clone Random", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0) << "not from the caster's library";
    ASSERT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
    Server_Card *picked = zone(players[1], ZoneNames::EXILE)->getCards().first();
    EXPECT_TRUE(picked->getName() == QStringLiteral("Test Bear") || picked->getName() == QStringLiteral("Test Ogre"))
        << picked->getName().toStdString();
    // the pick and the move undo as one unit
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    ASSERT_NE(picked->getZone(), nullptr);
    EXPECT_EQ(picked->getZone()->getName(), ZoneNames::DECK) << "back in the opponent's library";
    EXPECT_EQ(picked->getZone()->getPlayer(), players[1]);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
}

} // namespace
