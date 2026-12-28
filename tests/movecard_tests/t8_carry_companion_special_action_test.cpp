/** @file t8_carry_companion_special_action_test.cpp
 *  @brief Companion (CR 702.139): paying {3} puts the sideboard companion into hand, at sorcery speed, once per game.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"plain", "Name:Test Plain Creature\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    {"comp", "Name:Test Companion\nManaCost:2 W\nTypes:Creature Bird\nPT:1/1\n"
             "K:Companion:YourStartingDeckContainsOnlyCreatures\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Plain Creature", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Mountain", "main");
    }
    deck.addCard("Test Companion", "side");
    deck.addCard("Test Plain Creature", "side");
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

/// The notices of @p type that @p forActor alone gets, or that the others get.
static QList<Event_GameLogNotice>
noticesFor(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type, bool forActor)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type &&
            item->getRecipients().testFlag(forActor ? GameEventStorageItem::SendToPrivate
                                                    : GameEventStorageItem::SendToOthers)) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ActivateAbilityTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class CompanionTest : public ActivateAbilityTest
{
protected:
    static void setPool(Server_Player *player, const char *name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String(name)) {
                ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no counter " << name;
    }

    void mainPhase()
    {
        game->setActivePlayer(0);
        game->setActivePhase(3);
    }

    Server_Card *sideCard(const QString &name)
    {
        for (Server_Card *card : zone(players[0], ZoneNames::SIDEBOARD)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Moves a sideboard card to hand with the explicit companion intent, as the action does.
    void toHand(const QString &name, GameEventStorage &ges, bool companionAction = true, bool expectRefused = false)
    {
        Server_Card *card = sideCard(name);
        ASSERT_NE(card, nullptr);
        Command_MoveCard cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::SIDEBOARD);
        cmd.set_target_player_id(players[0]->getPlayerId());
        cmd.set_target_zone(ZoneNames::HAND);
        cmd.set_x(0);
        cmd.set_y(0);
        if (companionAction) {
            cmd.set_intent(Command_MoveCard::INTENT_COMPANION);
        }
        cmd.mutable_cards_to_move()->add_card()->set_card_id(
            int(zone(players[0], ZoneNames::SIDEBOARD)->getCards().indexOf(card)));
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdMoveCard(cmd, rc, ges);
        if (expectRefused) {
            EXPECT_NE(code, Response::RespOk);
        } else {
            ASSERT_EQ(code, Response::RespOk);
        }
    }

    int handCount(const QString &name)
    {
        int n = 0;
        for (const Server_Card *c : zone(players[0], ZoneNames::HAND)->getCards()) {
            n += c->getName() == name;
        }
        return n;
    }

    void give3()
    {
        setPool(players[0], "x", 3);
    }
};

TEST_F(CompanionTest, TheActionChargesThreeAndPutsTheCompanionInHand)
{
    startGame();
    mainPhase();
    give3();
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges);
    EXPECT_EQ(handCount(QStringLiteral("Test Companion")), 1);
    EXPECT_EQ(totalPool(players[0]), 0);
    ASSERT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).size(), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).first().value(), 3);
}

TEST_F(CompanionTest, UndoRefundsAndReturnsTheCompanionAndTheOncePerGameUse)
{
    startGame();
    mainPhase();
    give3();
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges);
    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_EQ(handCount(QStringLiteral("Test Companion")), 0);
    ASSERT_NE(sideCard(QStringLiteral("Test Companion")), nullptr);
    // The use came back with the undo: the action can be taken again.
    GameEventStorage again;
    toHand(QStringLiteral("Test Companion"), again);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(noticesOf(again, Event_GameLogNotice::COST_PAID).size(), 1);
}

TEST_F(CompanionTest, OnlyOncePerGame)
{
    startGame();
    mainPhase();
    give3();
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges);
    // Back to the sideboard by hand, then a second go: no second payment.
    Server_Card *card = zone(players[0], ZoneNames::HAND)->getCards().last();
    CardToMove back;
    back.set_card_id(card->getId());
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->moveCard(ges2, zone(players[0], ZoneNames::HAND), {&back},
                                   zone(players[0], ZoneNames::SIDEBOARD), 0, 0),
              Response::RespOk);
    give3();
    GameEventStorage ges3;
    toHand(QStringLiteral("Test Companion"), ges3, true, /*expectRefused=*/true);
    EXPECT_EQ(totalPool(players[0]), 3) << "the second use is not a companion action";
    EXPECT_EQ(handCount(QStringLiteral("Test Companion")), 0) << "the refused action leaves it in the sideboard";
    EXPECT_TRUE(noticesOf(ges3, Event_GameLogNotice::COST_PAID).isEmpty());
    EXPECT_EQ(noticesFor(ges3, Event_GameLogNotice::RESOLVE_REFUSED, true).size(), 1) << "the player is told why";
}

TEST_F(CompanionTest, NotOutsideTheMainPhaseOrWithAStackOrForAPlainCard)
{
    startGame();
    game->setActivePlayer(0);
    game->setActivePhase(4); // combat: not sorcery timing
    give3();
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges, true, /*expectRefused=*/true);
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_EQ(handCount(QStringLiteral("Test Companion")), 0)
        << "a refused companion action leaves it in the sideboard";
    EXPECT_FALSE(noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    mainPhase();
    give3();
    GameEventStorage plain;
    toHand(QStringLiteral("Test Plain Creature"), plain, true, /*expectRefused=*/true);
    EXPECT_EQ(totalPool(players[0]), 3) << "a sideboard card with no Companion keyword is refused";
    EXPECT_EQ(handCount(QStringLiteral("Test Plain Creature")), 0);
}

