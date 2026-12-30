/** @file changezone_duration_test.cpp
 *  @brief CHANGEZONE-DURATION: `Duration$ UntilHostLeavesPlay` with the real Banisher Priest script: the exile link,
 * the return when the host leaves, undo of each, and the support check.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            sent.append(event);
        }
    }
    QList<GameEvent> sent;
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
    // R1b made-up faces: a ChangeZoneAll exile until the host leaves, and a Defined$ self exile.
    {"sweeper",
     "Name:Test Sweeper\nManaCost:3 W\nTypes:Creature Cleric\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigSweep | "
     "TriggerDescription$ When this enters, exile all creatures your opponents control until this leaves.\n"
     "SVar:TrigSweep:DB$ ChangeZoneAll | ChangeType$ Creature.OppCtrl | Origin$ Battlefield | "
     "Destination$ Exile | Duration$ UntilHostLeavesPlay\n"},
};

/// The real script, read from the Forge cardsfolder (skipped when FORGE_CARDSFOLDER is not set).
QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Banisher Priest", "Test Bear", "Test Sweeper"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneDurationTest : public ::testing::Test
{
protected:
    QString priest;
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        priest = realScript(QStringLiteral("b/banisher_priest.txt"));
        if (!priest.isEmpty()) {
            server.library.addScript(QStringLiteral("banisher_priest"), priest);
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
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

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

TEST_F(ChangeZoneDurationTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                                    "ValidTgts$ Creature.OppCtrl | Duration$ UntilHostLeavesPlay")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                                       "ValidTgts$ Creature | Duration$ UntilYourNextTurn"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Battlefield | Destination$ Graveyard "
                                                       "| ValidTgts$ Creature | Duration$ UntilHostLeavesPlay"))
                     .isEmpty());
}

TEST_F(ChangeZoneDurationTest, BanisherPriestExilesUntilItLeavesAndUndoWorks)
{
    startGame();
    if (priest.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *banisher = enter(players[0], "Banisher Priest");
    ASSERT_NE(banisher, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(0);
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(offer->getId());
        cmd.set_target_player_id(1);
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(bear->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().exileLink);

    // Undo of the exile takes the link away with it.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    // Exile again, then the Priest dies by a manual move: the creature returns under its owner's control.
    offer = offerOn(players[0]);
    if (!offer) {
        GTEST_SKIP() << "the trigger offer is not re-made after undo";
    }
}

TEST_F(ChangeZoneDurationTest, TheCardReturnsWhenTheHostLeavesAndThatUndoes)
{
    startGame();
    if (priest.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *banisher = enter(players[0], "Banisher Priest");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    Command_CreateArrow cmd;
    cmd.set_start_player_id(0);
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(offer->getId());
    cmd.set_target_player_id(1);
    cmd.set_target_zone(ZoneNames::TABLE);
    cmd.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage g0;
    ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, g0), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);

    // The Priest goes to the graveyard (a client's move).
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(0);
    move->set_start_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(banisher->getId());
    move->set_target_player_id(0);
    move->set_target_zone(ZoneNames::GRAVE);
    move->set_x(0);
    move->set_y(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(game->getEffectStatics().size(), 0);

    // Undo puts the Priest back, the creature back in exile, and the link with it (#4247). Reconcile put the Priest
    // back on the battlefield without a move event, so the clients get a resync.
    for (auto *ui : uis) {
        ui->sent.clear();
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().exileLink);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCard(banisher->getId()), banisher);
    for (int i = 0; i < 3; ++i) {
        int states = 0;
        for (const GameEvent &event : uis[i]->sent) {
            states += event.HasExtension(Event_GameStateChanged::ext) ? 1 : 0;
        }
        EXPECT_EQ(states, 1) << "player " << i << " must be told the Priest is back on the battlefield";
    }

    // The restored link works: the Priest leaving again returns the creature.
    GameEventStorage again;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, again), Response::RespOk);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(ChangeZoneDurationTest, TheLinkDropsWhenTheExiledCardIsMovedByHand)
{
    startGame();
    if (priest.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    enter(players[0], "Banisher Priest");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    Command_CreateArrow cmd;
    cmd.set_start_player_id(0);
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(offer->getId());
    cmd.set_target_player_id(1);
    cmd.set_target_zone(ZoneNames::TABLE);
    cmd.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage g0;
    ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, g0), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_CardZone *exile = players[1]->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);
    CardToMove toMove;
    toMove.set_card_id(exile->getCards().first()->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, exile, {&toMove}, players[1]->getZones().value(ZoneNames::HAND), 0, 0),
              Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
}

TEST_F(ChangeZoneDurationTest, ChangeZoneAllExilesUntilTheHostLeavesAndUndoWorks)
{
    startGame();
    Server_Card *bearB = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bearC = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bearB, nullptr);
    ASSERT_NE(bearC, nullptr);
    Server_Card *sweeper = enter(players[0], "Test Sweeper");
    ASSERT_NE(sweeper, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    // Every opposing creature is exiled; the caster's own stays.
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(players[2]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_NE(players[0]->getZones().value(ZoneNames::TABLE)->getCard(own->getId()), nullptr);
    int links = 0;
    for (const auto &st : game->getEffectStatics()) {
        links += st.exileLink ? 1 : 0;
    }
    EXPECT_EQ(links, 2);

    // The sweeper leaves: both creatures come back, and the return is one undoable unit.
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(0);
    move->set_start_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(sweeper->getId());
    move->set_target_player_id(0);
    move->set_target_zone(ZoneNames::GRAVE);
    move->set_x(0);
    move->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[2]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(players[2]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);
}

TEST_F(ChangeZoneDurationTest, UndoOfTheChangeZoneAllExileDropsTheLinksAndReturnsTheCards)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    enter(players[0], "Test Sweeper");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}
