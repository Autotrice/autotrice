/** @file fix_4374_move_intent_test.cpp
 *  @brief #4374: special actions and commander casts come from an explicit move intent, not from the shape of a zone
 *         move. Tevesh Szat's ChangeZoneAll from the command zone charges no tax, an opponent putting a commander onto
 *         their battlefield charges no tax, a Play effect's cast does tax, and onCardBeingMoved spends no mana or tax.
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

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"recall", "Name:Test Recall\nManaCost:2 W\nTypes:Sorcery\n"
               "A:SP$ ChangeZoneAll | ChangeType$ Card.IsCommander | Origin$ Command | Destination$ Battlefield\n"},
    {"steal", "Name:Test Steal Commander\nManaCost:2 U\nTypes:Sorcery\n"
              "A:SP$ ChangeZoneAll | ChangeType$ Card.IsCommander | Origin$ Command | Destination$ Battlefield | "
              "GainControl$ True\n"},
    {"playcommander", "Name:Test Play Commander\nManaCost:2 R\nTypes:Sorcery\n"
                      "A:SP$ Play | Valid$ Card.IsCommander+YouOwn | ValidZone$ Command | ValidSA$ Spell | "
                      "WithoutManaCost$ True\n"},
    {"devourer", "Name:Test Devourer\nManaCost:1 B\nTypes:Creature Demon\nPT:0/3\n"
                 "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn+withoutForetell | AffectedZone$ Hand | "
                 "AddKeyword$ Foretell | Description$ Each nonland card in your hand without foretell has "
                 "foretell.\n"},
    {"plainthree", "Name:Test Plain Three\nManaCost:3 G\nTypes:Sorcery\n"
                   "A:SP$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"plotter", "Name:Test Plotter\nManaCost:3 R\nTypes:Creature Bird\nPT:1/2\nK:Plot:1 R\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Recall", "Test Steal Commander", "Test Play Commander", "Test Devourer",
                             "Test Plain Three", "Test Plotter"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Test Plain Three", "side");
    deck.addCard("Test Bear", "side");
    return deck.writeToString_Native().toStdString();
}

class MoveIntentTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
                          .commanderRules = true,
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
        game->setActivePlayer(0);
        game->setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *toZone)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *to = zone(player, toZone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // hidden zones address cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int taxOf(Server_Player *player, const Server_Card *commander)
    {
        const int id = player->getCommanderTaxCounterId(commander);
        const Server_Counter *counter = player->getCounters().value(id, nullptr);
        return counter ? counter->getCount() : -1;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *spell, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// A real commander for @p player: moves a creature into their own command zone so it is designated.
    static Server_Card *commanderInCommandZone(Server_Player *player)
    {
        return put(player, QStringLiteral("Test Bear"), ZoneNames::COMMAND);
    }
};

} // namespace

// #3606 / Tevesh Szat: ChangeZoneAll moves every commander from the command zone onto the battlefield without casting
// them, so neither commander's tax moves. Undoing it still leaves the tax at 0.
TEST_F(MoveIntentTest, ChangeZoneAllFromCommandZoneChargesNoTax)
{
    startGame();
    Server_Card *own = commanderInCommandZone(players[0]);
    Server_Card *theirs = commanderInCommandZone(players[1]);
    ASSERT_NE(own, nullptr);
    ASSERT_NE(theirs, nullptr);
    ASSERT_TRUE(own->isCommander());
    ASSERT_TRUE(theirs->isCommander());
    ASSERT_EQ(taxOf(players[0], own), 0);
    ASSERT_EQ(taxOf(players[1], theirs), 0);

    Server_Card *spell = put(players[0], QStringLiteral("Test Recall"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::COMMAND)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::COMMAND)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(taxOf(players[0], own), 0);
    EXPECT_EQ(taxOf(players[1], theirs), 0);

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(taxOf(players[0], own), 0);
    EXPECT_EQ(taxOf(players[1], theirs), 0);
}

// Another player moves your commander from your command zone onto their battlefield under their control: not a cast,
// so your commander's tax does not move.
TEST_F(MoveIntentTest, OpponentPutsCommanderOntoTheirBattlefieldWithoutTax)
{
    startGame();
    Server_Card *commander = commanderInCommandZone(players[0]);
    ASSERT_NE(commander, nullptr);
    ASSERT_EQ(zone(players[1], ZoneNames::COMMAND)->getCards().size(), 0);

    Server_Card *spell = put(players[1], QStringLiteral("Test Steal Commander"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::COMMAND)->getCards().size(), 0);
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().first(), commander);
    EXPECT_EQ(taxOf(players[0], commander), 0);
}

// Clients that do not send a cast intent yet (the web client) cast a commander by moving it from the command zone onto
// the stack. Keep charging the commander tax for that legacy cast shape until every client sends INTENT_CAST.
TEST_F(MoveIntentTest, LegacyCommandZoneToStackWithoutIntentStillChargesTax)
{
    startGame();
    Server_Card *commander = commanderInCommandZone(players[0]);
    ASSERT_NE(commander, nullptr);
    ASSERT_EQ(taxOf(players[0], commander), 0);

    auto plainMove = [this](Server_Card *card, const char *from, const char *to) {
        Command_MoveCard cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(from);
        cmd.set_target_player_id(players[0]->getPlayerId());
        cmd.set_target_zone(to);
        cmd.set_x(-1);
        cmd.set_y(0);
        cmd.mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdMoveCard(cmd, rc, ges), Response::RespOk);
    };

    plainMove(commander, ZoneNames::COMMAND, ZoneNames::STACK);
    EXPECT_EQ(taxOf(players[0], commander), 2);
    EXPECT_EQ(commander->getCastTaxOwed(), 0);

    plainMove(commander, ZoneNames::STACK, ZoneNames::COMMAND);
    plainMove(commander, ZoneNames::COMMAND, ZoneNames::STACK);
    EXPECT_EQ(commander->getCastTaxOwed(), 2) << "the second legacy cast is priced with the tax";
    EXPECT_EQ(taxOf(players[0], commander), 4);
}

// With "play to stack" off the desktop client plays a commander from the command zone straight to the battlefield
// with an explicit cast intent; the tax still goes up.
TEST_F(MoveIntentTest, ExplicitCastToBattlefieldChargesTax)
{
    startGame();
    Server_Card *commander = commanderInCommandZone(players[0]);
    ASSERT_NE(commander, nullptr);

    Command_MoveCard cmd;
    cmd.set_start_player_id(players[0]->getPlayerId());
    cmd.set_start_zone(ZoneNames::COMMAND);
    cmd.set_target_player_id(players[0]->getPlayerId());
    cmd.set_target_zone(ZoneNames::TABLE);
    cmd.set_x(0);
    cmd.set_y(0);
    cmd.set_intent(Command_MoveCard::INTENT_CAST);
    cmd.mutable_cards_to_move()->add_card()->set_card_id(commander->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdMoveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(commander->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(taxOf(players[0], commander), 2);
}

// A Play effect that casts the commander from the command zone is a real cast, so its tax goes up by 2.
TEST_F(MoveIntentTest, PlayEffectCastingCommanderFromCommandZoneChargesTax)
{
    startGame();
    Server_Card *commander = commanderInCommandZone(players[0]);
    ASSERT_NE(commander, nullptr);
    ASSERT_EQ(taxOf(players[0], commander), 0);

    Server_Card *spell = put(players[0], QStringLiteral("Test Play Commander"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::COMMAND)->getCards().size(), 0);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(commander))
        << "the Play effect put the commander spell on the stack";
    EXPECT_EQ(taxOf(players[0], commander), Server_Player::COMMANDER_TAX_PER_CAST);
}

// Dream Devourer grants Foretell to nonland cards in hand. A plain face-down move is still not foretold, but the
// player is told about the granted Foretell so they can use the Foretell action.
TEST_F(MoveIntentTest, GrantedForetellIsNoticedOnAPlainMove)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Devourer"), ZoneNames::TABLE), nullptr);
    Server_Card *card = put(players[0], QStringLiteral("Test Plain Three"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Command_MoveCard cmd; // no explicit intent
    cmd.set_start_player_id(players[0]->getPlayerId());
    cmd.set_start_zone(ZoneNames::HAND);
    cmd.set_target_player_id(players[0]->getPlayerId());
    cmd.set_target_zone(ZoneNames::EXILE);
    cmd.set_x(0);
    cmd.set_y(0);
    auto *moved = cmd.mutable_cards_to_move()->add_card();
    moved->set_card_id(card->getId());
    moved->set_face_down(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdMoveCard(cmd, rc, ges), Response::RespOk);
    Server_Card *exiled = zone(players[0], ZoneNames::EXILE)->getCards().last();
    ASSERT_NE(exiled, nullptr);
    EXPECT_TRUE(exiled->getFaceDown());
    EXPECT_EQ(exiled->getForetoldEpoch(), -1);
    bool told = false;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED &&
            QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason())
                .contains(QStringLiteral("Foretell"))) {
            told = true;
        }
    }
    EXPECT_TRUE(told) << "the plain-move notice names the granted Foretell";
}

/// Sends a one-card move with @p intent and returns the response, collecting events in @p ges.
static Response::ResponseCode sendIntentMove(Server_Player *player,
                                             Server_CardZone *from,
                                             Server_CardZone *to,
                                             int cardId,
                                             Command_MoveCard::Intent intent,
                                             GameEventStorage &ges,
                                             bool faceDown = false)
{
    Command_MoveCard cmd;
    cmd.set_start_player_id(player->getPlayerId());
    cmd.set_start_zone(from->getName().toStdString());
    cmd.set_target_player_id(player->getPlayerId());
    cmd.set_target_zone(to->getName().toStdString());
    cmd.set_x(0);
    cmd.set_y(0);
    cmd.set_intent(intent);
    auto *move = cmd.mutable_cards_to_move()->add_card();
    move->set_card_id(cardId);
    if (faceDown) {
        move->set_face_down(true);
    }
    ResponseContainer rc(0);
    return player->cmdMoveCard(cmd, rc, ges);
}

static bool hasRefusal(const GameEventStorage &ges, const QString &word)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED &&
            QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()).contains(word)) {
            return true;
        }
    }
    return false;
}

// A plot request naming another player's hand must not answer with a notice naming or identifying the card at that
// position: one command per position must not read the whole hand.
TEST_F(MoveIntentTest, PlotIntentOnOpponentHandIsRefusedWithoutNamingTheCard)
{
    startGame();
    Server_Card *card = put(players[1], QStringLiteral("Test Plotter"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_CardZone *hand = zone(players[1], ZoneNames::HAND);
    const int position = int(hand->getCards().indexOf(card));
    ASSERT_GE(position, 0);

    Command_MoveCard cmd;
    cmd.set_start_player_id(players[1]->getPlayerId());
    cmd.set_start_zone(ZoneNames::HAND);
    cmd.set_target_player_id(players[0]->getPlayerId());
    cmd.set_target_zone(ZoneNames::EXILE);
    cmd.set_x(0);
    cmd.set_y(0);
    cmd.set_intent(Command_MoveCard::INTENT_PLOT);
    cmd.mutable_cards_to_move()->add_card()->set_card_id(position);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdMoveCard(cmd, rc, ges), Response::RespContextError);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_TRUE(ges.getGameEventList().isEmpty())
        << "refusing another player's zone move must not name or confirm the card at that position";
}

// A plot request for a card that has no plot cost is refused before the move: the card stays in hand and the player is
// told why.
TEST_F(MoveIntentTest, PlotNonPlotCardIsRefusedBeforeMoving)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_NE(sendIntentMove(players[0], zone(players[0], ZoneNames::HAND), zone(players[0], ZoneNames::EXILE),
                             card->getId(), Command_MoveCard::INTENT_PLOT, ges),
              Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_FALSE(card->isPlotted());
    EXPECT_TRUE(hasRefusal(ges, QStringLiteral("plot")));
}

// Plotting the top card of the library without a PlotZone static is refused before the move: the top card stays there.
TEST_F(MoveIntentTest, PlotTopCardWithoutPlotZoneIsRefusedBeforeMoving)
{
    startGame();
    Server_Card *top = zone(players[0], ZoneNames::DECK)->getCards().first();
    ASSERT_NE(top, nullptr);
    GameEventStorage ges;
    EXPECT_NE(sendIntentMove(players[0], zone(players[0], ZoneNames::DECK), zone(players[0], ZoneNames::EXILE), 0,
                             Command_MoveCard::INTENT_PLOT, ges),
              Response::RespOk);
    EXPECT_EQ(top->getZone()->getName(), QString(ZoneNames::DECK));
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first(), top);
    EXPECT_FALSE(top->isPlotted());
    EXPECT_TRUE(hasRefusal(ges, QStringLiteral("plot")));
    int refusalNotices = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            ++refusalNotices;
            EXPECT_TRUE(notice.card_name().empty()) << notice.card_name();
            EXPECT_FALSE(notice.has_card_id());
            EXPECT_FALSE(QString::fromStdString(notice.reason()).contains(top->getName()));
        }
    }
    EXPECT_GT(refusalNotices, 0);
}

// A real Plot card outside the main phase is refused before the move instead of being exiled unplotted.
TEST_F(MoveIntentTest, PlotOutsideMainPhaseIsRefusedBeforeMoving)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Plotter"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    game->setActivePhase(5);
    GameEventStorage ges;
    EXPECT_NE(sendIntentMove(players[0], zone(players[0], ZoneNames::HAND), zone(players[0], ZoneNames::EXILE),
                             card->getId(), Command_MoveCard::INTENT_PLOT, ges),
              Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_FALSE(card->isPlotted());
    EXPECT_TRUE(hasRefusal(ges, QStringLiteral("plot")));
}

// Foretell on a card that has no foretell cost (a land) is refused before the move.
TEST_F(MoveIntentTest, ForetellLandIsRefusedBeforeMoving)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Forest"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_NE(sendIntentMove(players[0], zone(players[0], ZoneNames::HAND), zone(players[0], ZoneNames::EXILE),
                             card->getId(), Command_MoveCard::INTENT_FORETELL, ges, /*faceDown=*/true),
              Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_FALSE(card->getFaceDown());
    EXPECT_EQ(card->getForetoldEpoch(), -1);
    EXPECT_TRUE(hasRefusal(ges, QStringLiteral("foretell")));
}

