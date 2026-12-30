/** @file castable_reason_test.cpp
 *  @brief CASTABLE-REASON: ServerInfo_PlayPermission.reason for cards the controller may cast from exile and the
 *         graveyard right now (impulse, foretell, adventure, plot, flashback, escape), and none when they may not.
 *         Warp is not tracked by the server, so it is not listed.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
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
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"plain", "Name:Plain Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"foreteller", "Name:Fore Bear\nManaCost:3\nTypes:Creature Bear\nPT:2/2\nK:Foretell:1\n"},
    {"plotter", "Name:Plot Bear\nManaCost:3\nTypes:Creature Bear\nPT:2/2\nK:Plot:1\n"},
    {"flasher", "Name:Flash Bear\nManaCost:3\nTypes:Creature Bear\nPT:2/2\nK:Flashback:1 R\n"},
    {"escaper", "Name:Escape Bear\nManaCost:3\nTypes:Creature Bear\nPT:2/2\n"
                "K:Escape:R ExileFromGrave<2/Card.Other>\n"},
    {"retracer", "Name:Retrace Bear\nManaCost:R\nTypes:Instant\nK:Retrace\n"},
    {"jumper", "Name:Jump Bear\nManaCost:R\nTypes:Sorcery\nK:Jump-start\n"},
    {"harmonizer", "Name:Harmonize Bear\nManaCost:3 G\nTypes:Sorcery\nK:Harmonize:3 G\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Plain Bear", "Plain Bear", "Plain Bear", "Fore Bear", "Plot Bear", "Flash Bear",
                             "Escape Bear", "Retrace Bear", "Jump Bear", "Harmonize Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Forest", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Plain Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CastableReasonTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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

    /// Moves the first card called @p name between zones outside any command; returns the moved card.
    Server_Card *place(Server_Player *player, const QString &name, const char *fromZone, const char *toZone)
    {
        const QList<Server_Card *> cards = zone(player, fromZone)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            Server_Card *card = cards[index];
            if (card->getName() == name) {
                const QList<Server_Card *> before = zone(player, toZone)->getCards();
                CardToMove cm;
                cm.set_card_id(QString(fromZone) == ZoneNames::DECK ? index : card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, fromZone), {&cm}, zone(player, toZone), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(player, toZone)->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << fromZone;
        return nullptr;
    }

    void nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    void mainPhase(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(3);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    Server_Player *activePlayer()
    {
        return players[game->getActivePlayer()];
    }

    /// The reason listed for @p card in the play_state its player sends, or 0 when it is not listed.
    int reasonOf(Server_Player *player, const Server_Card *card, const char *zoneName)
    {
        ServerInfo_PlayerProperties props;
        player->getProperties(props, false);
        for (const auto &p : props.play_state().permissions()) {
            if (p.zone() == zoneName && p.card_id() == card->getId() && p.card_player_id() == player->getPlayerId()) {
                EXPECT_TRUE(p.has_reason());
                return p.reason();
            }
        }
        return 0;
    }
};

TEST_F(CastableReasonTest, ImpulseGrantIsListedWhileItLastsAndGoneAfterTheTurn)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *card = place(p, "Plain Bear", ZoneNames::DECK, ZoneNames::EXILE);
    serverrules::PlayPermission g;
    g.playerId = p->getPlayerId();
    g.cardPlayerId = p->getPlayerId();
    g.zone = ZoneNames::EXILE;
    g.cardId = card->getId();
    g.sourcePlayerId = p->getPlayerId();
    g.duration = serverrules::PlayDuration::ThisTurn;
    g.reason = serverrules::PlayReason::Impulse;
    g.epoch = game->getTurnHistoryEpoch();
    game->getPlayBook().add(g);
    EXPECT_EQ(reasonOf(p, card, ZoneNames::EXILE), ServerInfo_PlayPermission::IMPULSE);
    // The opponent's list never has it.
    EXPECT_EQ(reasonOf(players[1 - p->getPlayerId()], card, ZoneNames::EXILE), 0);
    nextTurn(p);
    EXPECT_EQ(reasonOf(p, card, ZoneNames::EXILE), 0);
}

TEST_F(CastableReasonTest, ForetoldCardIsCastableOnlyOnALaterTurn)
{
    startGame();
    nextTurn(activePlayer());
    nextTurn(activePlayer());
    Server_Player *p = activePlayer();
    Server_Card *card = place(p, "Fore Bear", ZoneNames::DECK, ZoneNames::EXILE);
    card->setForetoldEpoch(game->getTurnEpoch());
    EXPECT_EQ(reasonOf(p, card, ZoneNames::EXILE), 0); // the turn it was foretold
    card->setForetoldEpoch(game->getTurnEpoch() - 1);
    EXPECT_EQ(reasonOf(p, card, ZoneNames::EXILE), ServerInfo_PlayPermission::FORETELL);
    Server_Card *plain = place(p, "Plain Bear", ZoneNames::DECK, ZoneNames::EXILE);
    plain->setForetoldEpoch(game->getTurnEpoch() - 1); // no foretell cost: nothing to cast it for
    EXPECT_EQ(reasonOf(p, plain, ZoneNames::EXILE), 0);
}

TEST_F(CastableReasonTest, CardOnAnAdventureIsListedAndAPlainExiledCardIsNot)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *adventure = place(p, "Plain Bear", ZoneNames::DECK, ZoneNames::EXILE);
    adventure->setAnnotation(QStringLiteral("On an adventure"));
    Server_Card *plain = place(p, "Plain Bear", ZoneNames::DECK, ZoneNames::EXILE);
    EXPECT_EQ(reasonOf(p, adventure, ZoneNames::EXILE), ServerInfo_PlayPermission::ADVENTURE);
    EXPECT_EQ(reasonOf(p, plain, ZoneNames::EXILE), 0);
}

TEST_F(CastableReasonTest, PlottedCardNeedsALaterTurnAndAnEmptyMainPhase)
{
    startGame();
    nextTurn(activePlayer());
    nextTurn(activePlayer());
    Server_Player *p = activePlayer();
    Server_Card *card = place(p, "Plot Bear", ZoneNames::DECK, ZoneNames::EXILE);
    card->setPlottedEpoch(game->getTurnEpoch());
    mainPhase(p);
    EXPECT_EQ(reasonOf(p, card, ZoneNames::EXILE), 0); // plotted this turn
    card->setPlottedEpoch(game->getTurnEpoch() - 1);
    EXPECT_EQ(reasonOf(p, card, ZoneNames::EXILE), ServerInfo_PlayPermission::PLOT);
    GameCommand command;
    command.MutableExtension(Command_SetActivePhase::ext)->set_phase(0);
    GameEventStorage ges;
    ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(reasonOf(p, card, ZoneNames::EXILE), 0); // not a main phase
}

TEST_F(CastableReasonTest, FlashbackCardInTheGraveyardIsListedForItsOwnerOnly)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *flash = place(p, "Flash Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *plain = place(p, "Plain Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_EQ(reasonOf(p, flash, ZoneNames::GRAVE), ServerInfo_PlayPermission::FLASHBACK);
    EXPECT_EQ(reasonOf(p, plain, ZoneNames::GRAVE), 0);
    EXPECT_EQ(reasonOf(other, flash, ZoneNames::GRAVE), 0);
    place(p, "Flash Bear", ZoneNames::GRAVE, ZoneNames::EXILE); // it left the graveyard
    EXPECT_EQ(reasonOf(p, flash, ZoneNames::GRAVE), 0);
}

TEST_F(CastableReasonTest, EscapeNeedsEnoughOtherCardsInTheGraveyard)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *escape = place(p, "Escape Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    place(p, "Plain Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_EQ(reasonOf(p, escape, ZoneNames::GRAVE), 0); // one other card, two to exile
    place(p, "Plain Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_EQ(reasonOf(p, escape, ZoneNames::GRAVE), ServerInfo_PlayPermission::ESCAPE);
}

TEST_F(CastableReasonTest, RetraceIsListedWhetherOrNotALandIsInHandForEveryPlayer)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *retrace = place(p, "Retrace Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_EQ(reasonOf(p, retrace, ZoneNames::GRAVE), ServerInfo_PlayPermission::RETRACE);
    // The opponent's own list never names the owner's card.
    EXPECT_EQ(reasonOf(other, retrace, ZoneNames::GRAVE), 0);
    ServerInfo_PlayerProperties propsBefore;
    p->getProperties(propsBefore, false);
    ServerInfo_PlayerProperties otherBefore;
    other->getProperties(otherBefore, false);
    // The play_state broadcast for the owner (which every player receives) must not change when the owner draws a land.
    place(p, "Forest", ZoneNames::DECK, ZoneNames::HAND);
    EXPECT_EQ(reasonOf(p, retrace, ZoneNames::GRAVE), ServerInfo_PlayPermission::RETRACE);
    EXPECT_EQ(reasonOf(other, retrace, ZoneNames::GRAVE), 0);
    ServerInfo_PlayerProperties propsAfter;
    p->getProperties(propsAfter, false);
    ServerInfo_PlayerProperties otherAfter;
    other->getProperties(otherAfter, false);
    EXPECT_EQ(propsBefore.play_state().SerializeAsString(), propsAfter.play_state().SerializeAsString());
    EXPECT_EQ(otherBefore.play_state().SerializeAsString(), otherAfter.play_state().SerializeAsString());
}

TEST_F(CastableReasonTest, JumpStartAndHarmonizeAreListedInTheGraveyard)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *jump = place(p, "Jump Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *harmonize = place(p, "Harmonize Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    // Jump-start needs a card to discard: not offered with an empty hand, offered once one is in hand.
    EXPECT_EQ(reasonOf(p, jump, ZoneNames::GRAVE), 0);
    place(p, "Plain Bear", ZoneNames::DECK, ZoneNames::HAND);
    EXPECT_EQ(reasonOf(p, jump, ZoneNames::GRAVE), ServerInfo_PlayPermission::JUMP_START);
    EXPECT_EQ(reasonOf(p, harmonize, ZoneNames::GRAVE), ServerInfo_PlayPermission::HARMONIZE);
}

} // namespace