TEST_F(CompanionTest, TooLittleManaIsNoticedAndNotChargedHalf)
{
    startGame();
    mainPhase();
    setPool(players[0], "x", 2);
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges);
    EXPECT_EQ(handCount(QStringLiteral("Test Companion")), 1);
    EXPECT_EQ(totalPool(players[0]), 2);
    EXPECT_FALSE(noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
}

static void expectNamedOnlyToTheActor(const GameEventStorage &ges)
{
    const auto own = noticesFor(ges, Event_GameLogNotice::RESOLVE_REFUSED, true);
    ASSERT_EQ(own.size(), 1);
    EXPECT_EQ(own.first().card_name(), "Test Companion");
    EXPECT_NE(own.first().reason().find("companion"), std::string::npos);
    const auto others = noticesFor(ges, Event_GameLogNotice::RESOLVE_REFUSED, false);
    ASSERT_EQ(others.size(), 1);
    EXPECT_EQ(others.first().SerializeAsString().find("Test Companion"), std::string::npos);
    EXPECT_FALSE(others.first().has_card_id()) << "it would tell which card is played later";
}

/// #3884: the card can come from a wish done by hand, so the others may not know it.
TEST_F(CompanionTest, ARefusalNamesTheCardOnlyToItsPlayer)
{
    startGame();
    game->setActivePlayer(0);
    game->setActivePhase(4);
    GameEventStorage timing;
    toHand(QStringLiteral("Test Companion"), timing, true, /*expectRefused=*/true);
    expectNamedOnlyToTheActor(timing);
}

TEST_F(CompanionTest, ARefusalOverManaNamesTheCardOnlyToItsPlayer)
{
    startGame();
    mainPhase();
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges);
    expectNamedOnlyToTheActor(ges);
}

TEST_F(CompanionTest, ThePaidActionIsToldWithoutTheCard)
{
    startGame();
    mainPhase();
    give3();
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges);
    const auto paid = noticesFor(ges, Event_GameLogNotice::COST_PAID, false);
    ASSERT_EQ(paid.size(), 1);
    EXPECT_EQ(paid.first().SerializeAsString().find("Test Companion"), std::string::npos);
    EXPECT_FALSE(paid.first().has_card_id());
}

/// #3885: once per game, so the next game in the same room starts afresh.
TEST_F(CompanionTest, TheNextGameChargesAgain)
{
    startGame();
    mainPhase();
    give3();
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges);
    ASSERT_TRUE(players[0]->isCompanionActionUsed());

    game->beginNewGame(nullptr);
    EXPECT_FALSE(players[0]->isCompanionActionUsed());
    mainPhase();
    give3();
    GameEventStorage next;
    toHand(QStringLiteral("Test Companion"), next);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(noticesOf(next, Event_GameLogNotice::COST_PAID).size(), 1);
}

/// Conceding clears the zones and taking it back sets them up anew: a fresh deck comes with a fresh action.
TEST_F(CompanionTest, FreshZonesGiveTheActionBack)
{
    startGame();
    mainPhase();
    give3();
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges);
    ASSERT_TRUE(players[0]->isCompanionActionUsed());
    players[0]->clearZones();
    players[0]->setupZones();
    EXPECT_FALSE(players[0]->isCompanionActionUsed());
    EXPECT_NE(sideCard(QStringLiteral("Test Companion")), nullptr);
}

/// #3885: a rewind to before the action gives it back with the card and the mana.
TEST_F(CompanionTest, ARestoredSnapshotGivesTheActionBack)
{
    startGame();
    mainPhase();
    give3();
    const auto before = gamestate::GameStateSnapshot::capture(game);
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges);
    ASSERT_TRUE(players[0]->isCompanionActionUsed());
    const auto after = gamestate::GameStateSnapshot::capture(game);
    ASSERT_TRUE(before.restore(game));
    EXPECT_FALSE(players[0]->isCompanionActionUsed());
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_NE(sideCard(QStringLiteral("Test Companion")), nullptr);
    ASSERT_TRUE(after.restore(game));
    EXPECT_TRUE(players[0]->isCompanionActionUsed());
}

TEST_F(CompanionTest, ASecondUseIsNoticed)
{
    startGame();
    mainPhase();
    players[0]->setCompanionActionUsed(true);
    give3();
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges, true, /*expectRefused=*/true);
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_EQ(handCount(QStringLiteral("Test Companion")), 0);
    expectNamedOnlyToTheActor(ges);
}

// A manual sideboard -> hand move with no companion intent is a plain move: no mana spent, no action used.
TEST_F(CompanionTest, ManualSideboardToHandSpendsNoMana)
{
    startGame();
    mainPhase();
    give3();
    GameEventStorage ges;
    toHand(QStringLiteral("Test Companion"), ges, false);
    EXPECT_EQ(handCount(QStringLiteral("Test Companion")), 1);
    EXPECT_EQ(totalPool(players[0]), 3) << "a plain move charges nothing";
    EXPECT_FALSE(players[0]->isCompanionActionUsed());
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::COST_PAID).isEmpty());
    ASSERT_EQ(noticesFor(ges, Event_GameLogNotice::RESOLVE_REFUSED, true).size(), 1);
}

} // namespace