// Put companion into hand on a sideboard card without Companion is refused before the move.
TEST_F(MoveIntentTest, CompanionWithoutKeywordIsRefusedBeforeMoving)
{
    startGame();
    Server_CardZone *sideboard = zone(players[0], ZoneNames::SIDEBOARD);
    ASSERT_NE(sideboard, nullptr);
    Server_Card *card = sideboard->getCards().first();
    ASSERT_NE(card, nullptr);
    const int index = int(sideboard->getCards().indexOf(card));
    GameEventStorage ges;
    EXPECT_NE(sendIntentMove(players[0], sideboard, zone(players[0], ZoneNames::HAND), index,
                             Command_MoveCard::INTENT_COMPANION, ges),
              Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::SIDEBOARD));
    EXPECT_TRUE(hasRefusal(ges, QStringLiteral("companion")));
}

// onCardBeingMoved itself no longer pays a special action's cost or changes commander tax: those live in explicit
// intent handling. Scan its body so a future edit can't quietly add a guess back.
TEST_F(MoveIntentTest, OnCardBeingMovedDoesNotSpendManaOrChangeTaxOnItsOwn)
{
    QFile file(QStringLiteral(COCKATRICE_SOURCE_DIR "/libcockatrice_network/libcockatrice/network/server/remote/game/"
                                                    "server_player.cpp"));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << file.fileName().toStdString();
    const QString source = QString::fromUtf8(file.readAll());
    const int start = source.indexOf(QStringLiteral("void Server_Player::onCardBeingMoved("));
    ASSERT_GE(start, 0);
    const int end = source.indexOf(QStringLiteral("\nvoid Server_Player::"), start + 1);
    ASSERT_GT(end, start);
    const QString body = source.mid(start, end - start);
    for (const char *forbidden :
         {"CostPayer", "recordManaAction", "setCounterValue", "COMMANDER_TAX_PER_CAST", "commanderMoveIsNotACast",
          "serverIsMovingCards", "setForetoldEpoch", "setPlotted("}) {
        EXPECT_FALSE(body.contains(QLatin1String(forbidden))) << "onCardBeingMoved must not use " << forbidden;
    }
}
